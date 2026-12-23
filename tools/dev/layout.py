#!/usr/bin/env python3
"""Check diagnostic numbering and find a concrete input for an ordered row."""

import argparse
from collections import defaultdict
import hashlib
from pathlib import Path
import re
import sys


STAGES = ("timing", "pitch", "targets")


class Layout:
    """The diagnostic interface only. Answers live in the speech rules."""

    def __init__(self, path):
        self.path = path
        self.symbols = defaultdict(dict)
        self.features = {}
        self.sets = {}
        self.maps = {}
        self.lines = path.read_text(encoding="utf-8").splitlines()
        for i, line in enumerate(self.lines):
            if not line or line[0] in " #":
                continue
            op, *args = line.split()
            if op in ("vocab", "special"):
                for pair in args[2 if op == "vocab" else 1:]:
                    symbol, number = pair.rsplit("=", 1)
                    self.symbols[args[0]][symbol] = int(number)
            elif op == "uses":
                group, field, kind, *voc = args
                self.features[group, field] = voc[0] if kind == "cat" else None
            elif op == "set":
                key, voc, *values = args
                self.sets[key] = tuple(self.number(voc, s) for s in values)
            elif op == "map":
                self.maps[args[0]] = i

    def number(self, voc, token):
        symbols = self.symbols[voc]
        return symbols[token] if token in symbols else int(token)

    def entries(self, name):
        """Each row adds guards, yields one or more ordinals and consumes that many guards."""
        start = self.maps[name]
        _, _, group, kind, *rest = self.lines[start].split()
        accent = kind == "record" and rest == ["law"]
        entry, pending = 0, 1
        for i in range(start + 1, len(self.lines)):
            words = self.lines[i].split()
            if not words or words[0].startswith("#"):
                continue
            if words == ["end"]:
                if pending:
                    raise ValueError(f"{name} has no fallback")
                return
            bounds = words[0].split("..")
            first, last = int(bounds[0]), int(bounds[-1])
            if not pending or len(bounds) > 2 or first != entry or last < first:
                raise ValueError(f"{name} invalid range on line {i+1}")
            guards = []
            for token in ([] if accent else words[1:]):
                match = re.fullmatch(r"([^@=<]+)([@=<])(.+)", token)
                if not match:
                    raise ValueError(f"{name} invalid guard on line {i+1}")
                field, op, arg = match.groups()
                voc = self.features[group, field]
                values = self.sets[arg] if op == "@" else (self.number(voc, arg),)
                guards.append((field, op, values))
                pending += 1
            if last - first >= pending:
                raise ValueError(f"{name} excess entries on line {i+1}")
            while entry <= last:
                yield entry, guards
                guards = []
                pending -= 1
                entry += 1
        raise ValueError(f"{name} missing end")

    def witnesses(self, name):
        """Yield an assignment per ordinal, or None for an impossible intersection.

        A threshold changes its answer at the threshold. Membership can
        change at a member and immediately after it. Use one sample from
        every such interval, preferring zero when the input is immaterial.
        """
        cuts = defaultdict(lambda: {0, -(2**31)})
        for _, guards in self.entries(name):
            for field, op, values in guards:
                cuts[field].update(values)
                if op != "<":
                    cuts[field].update(v + 1 for v in values if v < 2**31 - 1)
        samples = {k: sorted(axis, key=lambda x: (abs(x), x)) for k, axis in cuts.items()}
        allowed = {k: (1 << len(axis)) - 1 for k, axis in samples.items()}
        masks, prefix, changes = {}, [], []

        def narrow(field, mask):
            changes.append((field, allowed[field]))
            allowed[field] &= mask

        for entry, guards in self.entries(name):
            for guard in guards:
                field, op, values = guard
                if guard not in masks:
                    masks[guard] = sum(1 << i for i, x in enumerate(samples[field])
                                       if (x < values[0] if op == "<" else x in values))
                prefix.append((field, masks[guard], len(changes)))
                narrow(field, masks[guard])
            yield entry, ({k: samples[k][(m & -m).bit_length() - 1]
                           for k, m in allowed.items() if not (m & 1)}
                          if all(allowed.values()) else None)
            # Later rows with the same prefix can win only where the
            # consumed guard failed. Undo everything local to that guard.
            if prefix:
                field, mask, mark = prefix.pop()
                while len(changes) > mark:
                    key, prior = changes.pop()
                    allowed[key] = prior
                narrow(field, ~mask)


def compare_maps(before, after):
    """Allow a set to become an equality only if they name the same value."""
    def interface(layout):
        # Exclude just the set declarations and ordinal rows. Compare
        # vocabulary bindings, probes and accent signatures verbatim.
        ordinary = False
        for line in layout.lines:
            words = line.split()
            if not words or words[0].startswith("#") or words[0] == "set":
                continue
            if words[0] == "map":
                ordinary = words[3:] != ["record", "law"]
            elif words[0] == "end":
                ordinary = False
            elif ordinary:
                continue
            yield words

    def normalized(guards):
        return [(field, "=" if op == "@" and len(values) == 1 else op, values)
                for field, op, values in guards]

    if list(interface(before)) != list(interface(after)) or list(before.maps) != list(after.maps):
        raise ValueError(f"{after.path} changed layout interface")
    for name in before.maps:
        old, new = before.entries(name), after.entries(name)
        for (i, a), (j, b) in zip(old, new, strict=True):
            if i != j or normalized(a) != normalized(b):
                raise ValueError(f"{after.path} changed {name} entry {i}")


def compare_reference(path, root):
    """The only permitted change to the expected sheet is its layout digest."""
    sheet = Path("tests/expected") / path.parents[1].name / (path.stem + ".expected")

    def payload(directory):
        digest = hashlib.sha256((directory / path).read_bytes()).hexdigest().encode()
        key = b"layout " + digest
        content = (directory / sheet).read_bytes()
        if content.count(key) != 1:
            raise ValueError(f"{directory / sheet} does not match its layout")
        return content.replace(key, b"layout")

    if payload(root) != payload(Path.cwd()):
        raise ValueError(f"{sheet} changed expected answers")
    compare_maps(Layout(root / path), Layout(path))


def check(path, witnesses):
    sheet = Path("tests/expected") / path.parents[1].name / (path.stem + ".expected")
    lines = (s.split() for s in sheet.read_text().splitlines() if s and not s.startswith("#"))
    if next(lines, None) != ["layout", hashlib.sha256(path.read_bytes()).hexdigest()]:
        raise ValueError(f"{path} differs from the layout used by {sheet}")
    layout = Layout(path)
    counts = {}
    for words in lines:
        if words[0] == "pool":
            for row in lines:
                if row == ["end"]:
                    break
            continue
        if words[0] != "answers" or len(words) != 2 or words[1] in counts:
            raise ValueError(f"{sheet} expected an output")
        name, count = words[1], 0
        for row in lines:
            if row == ["end"]:
                break
            if len(row) < 2 or int(row[0]) != count:
                raise ValueError(f"{sheet} invalid offset in {name}")
            count += len(row) - 1
        else:
            raise ValueError(f"{sheet} missing end of {name}")
        counts[name] = count
    if list(layout.maps) != list(counts):
        raise ValueError(f"{sheet} output names or order differ")
    skipped = 0
    for name in counts:
        count = 0
        for _, inputs in (layout.witnesses(name) if witnesses else layout.entries(name)):
            count += 1
            skipped += inputs is None
        if count != counts[name]:
            raise ValueError(f"{sheet} expected {count} answers for {name}")
    return sum(counts.values()), skipped


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compare", type=Path, metavar="ROOT",
                        help="compare all numbered guards and answer sheets with a second checkout")
    parser.add_argument("--check-entries", action="store_true", help="also check input reachability")
    parser.add_argument("--language", help="check a single four-letter language directory")
    parser.add_argument("--stage", choices=STAGES)
    args = parser.parse_args()
    if args.language and not re.fullmatch("[a-z]{4}", args.language):
        parser.error("use a four-letter language directory")
    found = total = skipped = 0
    for directory in sorted(Path("lang").glob((args.language or "????") + "/data")):
        if not (directory.parent / "module.zon").exists():
            continue
        for stage in (args.stage,) if args.stage else STAGES:
            path = directory / (stage + ".layout")
            if args.compare:
                compare_reference(path, args.compare)
            count, missing = check(path, args.check_entries)
            total += count
            skipped += missing
            found += 1
    if not found:
        parser.error("no language inputs found")
    print(f"{found} layouts and {total} expected entries match")
    if args.check_entries:
        print(f"{total - skipped} reachable entries, {skipped} unreachable")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, IndexError, KeyError) as error:
        sys.exit(str(error))
