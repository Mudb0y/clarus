#!/usr/bin/env python3
"""Fold small, exact pitch-height differences into one conditional adjustment."""

import argparse
from pathlib import Path
import re
import sys


PAIR = re.compile(
    r"^(?P<indent> *)when (?P<test>\S+) -> (?P<yes>-?[0-9]+)%\n"
    r"(?P=indent)otherwise -> (?P<no>-?[0-9]+)%$",
    re.MULTILINE,
)
STEP = re.compile(
    r"^(?P<indent> *)otherwise -> (?P<no>-?[0-9]+)% (?P<step>[+-][0-9]+)pp if (?P<test>\S+)$",
    re.MULTILINE,
)


def fold(match):
    indent, test, yes, no = match.groups()
    delta = int(yes) - int(no)
    if not 0 < abs(delta) <= 25:
        return match[0]
    return f"{indent}otherwise -> {no}% {delta:+d}pp if {test}"


def expand(match):
    indent, no, step, test = match.groups()
    yes = int(no) + int(step)
    return f"{indent}when {test} -> {yes}%\n{indent}otherwise -> {no}%"


def rewrite(text, undo=False):
    if "#: kind heights percent\n" not in text:
        return text
    if undo:
        return STEP.sub(expand, text)
    new = PAIR.sub(fold, text)
    if STEP.sub(expand, new) != STEP.sub(expand, text):
        raise ValueError("the proposed rewrite does not round trip")
    return new


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", nargs="+", type=Path)
    parser.add_argument("--expand", action="store_true", help="restore the two explicit answers")
    parser.add_argument("--write", action="store_true", help="apply the proposal to the supplied files")
    args = parser.parse_args()
    total = 0
    count = 0
    for path in args.files:
        old = path.read_text(encoding="utf-8")
        new = rewrite(old, args.expand)
        if old != new:
            n = abs(new.count("\n") - old.count("\n"))
            count += 1
            total += n
            print(f"{path}  {n} pairs")
            if args.write:
                path.write_text(new, encoding="utf-8")
    print(f"{count} files, {total} pairs", file=sys.stderr)


if __name__ == "__main__":
    main()
