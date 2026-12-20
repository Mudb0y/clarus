#!/usr/bin/env python3
"""Compare target records or timing values and their diagnostic entries.

    python3 tools/dev/compare_targets.py work/baseline zig-out
    python3 tools/dev/compare_targets.py work/baseline zig-out --language engb
    python3 tools/dev/compare_targets.py work/baseline zig-out --timing

Use an unmodified Clarus build as the first prefix. Both installations
must contain host/clarus-datac. Run from the checkout being tested.
"""
import argparse
import random
import re
import subprocess
import sys
import tempfile
from pathlib import Path


EXTREMES = (-(2**31), -1, 0, 1, 65534, 65535, 2**31 - 1)


def contexts(data: Path, model: str, samples: int, feature_set: str):
    """Mix inventory values with thresholds, neighbors and signed extremes."""
    inventory = (data / "phones.tsv").read_text().splitlines()
    sizes = {kind: sum(row.startswith(kind + "\t") for row in inventory)
             for kind in ("sound", "phoneme")}
    sizes.update(bool=2, stress=4, onset=4, juncture=6, pos=4, **{"class": 13})
    features = re.findall(rf"^uses {re.escape(feature_set)} (\w+) (?:cat )?(\w+)$", model, re.M)
    if not features or not sizes["sound"]:
        raise ValueError(f"{data} has no {feature_set} features or sounds")
    cuts = {name: set() for name, _ in features}
    for name, value in re.findall(r"^[ |]*\? (\w+) (?:<|is) (-?\d+)$", model, re.M):
        if name in cuts:
            cuts[name].update(k for k in range(int(value) - 1, int(value) + 2)
                              if EXTREMES[0] <= k <= EXTREMES[-1])
    borders = {key: sorted(values) for key, values in cuts.items()}
    # A language gets the same queries alone and in a full run.
    rng = random.Random(data.parent.name if feature_set == "local" else data.parent.name + feature_set)

    def value(name, domain, index):
        if index % 16 == 0:
            return rng.choice(EXTREMES)
        if index % 4 == 1 and borders[name]:
            return rng.choice(borders[name])
        if feature_set == "pause":
            if name in ("prev_snd", "next_snd") and rng.randrange(8) == 0:
                return rng.choice((0, 65535))
            if name == "p_break":
                return rng.choice((1, 1, 2, 3))
            if name == "mark":
                return rng.choice((0, 33, 44, 46, 58, 59, 63, 96, 150))
            if name == "p_nsyl":
                return rng.randrange(32)
        if name == "v_class":
            return rng.randrange(4)
        if name == "v_nf":
            return rng.randrange(3, 6)
        if name == "pause_ms":
            return rng.randrange(1001)
        if name.endswith(("dur", "lead")) or name in ("fold", "tail", "interior"):
            return rng.randrange(201)
        return rng.randrange(sizes.get(domain, 10))

    for i in range(samples):
        yield " ".join(f"{name}={value(name, domain, i)}" for name, domain in features)


def evaluate(prefix: Path, pack: Path, sources: list[Path], stage: str, queries: bytes) -> list[bytes]:
    tool = prefix / "host/clarus-datac"
    subprocess.run([tool, "-o", pack, *sources], check=True)
    result = subprocess.run([tool, "--eval", stage, "--pack", pack],
                            input=queries, stdout=subprocess.PIPE, check=True)
    return result.stdout.splitlines()


def compare(data: Path, args, temp: Path) -> int:
    stage = "timing" if args.timing else "targets"
    sources = [data / name for name in ("phones.tsv", "mouth.tsv", f"{stage}.clm")]
    model = sources[-1].read_text()
    kind = "(?:ms|int)" if args.timing else "record"
    outputs = re.findall(rf"^tree (\S+) (\w+) {kind}\b", model, re.M)
    if not outputs:
        raise ValueError(f"no {stage} trees in {data}")
    lines = []
    for feature_set in sorted({group for _, group in outputs}):
        names = [name for name, group in outputs if group == feature_set]
        for context in contexts(data, model, args.samples, feature_set):
            lines.extend(f"{name} {context}\n" for name in names)
    queries = "".join(lines).encode()
    original = evaluate(args.baseline, temp / "reference.pack", sources, stage, queries)
    if args.timing:
        sources.extend((data / "codes-core.tsv", data / "codes.tsv"))
    edited = evaluate(args.candidate, temp / "rules.pack", sources + [data / f"{stage}.rules"], stage, queries)
    if len(original) != len(lines) or len(edited) != len(lines):
        raise ValueError(f"{data} expected {len(lines)} answers, got {len(original)} and {len(edited)}")
    for line, old, new in zip(lines, original, edited):
        if old != new or not old.startswith(b"=") or b"@" not in old:
            raise ValueError(f"{data} input {line}reference {old!r}\ncandidate {new!r}")
    print(f"{data.parent.name}  {len(outputs)} outputs  {len(lines)} matches", flush=True)
    return len(outputs)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("baseline", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("--samples", type=int, default=512, help="contexts per language")
    parser.add_argument("--language", help="language directory name, e.g. engb")
    parser.add_argument("--timing", action="store_true", help="compare scalar timing outputs")
    args = parser.parse_args()
    kind = "timing" if args.timing else "targets"
    paths = [p.parent for p in sorted(Path("lang").glob(f"*/data/{kind}.rules"))
             if not args.language or p.parents[1].name == args.language]
    if not paths or args.samples < 1:
        parser.error("select an existing language and at least one sample")
    with tempfile.TemporaryDirectory() as temp:
        total = sum(compare(p, args, Path(temp)) for p in paths)
    print(f"{len(paths)} languages, {total} outputs, {total * args.samples} matches")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))
