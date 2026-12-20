#!/usr/bin/env python3
"""Find the rules behind a formant or preview a change without touching the source.

    python3 tools/dev/formant.py fifi F1 snd=a onset=1 onset_next=1 interior=16
    python3 tools/dev/formant.py fifi F1 --entry 5433
    python3 tools/dev/formant.py fifi F1 --try a-high=740Hz

Run from the checkout with Python 3.10+ and a host build of clarus-datac.
The compiler resolves conditions. The source view shows the enclosing
blocks of the winning lines. Earlier alternatives can affect the result.
"""

import argparse
from collections import Counter
from pathlib import Path
import re
import subprocess
import sys
import tempfile

from compare_targets import entry_queries, evaluate


def source_view(lines, selected):
    """Show the enclosing conditions and the definitions used by these lines."""
    scopes = []
    shown = set()
    groups = {}
    frequencies = {}
    section = None
    for i, line in enumerate(lines, 1):
        words = line.split()
        if not words or words[0].startswith("#"):
            continue
        if words[0] == "frequency":
            frequencies[words[1]] = i
        elif words[0] == "group":
            groups[words[1]] = i
        elif words[0] in ("span", "level"):
            section = i
        elif words[0] == "within":
            scopes.append(i)
        elif words[0] == "end":
            scopes.pop()
        if i in selected:
            shown.add(section)
            shown.update(scopes)
            shown.add(i)
    pending = list(shown)
    while pending:
        line = lines[pending.pop() - 1].strip()
        for values in re.findall(r"\b(?:sound|after|before|two-back|two-ahead|three-ahead)!?=(\S+)", line):
            for name in values.split(","):
                if name in groups:
                    shown.add(groups[name])
        if line.startswith("frequency "):
            operand = line.split()[2]
        elif line.startswith("alternate "):
            words = line.split()
            operand = words[2] if words[1] in ("first", "last") and words[2] not in ("when", "unless") else words[1]
        else:
            operand = line.partition("->")[2].split("@")[0]
        for name in re.findall(r"\b[a-z][a-z0-9-]*\b(?!\()", operand):
            number = frequencies.get(name)
            if number is not None and number not in shown:
                shown.add(number)
                pending.append(number)
    for i in sorted(shown):
        mark = ">" if i in selected else " "
        print(f"{mark} {i:6}  {lines[i - 1]}")


def explain(prefix, inputs, track, context, lines, entry):
    rules = inputs[-1]
    command = [prefix / "host/clarus-datac", "--explain", f"targets/{track}", *context, *inputs]
    reply = subprocess.run(command, check=True, text=True, stdout=subprocess.PIPE).stdout
    summary = reply.splitlines()[0]
    if entry is not None and f"(entry {entry} of " not in summary:
        raise ValueError(f"witness for entry {entry} produced {summary}")
    print(summary)
    selected = set()
    for line in reply.splitlines():
        if line.startswith(("  span ", "  level ")):
            print(line)
            location = re.search(r" \((.+):(\d+)\)(?:, record \d+)?$", line)
            if location and Path(location[1]) == rules:
                selected.add(int(location[2]))
    if not selected:
        raise ValueError("the compiler did not report source locations")
    print("\nWinning lines (>) and their enclosing conditions")
    source_view(lines, selected)


def preview(prefix, inputs, track, lines, change, limit):
    name, sep, value = change.partition("=")
    if not sep or not re.fullmatch(r"[0-9]+Hz", value) or int(value[:-2]) > 32767:
        raise ValueError("use NAME=NUMBERHz with a frequency from 0 to 32767 Hz")
    for number, line in enumerate(lines):
        words = line.split()
        if words[:2] == ["frequency", name]:
            break
    else:
        raise ValueError(f"unknown frequency {name!r} in {inputs[-1]}")
    if not re.fullmatch(r"[0-9]+Hz", words[2]):
        raise ValueError(f"change an endpoint of {words[2]} to keep its relationship intact")

    queries, entries, skipped = entry_queries(inputs[-2], [(track, None)])
    batch = "".join(queries).encode()
    with tempfile.TemporaryDirectory() as tmp:
        base = Path(tmp)
        edited = base / inputs[-1].name
        lines[number] = f"frequency {name} {value}"
        edited.write_text("\n".join(lines) + "\n", encoding="utf-8")
        before = evaluate(prefix, base / "before.pack", inputs, "targets", batch)
        after = evaluate(prefix, base / "after.pack", inputs[:-1] + [edited], "targets", batch)
    print(f"{inputs[-1]} line {number + 1}  {name}  {words[2]} -> {value}")
    changes = Counter()
    examples = {}
    for entry, a, b in zip(entries, before, after, strict=True):
        x, y = a.decode().split(), b.decode().split()
        if not x or x[0] != "=" or x[:2] != y[:2] or x[-1] != f"@{entry}" or x[-1] != y[-1] or len(x) != len(y):
            raise ValueError(f"shape or diagnostic changed at entry {entry}  {a!r} -> {b!r}")
        if x != y:
            pair = (" ".join(x[2:-1]), " ".join(y[2:-1]))
            changes[pair] += 1
            examples.setdefault(pair, entry)
    print(f"{changes.total()} of {len(entries)} reference witnesses changed, {skipped} unreachable")
    for pair, count in changes.most_common(limit):
        print(f"  {pair[0]} -> {pair[1]}   ({count} cases, example --entry {examples[pair]})")
    if len(changes) > limit:
        print(f"  {len(changes) - limit} more changes grouped by value")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("language", help="language directory name, e.g. fifi")
    parser.add_argument("track", choices=["F1", "F2", "F3", "F4", "F5"])
    parser.add_argument("context", nargs="*", help="feature=value pairs for clarus-datac")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--entry", type=int, help="inspect one feasible input for a diagnostic entry")
    mode.add_argument("--try", dest="change", metavar="NAME=NUMBERHz", help="preview a named endpoint change")
    parser.add_argument("--limit", type=int, default=8, help="number of value changes to show")
    parser.add_argument("--prefix", type=Path, default=Path("zig-out"), help="installation with host/clarus-datac")
    args = parser.parse_intermixed_args()
    if args.context and (args.entry is not None or args.change is not None):
        parser.error("supply a context, an entry or a preview")
    if args.limit < 1 or not re.fullmatch(r"[a-z]{4}", args.language):
        parser.error("use a positive limit and a four-letter language directory name")
    if any(not re.fullmatch(r"\w+=\S+", s) for s in args.context):
        parser.error("expected feature=value")
    base = Path("lang") / args.language / "data"
    inputs = [base / f for f in ("phones.tsv", "mouth.tsv", "codes-core.tsv", "codes.tsv",
                                "targets.clm", f"formant-{args.track[1]}.rules")]
    try:
        lines = inputs[-1].read_text(encoding="utf-8").splitlines()
        if args.change is not None:
            preview(args.prefix, inputs, args.track, lines, args.change, args.limit)
            return
        if args.entry is not None:
            from tree_text import Model, Tree
            tree = Tree(Model(inputs[-2]), args.track)
            witness = next((v for leaf, v in tree.witnesses() if leaf.index == args.entry), None)
            if witness is None:
                raise ValueError(f"no reachable entry {args.entry} on {args.track}")
            args.context = [f"{k}={v}" for k, v in witness.items()]
            print("One matching input  " + " ".join(args.context))
        explain(args.prefix, inputs, args.track, args.context, lines, args.entry)
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"formant.py failed  {exc}\n")


if __name__ == "__main__":
    main()
