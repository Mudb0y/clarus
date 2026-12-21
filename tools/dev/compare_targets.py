#!/usr/bin/env python3
"""Compare targets, timing or pitch outputs and their diagnostic entries.

    python3 tools/dev/compare_targets.py work/baseline zig-out
    python3 tools/dev/compare_targets.py work/baseline zig-out --language engb
    python3 tools/dev/compare_targets.py work/baseline zig-out --timing
    python3 tools/dev/compare_targets.py work/baseline zig-out --timing --all-entries
    python3 tools/dev/compare_targets.py work/baseline zig-out --pitch --all-entries

Use an unmodified Clarus build as the first prefix. Both installations
must contain host/clarus-datac. Run from the checkout being tested.
"""
import argparse
import random
import re
import subprocess
import sys
import tempfile
from contextlib import contextmanager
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


def stage_rules(data: Path, stage: str) -> list[Path]:
    """Collect all programs that supply results to one layout."""
    sources = [data / "phones-features.tsv", data / "groups.rules"] if stage != "pitch" else []
    if stage == "timing":
        sources.extend(data / f for f in ("transition.rules", "consonant.rules", "nucleus.rules")
                       if (data / f).exists())
    if stage == "pitch":
        sources.extend(data / f for f in ("accents.rules", "counts.rules") if (data / f).exists())
        sources.extend(sorted(data.glob("placement*.rules")))
        sources.extend(sorted(data.glob("heights*.rules")))
    if stage == "targets":
        acoustic = ("bands.rules", *(f"formant-{i}.rules" for i in range(1, 6)),
                    "glottal.rules", "frication.rules", "noise.rules", "tilt.rules", "aspiration.rules", "voicing.rules")
        sources.extend(data / f for f in acoustic if (data / f).exists())
    return [data / f"{stage}.rules", *sources]


def evaluator(prefix: Path, pack: Path, sources: list[Path], stage: str):
    tool = prefix / "host/clarus-datac"
    subprocess.run([tool, "-o", pack, *sources], check=True)
    return [tool, "--eval", stage, "--pack", pack]


def evaluate(prefix: Path, pack: Path, sources: list[Path], stage: str, queries: bytes) -> list[bytes]:
    command = evaluator(prefix, pack, sources, stage)
    result = subprocess.run(command, input=queries, stdout=subprocess.PIPE, check=True)
    return result.stdout.splitlines()


@contextmanager
def answers(command, queries):
    # Each process has its own file position and can keep reading input
    # while we drain its output. Expanded pitch records can span gigabytes.
    with queries.open("rb") as source, subprocess.Popen(command, stdin=source, stdout=subprocess.PIPE) as process:
        yield process.stdout
    if process.returncode:
        raise subprocess.CalledProcessError(process.returncode, command)


def summary(answer):
    if len(answer) <= 256:
        return repr(answer)
    return f"{answer[:100]!r} ... {answer[-60:]!r} ({len(answer)} bytes)"


def difference(query, old, new):
    # An expanded accent record begins with the number of input fields.
    # Each row has those fields and one height or two placement values.
    if query.startswith(("law-", "time-")) and old.startswith(b"= ") and new.startswith(b"= "):
        a, b = old.split(), new.split()
        if len(a) >= 3 and len(b) >= 3 and a[1] == b[1] and a[1].isdigit():
            width = int(a[1]) + (2 if query.startswith("time-") else 1)
            for i, (x, y) in enumerate(zip(a[2:-1], b[2:-1])):
                if x != y:
                    row, field = divmod(i, width)
                    values = b"reference " + x + b", candidate " + y
                    return f"accent row {row + 1}, field {field + 1}, " + values.decode("ascii", "replace")
            if len(a) != len(b):
                return f"accent record length differs, reference {len(a) - 2} values, candidate {len(b) - 2}"
            if a[-1] != b[-1]:
                return f"accent entry differs, reference {a[-1]!r}, candidate {b[-1]!r}"
    return f"reference {summary(old)}\ncandidate {summary(new)}"


def compare_answers(queries, reference, candidate, entries):
    count = 0
    with queries.open(encoding="utf-8") as lines, answers(reference, queries) as a, answers(candidate, queries) as b:
        for line in lines:
            old = a.readline().rstrip(b"\r\n")
            new = b.readline().rstrip(b"\r\n")
            if entries is not None and not old.endswith(f" @{entries[count]}".encode()):
                raise ValueError(f"input {line}expected entry @{entries[count]}, reference {summary(old)}")
            if old != new or not old.startswith(b"=") or b"@" not in old:
                raise ValueError(f"input {line}{difference(line, old, new)}")
            count += 1
        if a.readline() or b.readline():
            raise ValueError(f"extra answers after {count} queries")
    return count


def entry_queries(path: Path, outputs):
    """Cross-check the input generator against the independent path analysis."""
    from tree_text import Model, Tree

    model = Model(path)
    lines, entries = [], []
    skipped = 0
    for name, _ in outputs:
        tree = Tree(model, name)
        impossible = {i for start, stop, _ in tree.conflicts for i in range(start, stop)}
        expected = (leaf.index for leaf in tree.leaves if leaf.index not in impossible)
        for leaf, inputs in tree.witnesses():
            if leaf.index != next(expected, None):
                raise ValueError(f"{path}:{leaf.line} unexpected witness for {name} @{leaf.index}")
            context = "".join(f" {field}={value}" for field, value in inputs.items())
            lines.append(f"{name}{context}\n")
            entries.append(leaf.index)
        if next(expected, None) is not None:
            raise ValueError(f"{path} missing witnesses for {name}")
        skipped += len(impossible)
    return lines, entries, skipped


def compare(data: Path, args, temp: Path) -> tuple[int, int, int]:
    stage = args.stage
    sources = [data / name for name in ("phones.tsv", "mouth.tsv", f"{stage}.clm")]
    model = sources[-1].read_text()
    outputs = re.findall(r"^tree (\S+) (\w+) (?:ms|int|record)\b", model, re.M)
    if not outputs:
        raise ValueError(f"no {stage} trees in {data}")
    queries = temp / "queries.txt"
    entries, skipped = None, 0
    with queries.open("w", encoding="utf-8", newline="\n") as stream:
        if args.all_entries:
            lines, entries, skipped = entry_queries(sources[-1], outputs)
            stream.writelines(lines)
            del lines
        else:
            for feature_set in sorted({group for _, group in outputs}):
                names = [name for name, group in outputs if group == feature_set]
                for context in contexts(data, model, args.samples, feature_set):
                    stream.writelines(f"{name} {context}\n" for name in names)
    original = evaluator(args.baseline, temp / "reference.pack", sources, stage)
    sources = sources[:2] + [data / "codes-core.tsv", data / "codes.tsv", data / f"{stage}.layout"]
    sources.extend(stage_rules(data, stage))
    edited = evaluator(args.candidate, temp / "rules.pack", sources, stage)
    try:
        matches = compare_answers(queries, original, edited, entries)
    except ValueError as error:
        raise ValueError(f"{data} {error}") from error
    suffix = f"  {skipped} unreachable" if args.all_entries else ""
    print(f"{data.parent.name}  {len(outputs)} outputs  {matches} matches{suffix}", flush=True)
    return len(outputs), matches, skipped


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("baseline", type=Path)
    parser.add_argument("candidate", type=Path)
    coverage = parser.add_mutually_exclusive_group()
    coverage.add_argument("--samples", type=int, default=512, help="contexts per output")
    coverage.add_argument("--all-entries", action="store_true",
                          help="one input per reachable reference entry (requires Python 3.10+)")
    parser.add_argument("--language", help="language directory name, e.g. engb")
    stage = parser.add_mutually_exclusive_group()
    stage.add_argument("--timing", dest="stage", action="store_const", const="timing",
                       help="compare scalar timing outputs")
    stage.add_argument("--pitch", dest="stage", action="store_const", const="pitch",
                       help="compare pitch outputs, including expanded accent records")
    parser.set_defaults(stage="targets")
    args = parser.parse_args()
    paths = [p.parent for p in sorted(Path("lang").glob(f"*/data/{args.stage}.rules"))
             if not args.language or p.parents[1].name == args.language]
    if not paths or args.samples < 1:
        parser.error("select an existing language and at least one sample")
    with tempfile.TemporaryDirectory() as temp:
        results = [compare(p, args, Path(temp)) for p in paths]
    total, matches, skipped = (sum(column) for column in zip(*results))
    suffix = f", {skipped} unreachable" if args.all_entries else ""
    print(f"{len(paths)} languages, {total} outputs, {matches} matches{suffix}")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))
