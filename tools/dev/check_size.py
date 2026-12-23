#!/usr/bin/env python3
"""Check all-language release sizes against a reviewed record.

    zig build size-inputs -Dtarget=x86_64-linux-gnu.2.28 -Doptimize=ReleaseSmall -Dwerror
    python3 -B tools/dev/check_size.py zig-out/size

The Zig step verifies the programs and copies the inputs from the same
build graph. No cache searches, compiler logs or executions of the target
library are required.
"""

import argparse
from collections import Counter
import json
from pathlib import Path
import re
import struct
import sys

from audit_branches import outputs
from compare_packs import sections
from compare_speech import SAMPLES
from compare_stages import language_code

BASELINE = Path(__file__).with_name("size-baseline.json")
LANGUAGES = sorted(language_code(tag) for tag in SAMPLES)
FAMILIES = sorted({tag[:2] for tag in LANGUAGES})
PROGRAMS = ("model/pitch", "model/targets", "model/timing")
LABELS = {
    "library": "Shared library",
    "stored": "Stored families",
    "expanded": "Expanded programs",
    "instructions": "Instruction bytes",
    "streams": "Separate instruction streams",
    "weights": "Separate spelling weights",
}
# The two streams are subsets of the stored total. A different choice
# of filter can move bytes between them and the main compressed data.
LIMITS = ("library", "stored", "expanded", "instructions")
FAMILY = re.compile(r"family ([a-z]+)  raw=(\d+)  stored=(\d+)  instructions=(\d+)  spelling=(\d+)")
TOTAL = re.compile(r"(\d+) stored family bytes, including (\d+) bytes in separate instruction streams")
WEIGHTS = re.compile(r"(\d+) bytes in separate spelling weight streams")


def parse_report(text):
    """Check the family breakdown independently against the reported totals."""
    families = {}
    totals, weights = [], []
    for line in text.splitlines():
        if line.startswith("family "):
            match = FAMILY.fullmatch(line)
            if not match:
                raise ValueError(f"invalid family line {line!r}")
            name = match[1]
            raw, stored, streams, spelling = map(int, match.groups()[1:])
            if name in families or not 0 < stored <= raw or streams + spelling > stored:
                raise ValueError(f"duplicate family or inconsistent lengths for {name}")
            families[name] = Counter(stored=stored, streams=streams, weights=spelling)
        elif match := TOTAL.fullmatch(line):
            totals.append(tuple(map(int, match.groups())))
        elif match := WEIGHTS.fullmatch(line):
            weights.append(int(match[1]))
    if set(families) != set(FAMILIES):
        raise ValueError(f"missing or extra families {sorted(families.keys() ^ set(FAMILIES))}")
    total = sum(families.values(), Counter())
    if totals != [(total["stored"], total["streams"])] or weights != (
            [total["weights"]] if total["weights"] else []):
        raise ValueError("stored family or stream totals disagree")
    return families


def audit(path):
    entries = sections(path)
    if not all(name in entries for name in PROGRAMS):
        raise ValueError(f"{path} lacks timing, targets or pitch")
    counts = Counter()
    for name, (_, _, model) in entries.items():
        if not name.startswith("model/"):
            continue
        consumed = 0
        for label, row in outputs(model):
            if row["trees"]:
                raise ValueError(f"{path} has a decision tree in {name}/{label}")
            counts["ordered"] += row["ordered"]
            consumed += row["bytes"]
        if name in PROGRAMS:
            size, = struct.unpack_from("<I", model, 36)
            if not size or consumed != size:
                raise ValueError(f"{path} {name} has {size} instruction bytes, accounted for {consumed}")
            counts.update(expanded=len(model), instructions=size)
        elif consumed:
            raise ValueError(f"unexpected instructions in {path} {name}")
    return counts


def measure(directory):
    packs = {p.stem[5:]: p for p in directory.glob("pack_*.pack")}
    if sorted(packs) != LANGUAGES:
        raise ValueError(f"missing or extra packs {sorted(packs.keys() ^ set(LANGUAGES))}")
    library = directory / "library"
    with library.open("rb") as f:
        header = f.read(20)
        if header[:6] != b"\x7fELF\x02\x01" or header[16:] != b"\x03\x00\x3e\x00":
            raise ValueError(f"{library} is not an x86-64 ELF shared library")
    families = parse_report((directory / "rules.txt").read_text(encoding="utf-8"))
    for tag in LANGUAGES:
        families[tag[:2]].update(audit(packs[tag]))
    counts = sum(families.values(), Counter())
    counts["library"] = library.stat().st_size
    if counts["library"] < counts["stored"]:
        raise ValueError("stored families exceed the library size")
    return counts, families


def record(counts, families):
    return {"bytes": {key: counts[key] for key in LABELS},
            "families": {key: families[key]["stored"] for key in FAMILIES}}


def check_baseline(previous):
    for name, keys in (("bytes", LABELS), ("families", FAMILIES)):
        if not isinstance(previous, dict) or not isinstance(previous.get(name), dict):
            raise ValueError(f"missing {name} in baseline")
        table = previous[name]
        if sorted(table) != sorted(keys) or any(type(n) is not int or n < 0 for n in table.values()):
            raise ValueError(f"invalid baseline {name}")
    if sum(previous["families"].values()) != previous["bytes"]["stored"]:
        raise ValueError("baseline family totals disagree")


def report(counts, families, previous):
    check_baseline(previous)
    lines = ["## Clarus release size", "",
             f"{len(LANGUAGES)} languages, {counts['ordered']:,} ordered programs, zero decision trees.",
             "", "| Bytes | Previous | Current | Change |", "| --- | ---: | ---: | ---: |"]
    failures = []
    for key, label in LABELS.items():
        old, new = previous["bytes"][key], counts[key]
        lines.append(f"| {label} | {old:,} | {new:,} | {new-old:+,} |")
        if new > old and key in LIMITS:
            unit = "byte" if new - old == 1 else "bytes"
            failures.append(f"{label} grew by {new-old:,} {unit}")
    lines += ["", "| Family | Stored | Change | Instruction streams | Expanded | Instructions |",
              "| --- | ---: | ---: | ---: | ---: | ---: |"]
    for tag in sorted(families, key=lambda k: (-families[k]["stored"], k)):
        row = families[tag]
        diff = row["stored"] - previous["families"][tag]
        lines.append(f"| {tag} | {row['stored']:,} | {diff:+,} | {row['streams']:,} | "
                     f"{row['expanded']:,} | {row['instructions']:,} |")
    if failures:
        lines += ["", *["* " + f for f in failures]]
    return "\n".join(lines) + "\n", failures


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    choice = parser.add_mutually_exclusive_group()
    choice.add_argument("--baseline", type=Path, default=BASELINE)
    choice.add_argument("--record", type=Path, help="write the current measurements instead of comparing")
    parser.add_argument("--summary", type=Path, help="also append Markdown to this file")
    args = parser.parse_args()
    try:
        counts, families = measure(args.directory)
        if args.record:
            args.record.write_text(json.dumps(record(counts, families), indent=2) + "\n", encoding="utf-8")
            return 0
        previous = json.loads(args.baseline.read_text(encoding="utf-8"))
        text, failures = report(counts, families, previous)
        print(text, end="")
        if args.summary:
            with args.summary.open("a", encoding="utf-8") as f:
                f.write(text)
        return int(bool(failures))
    except (OSError, ValueError, IndexError, struct.error) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    sys.exit(main())
