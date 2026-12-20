#!/usr/bin/env python3
"""Factor repeated decisions into editable, reversible CLM shorthand (Python 3.10+).

    python3 tools/dev/tree_rules.py --out work/shared-rules
    python3 tools/dev/tree_rules.py --expand work/shared-rules/enus/targets.clm.rules > work/targets.clm

The experiment keeps the original predicate, leaf order, record names, and
debug entries. Expand a file before passing it to clarus-datac.
"""

import argparse
from collections import Counter, defaultdict
from pathlib import Path
import re
import sys

from tree_text import Leaf, Model, ROOT, Tree

FORMANTS = ("F1", "F2", "F3", "F4", "F5")

# Both compilation and expansion use the existing record pools. A missing
# record is an exception, never a request to create or approximate a target.
RULES = {
    "short": "Below the local interior-duration threshold, replace both targets with the floor of their mean. Keep the time anchors.",
    "shift": "Shift both formant targets by the same signed 50 or 100 units. Keep the time anchors.",
    "offset": "For a formant-count or sample-rate test, add 3903 to each negative stored endpoint. This is a record encoding relationship.",
    "reduce": "Scale the nucleus to 90% when both local accent and carry tests pass. Use 100% in both other cases.",
    "fold-h": "Keep the segment and its source phoneme. Change an empty onset to a folded h.",
    "link": "Keep the segment, source and onset. Set the link bit for a sound carried into a later word.",
    "tonal": "Change the upper component of a Mandarin pitch code by a signed step. Keep the lower seven bits.",
    "same": "Reuse the same answer on both branches. Keep both leaf numbers for tracing.",
}


class Pool:
    def __init__(self):
        self.rows = {}
        self.names = {}

    def add(self, name, values, shaped):
        key = (values[0], *map(int, values[1:])) if shaped else tuple(map(int, values))
        self.rows[name] = key
        self.names.setdefault(key, name)

    def derive(self, rule, base, step=0):
        """Return the record for the other branch. None means no exact match."""
        if rule not in RULES:
            raise ValueError(f"unknown rule {rule}")
        if rule == "same":
            return base
        if rule == "tonal":
            return str(int(base) + 128 * step)
        row = self.rows[base]
        if rule in ("link", "fold-h"):
            count, sound, source, flags = row
            if count != 1 or flags & (4 if rule == "link" else 3):
                return None
            return self.names.get((1, sound, source, flags | (4 if rule == "link" else 1)))
        shape, x, y = row
        if rule == "short":
            x = y = (x + y) // 2
        elif rule == "shift":
            x, y = x + step, y + step
        elif rule == "offset":
            x, y = (v + 3903 if v < 0 else v for v in (x, y))
        else:
            raise ValueError(f"unknown rule {rule}")
        return self.names.get((shape, x, y))


def shorthand(t, n, pool, tonal):
    """Match one specific node. Never infer a rule for a whole language."""
    if not isinstance(n.yes, Leaf) or not isinstance(n.no, Leaf):
        return None
    a, b = n.yes.value, n.no.value
    test = " ".join(t.model.lines[n.line - 1].split()[-3:])
    if a == b:
        return f"!same {test} {a}"
    if t.pool == "rec" and t.name in FORMANTS:
        x, y = pool.rows[a], pool.rows[b]
        if len(x) != 3 or len(y) != 3 or x[0] != y[0]:
            return None
        if n.field == "interior" and n.operator == "<" and y[1] != y[2] and pool.derive("short", b) == a:
            return f"!short {n.values[0]} {b}"
        if n.field in ("v_nf", "v_rate8k") and min(x[1:]) < 0 and pool.derive("offset", a) == b:
            return f"!offset {test} {a}"
        step = y[1] - x[1]
        if abs(step) in (50, 100) and pool.derive("shift", a, step) == b:
            return f"!shift {test} {a} {step:+d}"
    if t.pool == "segs" and len(pool.rows[a]) == 4:
        for rule in ("fold-h", "link"):
            if pool.derive(rule, a) == b:
                return f"!{rule} {test} {a}"
    if tonal and t.name.startswith("h-") and n.field in ("p_nsyl", "syl_in_phrase"):
        step, rem = divmod(int(b) - int(a), 128)
        if not rem and step:
            return f"!tonal {test} {a} {step:+d}"
    return None


def reduction(tree):
    # Both orders occur. Preserve the order, even though AND commutes,
    # because the two 100% results correspond to distinct leaf numbers.
    if tree.name != "nucleus.scale1" or len(tree.tests) != 2:
        return None
    a, b = tree.tests
    if a.yes is not b or {a.field, b.field} != {"carry", "w_accent"}:
        return None
    if [v.value for v in tree.leaves] != ["90", "100", "100"]:
        return None
    conditions = [" ".join(tree.model.lines[n.line - 1].split()[-3:]) for n in (a, b)]
    return "!reduce " + " ".join(conditions)


def expand_rule(prefix, expr, pool):
    rule, *args = expr[1:].split()
    child = prefix + "| " if prefix else ""
    if rule == "reduce":
        a, op, x, b, op2, y = args
        grandchild = child + "| " if child else ""
        return [f"{prefix}? {a} {op} {x}", f"{child}? {b} {op2} {y}",
                grandchild + "= 90", grandchild + "= 100", child + "= 100"]
    if rule == "short":
        limit, b = args
        test = f"interior < {limit}"
        a = pool.derive(rule, b)
    else:
        test = " ".join(args[:3])
        a = args[3]
        step = int(args[4]) if rule in ("shift", "tonal") else 0
        if len(args) != (5 if rule in ("shift", "tonal") else 4):
            raise ValueError(f"unexpected arguments to {rule}")
        b = pool.derive(rule, a, step)
    if a is None or b is None:
        raise ValueError(f"no matching record for {expr}")
    return [f"{prefix}? {test}", f"{child}= {a}", f"{child}= {b}"]


MACRO = re.compile(r"^([ |]*)(!.*)$")


def expand(lines):
    """Decode a standalone file using only its own records and definitions."""
    reading = False
    records = Pool()
    for i, line in enumerate(lines, 1):
        if line.startswith("pool "):
            _, name, kind, *_ = line.split()
            reading = name in ("rec", "segs")
            shaped = kind == "shaped"
        elif line == "end":
            reading = False
        elif reading and line.lstrip().startswith("rec "):
            _, name, *values = line.split()
            records.add(name, values, shaped)
        match = MACRO.match(line)
        if match:
            try:
                yield from expand_rule(*match.groups(), records)
            except (ValueError, KeyError, IndexError) as err:
                raise ValueError(f"line {i} ({line.strip()}): {err}") from err
        else:
            yield line


class Summary:
    def __init__(self):
        self.by_tag = defaultdict(Counter)
        self.samples = defaultdict(dict)
        self.interior = 0
        self.limits = Counter()
        self.tracks = Counter()
        self.decisions = self.before = self.after = self.files = 0

    def add(self, t, n, expr):
        rule = expr.split()[0][1:]
        tag = t.model.tag
        self.by_tag[tag][rule] += 1
        if rule == "short":
            self.limits[n.values[0]] += 1
            self.tracks[t.name] += 1
        if tag in self.samples[rule]:
            return
        if rule == "reduce":
            conditions = [t.condition(test.field, test.operator, test.values) for test in t.tests]
            detail = "use 90% when " + " and ".join(conditions) + "."
        else:
            a, b = n.yes.value, n.no.value
            if t.pool:
                a, b = t.record(a), t.record(b)
            detail = f"if {t.condition(n.field, n.operator, n.values)}, use {a}. Otherwise use {b}."
        self.samples[rule][tag] = (f"{t.model.path.stem}.{t.name}, line {n.line}", detail)

    def report(self):
        totals = sum(self.by_tag.values(), Counter())
        total = sum(totals.values()) + totals["reduce"]
        yield "# Shared Clarus tree rules"
        yield ""
        yield (f"Factored **{total:,} of {self.decisions:,} decisions** ({total/self.decisions:.2%}) "
               f"across {len(self.by_tag)} locales. All {self.files} expanded files matched their "
               f"originals byte for byte. The text went from {self.before:,} to {self.after:,} bytes. "
               "The engine reads the expanded models.")
        yield ""
        yield ("Each rule applies only after the parent tests in its tree pass. Counts measure stored "
               "occurrences, independent of how often the engine reaches them during speech. "
               "All other branches remain literal, including exceptions to the patterns below.")
        yield ""
        yield "## Short formant transitions"
        yield ""
        yield (f"Of {self.interior:,} interior-length tests with two immediate leaves on F1–F5, "
               f"{totals['short']:,} ({totals['short']/self.interior:.2%}) give two different targets "
               "on the long side and their midpoint twice on the short side, rounded down. "
               "The anchors stay the same. The cutoff varies by context. "
               f"The remaining {self.interior - totals['short']:,} splits do not use this formula.")
        yield ""
        yield "The most frequent cutoffs are " + ", ".join(
            f"{k} ms ({v:,})" for k, v in self.limits.most_common(6)) + "."
        yield ""
        yield "Matches by track are " + ", ".join(f"{k} ({v:,})" for k, v in sorted(self.tracks.items())) + "."
        yield ""
        yield "## Occurrences by locale"
        yield ""
        yield ("Each entry in the reduce column accounts for two decisions. "
               "All other entries account for one each. The same column counts duplicate results. "
               "The examples below cite original source lines and use the local phoneme alphabet.")
        yield ""
        yield "| Locale | " + " | ".join(RULES) + " |"
        yield "|---|" + "---:|" * len(RULES)
        for tag, counts in [*sorted(self.by_tag.items()), ("Total", totals)]:
            yield "| " + tag + " | " + " | ".join(f"{counts[k]:,}" for k in RULES) + " |"
        for rule, description in RULES.items():
            yield ""
            yield f"## !{rule}"
            yield ""
            yield description
            yield ""
            for tag, (source, detail) in sorted(self.samples[rule].items()):
                yield f"- {tag} {source} — {detail}"
        yield ""


def factor(m, summary):
    pool = Pool()
    for (name, key), fields in m.records.items():
        if name in ("segs", "rec"):
            pool.add(key, fields, name == "rec")
    tonal = "frame.tonal" in m.trees and m.lines[m.trees["frame.tonal"] + 1].strip() == "= 1"
    start = 0
    for name in m.trees:
        t = Tree(m, name)
        summary.decisions += len(t.tests)
        whole = reduction(t)
        for n in t.tests:
            if t.pool == "rec" and t.name in FORMANTS and n.field == "interior":
                if isinstance(n.yes, Leaf) and isinstance(n.no, Leaf):
                    summary.interior += 1
            expr = whole or shorthand(t, n, pool, tonal)
            if not expr:
                continue
            at = n.line - 1
            prefix = m.lines[at].split("?", 1)[0]
            replacement = expand_rule(prefix, expr, pool)
            if m.lines[at:at+len(replacement)] != replacement:
                continue
            summary.add(t, n, expr)
            yield from m.lines[start:at]
            yield prefix + expr
            start = at + len(replacement)
            if whole:
                break
    yield from m.lines[start:]


def export(out):
    summary = Summary()
    for path in sorted(ROOT.glob("lang/*/data/*.clm")):
        m = Model(path)
        lines = list(factor(m, summary))
        encoded = ("\n".join(lines) + "\n").encode()
        before = path.read_bytes()
        restored = ("\n".join(expand(lines)) + "\n").encode()
        if restored != before:
            raise ValueError(f"{path} failed round trip")
        summary.files += 1
        summary.before += len(before)
        summary.after += len(encoded)
        dest = out / m.tag / (path.name + ".rules")
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(encoded)
        print(f"{m.tag} {path.stem} {len(before)} -> {len(encoded)} bytes", flush=True)
    (out / "REPORT.md").write_text("\n".join(summary.report()), encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--out", type=Path, help="directory for the factored models and report")
    group.add_argument("--expand", type=Path, help="expand one file to standard output")
    args = parser.parse_args()
    if args.out:
        export(args.out)
    else:
        with args.expand.open(encoding="utf-8") as f:
            try:
                for line in expand(line.rstrip("\n") for line in f):
                    sys.stdout.buffer.write((line + "\n").encode())
            except ValueError as err:
                parser.error(str(err))


if __name__ == "__main__":
    main()
