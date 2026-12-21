#!/usr/bin/env python3
"""Extract a rule program's input layout and diagnostic numbering from Clarus.

Run from the checkout with Python 3.10 or later. The default checks the
committed layouts. Use --write only when updating a reference interface.
"""

import argparse
from pathlib import Path
import re
import sys


STAGES = ("timing", "pitch", "targets")
TEST = {"is": "=", "in": "@", "<": "<"}


def index(lines, law):
    """Number runs of consecutive entries that have no intervening test."""
    terms = []
    first = entry = 0
    pending = 1
    for line in lines:
        if line == ["end"]:
            if pending or not entry:
                raise ValueError("incomplete diagnostic index")
            yield row(first, entry, terms)
            return
        if not pending:
            raise ValueError("extra entry after the diagnostic fallback")
        if len(line) == 4 and line[0] == "?" and not law:
            if entry != first:
                yield row(first, entry, terms)
                terms = []
                first = entry
            terms.append(line[1] + TEST[line[2]] + line[3])
            pending += 1
        elif len(line) == 2 and line[0] == "=":
            # Only a shared accent signature survives. No result or record ID.
            if law:
                terms.append(line[1])
            entry += 1
            pending -= 1
        else:
            raise ValueError(f"unrecognized diagnostic step {line[:4]}")
    raise ValueError("missing end of index")


def row(first, stop, terms):
    label = str(first) if stop == first + 1 else f"{first}..{stop - 1}"
    return "  " + " ".join([label, *terms])


def statements(f):
    for text in f:
        text = text.strip()
        if text and not text.startswith("#"):
            yield re.sub(r"^\|[0-9]+\s+", "", text).lstrip("| ").split()


def extract(f, tag, stage):
    yield "#: clarus-data 1"
    yield f"#: kind layout {stage}"
    yield f"#: lang {tag}"
    yield "#: origin measured"
    yield f"#: source Clarus {tag} {stage}.clm at 3e41be0, exported by tools/dev/layout.py"
    yield "#: corpus Existing Clarus feature declarations, diagnostic entries and test inputs"
    yield ""
    yield "# Edit speech in the .rules files. The ranges here preserve diagnostic numbers."
    yield "# A row adds tests to a prefix. Each entry consumes one test, then the final default."
    yield "# Use @ for set membership, = for equality and < for a strict upper bound."
    lines = statements(f)
    in_probes = False
    for words in lines:
        op = words[0]
        if op in ("vocab", "special", "uses", "set", "shape"):
            yield " ".join(words)
        elif op == "pool":
            yield " ".join(words)
            for record in lines:
                if record == ["end"]:
                    break
                if record[0] != "rec":
                    raise ValueError("expected record")
                if words[1] == "law":
                    yield f"  fields {record[1]} {record[2]}"
            else:
                raise ValueError("incomplete pool")
            yield "end"
        elif op == "tree":
            yield ""
            yield "map " + " ".join(words[1:])
            yield from index(lines, words[3:] == ["record", "law"])
            yield "end"
        elif op == "form" and words[1:] == ["speed", "2"]:
            if next(lines, None) != ["dscale", "$1", "3"] or next(lines, None) != ["end"]:
                raise ValueError("unknown duration scale")
            yield ""
            yield "form speed 2"
            yield "  dscale $1 3"
            yield "end"
        elif op == "check":
            if not in_probes:
                yield ""
                in_probes = True
            if words[1] == "speed":
                yield " ".join(words)
                continue
            arrow = words.index("->")
            suffix = words[arrow + 2:]
            if suffix and (len(suffix) != 1 or not re.fullmatch(r"@\d+", suffix[0])):
                raise ValueError("unknown diagnostic expectation")
            yield "probe " + " ".join(words[1:arrow] + suffix)
        else:
            raise ValueError(f"unknown statement {op}")


def check_entries(reference, layout):
    """Make sure the source viewer and the reference agree on input contexts."""
    from tree_text import Model, Tree

    original, candidate = Model(reference), Model(layout)
    if list(original.trees) != list(candidate.trees) or original.unit != candidate.unit:
        raise ValueError(f"{layout} output order or units changed")
    reachable = unreachable = 0
    for name in original.trees:
        left, right = Tree(original, name), Tree(candidate, name)
        if len(left.leaves) != len(right.leaves) or len(left.tests) != len(right.tests):
            raise ValueError(f"{name} entry or test count changed")
        for a, b in zip(left.tests, right.tests):
            if (a.field, a.operator, a.values, a.first_no) != (b.field, b.operator, b.values, b.first_no):
                raise ValueError(f"{layout}:{b.line} {name} changed test {a.step}")
        conflicts = [(lo, hi, test.step) for lo, hi, test in left.conflicts]
        if conflicts != [(lo, hi, test.step) for lo, hi, test in right.conflicts]:
            raise ValueError(f"{name} unreachable ranges changed")
        skipped = {i for lo, hi, _ in conflicts for i in range(lo, hi)}
        entries = (i for i in range(len(left.leaves)) if i not in skipped)
        for i, (a, x), (b, y) in zip(entries, left.witnesses(), right.witnesses(), strict=True):
            if a.index != i or b.index != i or x != y:
                raise ValueError(f"{layout}:{b.line} {name} changed inputs for entry {i}")
        reachable += len(left.leaves) - len(skipped)
        unreachable += len(skipped)
    return reachable, unreachable


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--write", action="store_true", help="write the layouts instead of comparing them")
    mode.add_argument("--check-entries", action="store_true", help="also compare viewer inputs for every entry")
    parser.add_argument("--language", help="check a single four-letter language directory")
    parser.add_argument("--stage", choices=STAGES)
    args = parser.parse_args()
    if args.language and not re.fullmatch("[a-z]{4}", args.language):
        parser.error("use a four-letter language directory")
    found = bad = reachable = unreachable = 0
    for directory in sorted(Path("lang").glob((args.language or "????") + "/data")):
        tag = directory.parent.name
        for stage in (args.stage,) if args.stage else STAGES:
            path = directory / (stage + ".clm")
            target = path.with_suffix(".layout")
            found += 1
            try:
                with path.open(encoding="utf-8") as f:
                    data = "\n".join(extract(f, tag, stage)) + "\n"
                if args.write:
                    target.write_text(data, encoding="utf-8", newline="\n")
                elif not target.exists() or target.read_text(encoding="utf-8") != data:
                    print(f"{target} differs from {path}", file=sys.stderr)
                    bad += 1
                elif args.check_entries:
                    hits, skipped = check_entries(path, target)
                    reachable += hits
                    unreachable += skipped
            except (OSError, ValueError, IndexError, KeyError) as error:
                print(f"{path}: {error}", file=sys.stderr)
                bad += 1
    if not found:
        parser.error("no language inputs found")
    action = "written" if args.write else "match"
    print(f"{found - bad} of {found} layouts {action}")
    if args.check_entries:
        print(f"{reachable} matching entry inputs, {unreachable} unreachable")
    return int(bad != 0)


if __name__ == "__main__":
    sys.exit(main())
