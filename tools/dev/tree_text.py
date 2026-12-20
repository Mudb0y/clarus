#!/usr/bin/env python3
"""Read Clarus decision trees as plain English. Requires Python 3.10+.

    python3 tools/dev/tree_text.py --out work/tree-text
    python3 tools/dev/tree_text.py --leaf enus realise flap 2

Reads the checkout's CLM sources only. The generated files are a reading aid.
Edit the original model and regenerate the text to see a change.
"""

import argparse
import re
from collections import defaultdict
from dataclasses import dataclass
from functools import cached_property
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

# See src/model/feat_list.h and feat.c. Keep the field names in the index
# inside each file so a reader can connect the question to the source.
FIELDS = {
    "acc_to_come": "number of accented syllables still to come",
    "accent_prev": "previous word's accent", "accent_next": "next word's accent",
    "accents_so_far": "number of accents so far in the phrase",
    "carry": "phrase stress carried into the word",
    "closing_next": "closing pause before the next speech sound",
    "coda_cls": "class immediately after the nucleus within this syllable",
    "dur": "segment duration in ms", "fold": "first transition piece length in ms",
    "h_next": "next pitch target height", "interior": "segment interior length in ms",
    "item_count": "number of targets in this pitch item", "ju_after": "boundary after this unit",
    "ju_before": "boundary before this unit", "kind": "pause kind",
    "last_class": "last pitch target class", "last_dt": "time since the last pitch target in ms",
    "last_h": "last pitch target height", "last_high": "last high pitch target height",
    "law_kind": "pitch law code", "lead": "transition length in ms",
    "mark": "first punctuation byte", "next_cls": "class of the sound after this syllable",
    "next_dur": "next segment duration in ms", "next_lead": "next transition length in ms",
    "next_snd": "sound after the pause", "nseg": "number of segments in this syllable",
    "nuc_dur": "nucleus duration in ms", "nucleus": "nucleus flag",
    "of": "source phoneme", "onset": "onset folded into the transition",
    "onset_cls": "class immediately before the nucleus within this syllable",
    "onset_n": "number of segments before the nucleus", "onset_next": "next segment's onset",
    "p_boundary": "phrase boundary code", "p_break": "phrase break code",
    "p_index": "phrase index", "p_last": "final phrase flag",
    "p_nsyl": "number of syllables in the phrase", "p_nuclear": "phrase nuclear code",
    "p_nword": "number of words in the phrase", "p_phrase": "phrase contour code",
    "p_type": "phrase type", "pause_after": "following pause kind",
    "pause_ms": "pause length in ms", "ph_in_syl": "phoneme index within the syllable",
    "place": "place of articulation", "pos_phrase": "position in the phrase",
    "pos_syl": "position in the syllable", "pos_word": "position in the word",
    "pre_dur": "duration before the nucleus in ms",
    "prev_cls": "class of the sound before this syllable", "prev_dur": "previous segment duration in ms",
    "prev_snd": "sound before the pause", "prev_stress": "stress before the pause",
    "same_phrase": "same phrase flag for the last pitch target", "same_syl_next2": "same syllable flag two segments ahead",
    "same_syl_prev": "same syllable flag for the preceding unit",
    "same_word_next": "same word flag for the next unit",
    "same_word_next2": "same word flag two segments ahead",
    "same_word_prev": "same word flag for the preceding unit",
    "seg_in_syl": "segment index within the syllable",
    "syl_dur": "syllable duration in ms", "syl_from_end": "number of syllables left after this one in the word",
    "syl_in_phrase": "syllable index within the phrase", "syl_in_word": "syllable index within the word",
    "syl_last": "phrase-final syllable flag", "syl_nph": "number of phonemes in the syllable",
    "syl_nseg": "number of segments in the syllable", "syl_to_accent": "distance in syllables to the next accent",
    "syl_to_end": "number of syllables left after this one in the phrase",
    "syl_to_stress": "distance in syllables to the next stress",
    "tail": "release length in ms", "v_class": "voice class", "v_head": "voice head size",
    "v_nf": "number of formants", "v_rate8k": "8 kHz voice flag",
    "w_accent": "word accent", "w_accent_prev": "word accent of the previous segment",
    "w_break": "word break code", "w_class": "word class", "w_emph": "word emphasis",
    "w_first": "phrase-initial word flag", "w_in_phrase": "word index within the phrase",
    "w_last": "phrase-final word flag", "w_nsyl": "number of syllables in the word",
    "w_step": "word step code", "w_to_end": "number of words left after this one in the phrase",
    "w_type": "word type",
}
for key, label in (("ph", "phoneme"), ("snd", "sound"), ("cls", "sound class"),
                   ("tone", "syllable tone"), ("stress", "syllable stress")):
    for suffix, relative in (("", "current"), ("_prev", "previous"), ("_next", "next"),
                             ("_prev2", "second previous"), ("_next2", "second following"),
                             ("_next3", "third following")):
        FIELDS[key + suffix] = f"{relative} {label}"
for distance in (1, 2, 3):
    FIELDS[f"acc_syl{distance}"] = f"word accent at syllable +{distance}"

# Shared enums in src/pack/schema.h, src/utt/utt.h and src/model/feat.h.
CATEGORIES = {
    "class": "none vowel diphthong glide liquid nasal fricative affricate stop flap glottal syllabic pause".split(),
    "place": "none labial labiodental dental alveolar postalveolar retroflex palatal velar uvular glottal".split(),
    "pos": ["only", "first", "middle", "last"],
    "stress": ["unstressed", "primary", "secondary", "Mandarin stress level 3"],
    "onset": ["none", "h", "glottal", "hh"],
    "bool": ["false", "true"],
    "pause": ["none", "boundary", "annotation", "voice change"],
    "juncture": ["none", "syllable", "word", "phrase", "pause", "edge"],
    "carry": ["before the nuclear syllable or reset", "on the nuclear syllable",
              "one syllable past the nuclear syllable", "at least two syllables past the nuclear syllable"],
}

ANCHORS = {
    "S": "segment start", "A": "transition end", "F": "transition split or segment start",
    "R": "release start or segment end", "B": "segment end", "M": "segment midpoint",
    "PA": "previous transition end", "NA": "next transition end", "NF": "next transition split",
    "NB": "next segment end", "N2A": "transition end two segments ahead",
    "N2B": "segment end two ahead", "N3A": "transition end three segments ahead",
    "YNA": "first transition end after this syllable", "YS": "syllable start", "YB": "syllable end",
    "NUS": "nucleus start", "NUA": "nucleus transition end", "NUB": "nucleus segment end",
    "WS": "word start", "WB": "word end", "HS": "phrase start",
}

STAGES = {"realise": "Phonemes to segments", "timing": "Duration and pauses",
          "pitch": "Intonation", "targets": "Synthesis tracks"}


def rows(path):
    # The free-text examples in codes.tsv can use a locale-specific encoding.
    for line in path.read_bytes().splitlines():
        if line.strip() and not line.startswith(b"#"):
            yield [part.decode("ascii") for part in line.split(b"\t", 3)[:3]]


class Model:
    """Read the dictionaries, records and test vectors shared by a file's trees."""

    def __init__(self, path):
        self.path = path
        self.layout = path.suffix == ".layout"
        self.tag = path.parents[1].name
        self.inventory = defaultdict(list)
        self.pause = None
        for domain, symbol, flags in rows(path.with_name("phones.tsv")):
            if domain == "sound" and "pause" in flags.split():
                self.pause = symbol
            self.inventory[domain].append(symbol)
        self.codes = {}
        for column, symbol, number, *_ in rows(path.with_name("codes.tsv")):
            self.codes[column, int(number)] = symbol
        self.domain = {}
        self.symbols = defaultdict(dict)
        self.labels = {}
        self.features = {}
        self.sets = {}
        self.shapes = {}
        self.records = {}
        self.trees = {}
        self.checks = defaultdict(list)
        self.lines = path.read_text(encoding="utf-8").splitlines()
        for i, line in enumerate(self.lines):
            line = line.lstrip()
            if not line or line[0] in "#|?=":
                continue
            op, *args = line.split()
            if op in ("vocab", "special"):
                name, *pairs = args
                if op == "vocab":
                    self.domain[name] = pairs.pop(0).split(":")[0]
                for pair in pairs:
                    symbol, number = pair.rsplit("=", 1)
                    self.symbols[name][symbol] = int(number)
                    self.labels[name, int(number)] = symbol
            elif op == "uses":
                group, field, kind, *voc = args
                self.features[group, field] = voc[0] if kind == "cat" else None
            elif op == "set":
                key, voc, *values = args
                self.sets[key] = tuple(self.number(voc, s) for s in values)
            elif op == "shape":
                self.shapes[args[0]] = args[1:]
            elif op == "pool":
                pool = args[0]
            elif op == "rec":
                self.records[pool, args[0]] = args[1:]
            elif op == ("map" if self.layout else "tree"):
                self.trees[args[0]] = i
            elif self.layout and op == "probe":
                last = len(args) - int(args[-1].startswith("@"))
                self.checks[args[0]].append((i + 1, args[1:last], args[last:]))
            elif op == "check":
                arrow = args.index("->")
                self.checks[args[0]].append((i + 1, args[1:arrow], args[arrow + 1:]))
        # src/model/dur.c scales these lengths in model units. Minimum
        # durations, nominal pauses and voice-change pauses are already in ms.
        self.unit = 1
        if self.layout and path.stem == "timing":
            for line in path.with_suffix(".rules").read_text(encoding="utf-8").splitlines():
                words = line.split()
                if words[:1] == ["units-per-ms"]:
                    self.unit = int(words[1])
        elif "speed.unit" in self.trees:
            self.unit = int(self.lines[self.trees["speed.unit"] + 1].split()[-1])

    def number(self, voc, token):
        symbols = self.symbols[voc]
        return symbols[token] if token in symbols else int(token)

    def label(self, voc, field, n):
        domain = self.domain[voc]
        symbol = self.labels.get((voc, n))
        if n == 65533:
            return "not yet available (65533)"
        if n == 65535:
            return f"{symbol or 'edge'} (65535)"
        if domain == "phoneme" and n == 65534:
            return "inserted sound (65534)"
        if domain == "sound" and symbol and symbol == self.pause:
            return f"pause '{symbol}'"
        if domain in ("phoneme", "sound"):
            return f"'{symbol}'" if symbol else str(n)
        if domain == "code":
            column = "w_accent" if field.startswith(("acc_syl", "accent_", "w_accent")) else field
            symbol = self.codes.get((column, n), symbol)
        elif domain in CATEGORIES and 0 <= n < len(CATEGORIES[domain]):
            symbol = CATEGORIES[domain][n]
        return f"{symbol} ({n})" if symbol and symbol != str(n) else str(n)


@dataclass(slots=True)
class Leaf:
    line: int
    index: int
    value: str


@dataclass(slots=True)
class Test:
    line: int
    step: int
    field: str
    operator: str
    values: tuple
    yes: "Test | Leaf | None" = None
    no: "Test | Leaf | None" = None
    first_no: int = 0

    def matches(self, n):
        return n < self.values[0] if self.operator == "<" else n in self.values


def trace_steps(lines, accent):
    """Expand numbered ranges to tests and ordinals for the witness generator."""
    entry = 0
    pending = 1
    for line, tokens in lines:
        if tokens == ["end"]:
            if pending:
                raise ValueError(f"incomplete diagnostic index at line {line}")
            yield line, tokens
            return
        bounds = tokens[0].split("..")
        first, last = int(bounds[0]), int(bounds[-1])
        if not pending or len(bounds) > 2 or first != entry or last < first:
            raise ValueError(f"invalid diagnostic range at line {line}")
        for test in ([] if accent else tokens[1:]):
            match = re.fullmatch(r"([^@=<]+)([@=<])(.+)", test)
            if not match:
                raise ValueError(f"invalid diagnostic test at line {line}")
            op = {"@": "in", "=": "is", "<": "<"}[match[2]]
            pending += 1
            yield line, ["?", match[1], op, match[3]]
        if last - first >= pending:
            raise ValueError(f"excess diagnostic entries at line {line}")
        while entry <= last:
            yield line, ["=", f"@{entry}"]
            pending -= 1
            entry += 1
    raise ValueError("unterminated diagnostic index")


class Tree:
    def __init__(self, model, name):
        self.model = model
        start = model.trees[name]
        self.line = start + 1
        _, self.name, self.group, self.kind, *rest = model.lines[start].split()
        self.pool = rest[0] if self.kind == "record" else None
        self.tests = []
        self.leaves = []
        self.conditions = {}
        lines = ((i + 1, model.lines[i].split()) for i in range(start + 1, len(model.lines))
                 if model.lines[i].strip() and not model.lines[i].lstrip().startswith("#"))

        if model.layout:
            lines = trace_steps(lines, self.pool == "law")

        def read(depth):
            line, tokens = next(lines)
            if tokens[0].startswith("|"):
                if tokens[0] == "|":
                    level = tokens.count("|")
                    tokens = tokens[level:]
                else:
                    level = int(tokens.pop(0)[1:])
                if depth != level:
                    raise ValueError(f"{model.path}:{line} expected depth {depth}")
            if tokens[0] == "=":
                _, value = tokens
                leaf = Leaf(line, len(self.leaves), value)
                self.leaves.append(leaf)
                return leaf
            if tokens[0] != "?" or tokens[2] not in ("in", "is", "<"):
                raise ValueError(f"{model.path}:{line} unexpected node {tokens}")
            _, field, op, arg = tokens
            voc = model.features[self.group, field]
            values = model.sets[arg] if op == "in" else (model.number(voc, arg),)
            node = Test(line, len(self.tests) + 1, field, op, values)
            self.tests.append(node)
            node.yes = read(depth + 1)
            node.first_no = len(self.leaves)
            node.no = read(depth + 1)
            return node

        self.root = read(0)
        if next(lines)[1] != ["end"]:
            raise ValueError(f"{model.path}:{self.line} extra nodes")
        examples = set()
        for line, args, expected in model.checks[name]:
            inputs = {}
            for arg in args:
                key, value = arg.split("=", 1)
                inputs[key] = model.number(model.features[self.group, key], value)
            node = self.root
            while isinstance(node, Test):
                node = node.yes if node.matches(inputs.get(node.field, 0)) else node.no
            examples.add(node.index)
            answer = [] if model.layout else [node.value]
            if expected not in (answer, [*answer, f"@{node.index}"]):
                raise ValueError(f"{model.path}:{line} expected {expected}, reached {node}")
        self.example = min(sorted(examples or {0}), key=lambda i: sum(map(len, self.path(i))))

    def field_name(self, field):
        if field == "prev_cls" and self.group == "pause":
            return "class of the sound before the pause"
        if self.group == "realise" and field.startswith("cls"):
            return FIELDS[field].replace("sound class", "phoneme class")
        return FIELDS[field]

    def condition(self, field, op, values, yes=True):
        key = field, op, values, yes
        if key not in self.conditions:
            voc = self.model.features[self.group, field]
            if op == "<":
                what = ("less than " if yes else "at least ") + str(values[0])
            else:
                labels = [self.model.label(voc, field, n) for n in values]
                what = ("" if yes else "not ") + ("one of " if len(labels) > 1 else "") + ", ".join(labels)
            self.conditions[key] = f"the {self.field_name(field)} is {what}"
        return self.conditions[key]

    def outcome(self, node):
        if isinstance(node, Test):
            return f"go to step {node.step}"
        if self.model.layout:
            return f"diagnostic entry {node.index}"
        value = node.value
        if self.pool:
            result = f"use record {value}"
        elif self.name == "flap":
            result = f"return phoneme '{self.model.inventory['phoneme'][int(value)]}' ({value})"
        elif self.name.startswith("nucleus.scale"):
            result = f"scale the nucleus duration to {value}%"
        elif self.name == "lead.target":
            result = f"return transition target flag {value}"
        elif self.model.unit > 1 and self.name in ("lead", "span", "tail", "nucleus", "pause.lead", "pause.mark"):
            result = f"return {value} units ({value}/{self.model.unit} ms before scaling)"
        else:
            result = f"return {value}" + (" ms" if self.kind == "ms" else "")
        return f"{result} (leaf {node.index}, line {node.line})"

    def route(self, index):
        node = self.root
        while isinstance(node, Test):
            yes = index < node.first_no
            yield node, yes
            node = node.yes if yes else node.no

    def path(self, index):
        """Intersect repeated membership tests and combine bounds on the same field."""
        groups = defaultdict(list)
        for node, yes in self.route(index):
            groups[node.field].append((node, yes))
        for field, tests in groups.items():
            less = [t.values[0] for t, yes in tests if t.operator == "<" and yes]
            more = [t.values[0] for t, yes in tests if t.operator == "<" and not yes]
            if more:
                yield self.condition(field, "<", (max(more),), False)
            if less:
                yield self.condition(field, "<", (min(less),))
            include = [set(t.values) for t, yes in tests if t.operator != "<" and yes]
            exclude = {n for t, yes in tests if t.operator != "<" and not yes for n in t.values}
            if include or exclude:
                possible = set.intersection(*include) - exclude if include else exclude
                if not possible:
                    yield f"no value of {self.field_name(field)} satisfies this path"
                else:
                    yield self.condition(field, "in", tuple(sorted(possible)), bool(include))

    def witnesses(self):
        """Yield one signed feature assignment for each reachable leaf.

        A threshold changes its answer at the threshold. Membership can
        change at a member and immediately after it. The left ends of
        these intervals suffice, even for values outside the inventory.
        Put zero first so unaffected inputs usually need no assignment.
        """
        cuts = defaultdict(lambda: {0, -(2**31)})
        for test in self.tests:
            axis = cuts[test.field]
            axis.update(test.values)
            if test.operator != "<":
                axis.update(v + 1 for v in test.values if v < 2**31 - 1)
        values = {k: sorted(axis, key=lambda x: (abs(x), x)) for k, axis in cuts.items()}
        allowed = {k: (1 << len(axis)) - 1 for k, axis in values.items()}
        masks = {}
        for test in self.tests:
            key = test.field, test.operator, test.values
            if key not in masks:
                masks[key] = sum(1 << i for i, x in enumerate(values[test.field]) if test.matches(x))

        def visit(t):
            if isinstance(t, Leaf):
                # The lowest set bit gives one surviving value per axis.
                yield t, {k: values[k][(m & -m).bit_length() - 1]
                          for k, m in allowed.items() if not (m & 1)}
                return
            before = allowed[t.field]
            hit = masks[t.field, t.operator, t.values]
            for child, subset in ((t.yes, before & hit), (t.no, before & ~hit)):
                if subset:
                    allowed[t.field] = subset
                    yield from visit(child)
            allowed[t.field] = before

        yield from visit(self.root)

    @cached_property
    def conflicts(self):
        """Find impossible branches using only repeated tests of the same feature.

        A category constraint is either a list of allowed values or its complement.
        Avoid assuming the observed inventory exhausts every possible input.
        """
        limits = {}

        def visit(t, first, end):
            if isinstance(t, Leaf):
                return
            prior = limits.get(t.field)
            if t.operator == "<":
                low, high = prior or (-(2**31), 2**31)
                yes = (low, min(high, t.values[0]))
                no = (max(low, t.values[0]), high)
            else:
                allowed, values = prior or (False, set())
                choices = set(t.values)
                yes = (True, values & choices if allowed else choices - values)
                no = (allowed, values - choices if allowed else values | choices)
            for child, start, stop, rule in ((t.yes, first, t.first_no, yes), (t.no, t.first_no, end, no)):
                empty = rule[0] >= rule[1] if t.operator == "<" else rule[0] and not rule[1]
                if empty:
                    yield start, stop, t
                else:
                    limits[t.field] = rule
                    yield from visit(child, start, stop)
            limits[t.field] = prior

        return list(visit(self.root, 0, len(self.leaves)))

    def record(self, name):
        m = self.model
        values = m.records[self.pool, name]
        if self.pool in ("rec", "tforms"):
            shape, *data = values
            times = m.shapes[shape]
            if self.pool == "rec":
                return ", ".join(f"{v} at {t}" for t, v in zip(times, data, strict=True)) or "no points"
            base = ["anchor segment", "first segment", "preceding segment"][int(data[0])]
            return f"{times[0]} relative to the {base} (base {data[0]})"
        if self.pool == "segs":
            count, *data = map(int, values)
            segments = []
            for i in range(count):
                snd, source, onset = data[3*i:3*i+3]
                origin = ({-1: "unspecified", -2: "inserted", -3: "from flap tree"}[source]
                          if source < 0 else f"'{m.inventory['phoneme'][source]}'")
                segments.append(f"sound '{m.inventory['sound'][snd]}', source {origin}, "
                                f"onset {CATEGORIES['onset'][onset & 3]}" + (", linked" if onset & 4 else ""))
            return " then ".join(segments) or "no separate segment"
        if self.pool == "vrec":
            return ", ".join(f"({f}, {k}, {c})" for f, k, c in zip(*[iter(values)] * 3, strict=True)) or "no codes"
        if self.pool == "law":
            n = int(values[0])
            timing = self.name.startswith("time-")
            width = n + (2 if timing else 1)
            lines = [f"{n} attributes, first matching row wins. Unlisted attributes accept any value."]
            for i in range(1, len(values), width):
                row = values[i:i+width]
                attrs = ", ".join(f"a{k}={v}" for k, v in enumerate(row[:n]) if v != "-32768")
                result = f"span {row[n]}, share {row[n+1]}" if timing else f"height {row[n]}"
                if row[n] == "-32767":
                    result = "fall back to trees" + (f" (share {row[n+1]})" if timing else "")
                lines.append(f"  {attrs or 'any input'} -> {result}")
            return "\n".join(lines)
        raise ValueError(self.pool)

    def header(self):
        yield f"{self.model.tag} / {STAGES[self.model.path.stem]} / {self.name}"
        yield f"Source {self.model.path.relative_to(ROOT)} at line {self.line}."
        yield f"{len(self.tests):,} decisions, {len(self.leaves):,} leaves." if self.tests else "Constant output."
        if self.name == "flap":
            yield "When the segment record requests it, decide which phoneme the flap came from."
        if self.name == "seg":
            yield "Decide which segments a phoneme contributes. A phoneme can give no separate segment."
        if self.name.startswith("nucleus.scale"):
            yield "Apply this percentage to the current nucleus duration, truncating the result."
        if self.name == "lead.target":
            yield "This output controls the timing adjustment for a target at 97% of a vowel transition."
        if self.pool == "vrec":
            yield "Each group of three is one point's voice code (form with flags, k, c). See src/model/voice.h."
        if self.pool == "law":
            yield "Attribute numbers start at zero. See src/model/pitch.h and src/model/pitch_law.c."
        if self.pool in ("rec", "tforms"):
            yield "A>B@p/q means p/q of the way from A to B, truncating toward zero. Offsets are in ms."
            if self.pool == "rec":
                yield "Read the points in order. Repeated times can describe a step."
        yield ""

    def describe_path(self, index):
        for start, stop, test in self.conflicts:
            if start <= index < stop:
                yield f"Unreachable leaf {index}. Conflicting tests on {test.field}."
                for node, yes in self.route(index):
                    if node.field == test.field:
                        rule = self.condition(node.field, node.operator, node.values, yes)
                        yield f"- Step {node.step} requires that {rule}."
                    if node is test:
                        break
                break
        if self.tests:
            yield f"Conditions for leaf {index} (all must hold)"
            for rule in self.path(index):
                yield f"- {rule[0].upper()}{rule[1:]}."
        else:
            yield "This tree always gives the same answer."
        leaf = self.leaves[index]
        answer = self.outcome(leaf)
        yield answer[0].upper() + answer[1:] + "."
        if self.pool:
            yield f"Record {leaf.value} = {self.record(leaf.value)}"

    def glossary(self, names):
        if self.pool in ("rec", "tforms"):
            times = set()
            for name in names:
                shape = self.model.records[self.pool, name][0]
                for form in self.model.shapes[shape]:
                    times.update(re.findall("[A-Z][A-Z0-9]*", form))
            if times:
                yield ""
                yield "Time anchors"
                for key in sorted(times):
                    yield f"{key} = {ANCHORS[key]}"
        fields = sorted({t.field for t in self.tests})
        if fields:
            yield ""
            yield "Source features"
            for field in fields:
                yield f"{field} = {self.field_name(field)}"

    def render(self, index=None):
        yield from self.header()
        if index is not None or not self.tests:
            index = index or 0
            yield from self.describe_path(index)
            yield from self.glossary([self.leaves[index].value])
            return
        if len(self.leaves) <= 8:
            for leaf in self.leaves:
                yield from self.describe_path(leaf.index)
                yield ""
        else:
            yield "Example path"
            yield from self.describe_path(self.example)
            yield ""
        for start, stop, test in self.conflicts:
            which = f"Leaf {start} is" if stop == start + 1 else f"Leaves {start} through {stop - 1} are"
            yield f"{which} unreachable. Step {test.step} contradicts an earlier test on {test.field}."
            yield ""
        yield "Full tree"
        for t in self.tests:
            condition = self.condition(t.field, t.operator, t.values)
            yield (f"Step {t.step} (line {t.line}). If {condition}, {self.outcome(t.yes)}. "
                   f"Otherwise {self.outcome(t.no)}.")
        names = dict.fromkeys(leaf.value for leaf in self.leaves)
        if self.pool:
            yield ""
            yield "Records"
            for name in names:
                yield f"Record {name} = {self.record(name)}"
        yield from self.glossary(names)


def export(out):
    languages = dict(re.findall(r'\{ "([a-z]{4})", "[^"]+", "([^"]+)"',
                                (ROOT / "src/api/library.c").read_text(encoding="utf-8")))
    totals = [0, 0, 0, 0]
    blocked = 0
    report = ["Contradictory paths", "",
              "On each path below, the same feature would have to satisfy incompatible tests.",
              "All leaves remain in the export. This check considers each feature independently.",
              "Other combinations may never occur in real speech.", ""]
    index = ["# Clarus decision trees", "",
             "Choose a language, then a stage and output. Each text file covers one tree.", "",
             "For a short example, read the [US English flap rule](enus/realise/flap.txt) "
             "or [nucleus duration adjustment](enus/timing/nucleus.scale1.txt).", "",
             "## Languages", ""]
    for folder in sorted((ROOT / "lang").glob("*/data")):
        tag = folder.parent.name
        title = languages.get(tag, tag)
        page = [f"# {title} ({tag})", "", "[All languages](../INDEX.md)", ""]
        count = 0
        for path in sorted(folder.glob("*.clm"), key=lambda p: list(STAGES).index(p.stem)
                           if p.stem in STAGES else len(STAGES)):
            model = Model(path)
            if not model.trees:
                continue
            stage = path.stem
            target = out / tag / stage
            target.mkdir(parents=True, exist_ok=True)
            page.extend([f"## {STAGES[stage]}", ""])
            for name in model.trees:
                if not re.fullmatch(r"[a-zA-Z0-9_.-]+", name):
                    raise ValueError(f"{path} unsafe output name {name!r}")
                tree = Tree(model, name)
                for start, stop, test in tree.conflicts:
                    blocked += stop - start
                    which = f"leaf {start}" if stop == start + 1 else f"leaves {start} through {stop - 1}"
                    report.append(f"{tag}/{stage}/{name}.txt, {which}")
                    for node, yes in tree.route(start):
                        if node.field == test.field:
                            rule = tree.condition(node.field, node.operator, node.values, yes)
                            report.append(f"  Step {node.step} (line {node.line}) requires that {rule}.")
                        if node is test:
                            break
                    report.append("")
                with (target / f"{name}.txt").open("w", encoding="utf-8") as f:
                    for line in tree.render():
                        print(line, file=f)
                page.append(f"- [{name}]({stage}/{name}.txt) — {len(tree.leaves):,} "
                            + ("leaves" if tree.tests else "leaf, constant"))
                count += 1
                totals[0] += 1
                totals[1] += len(tree.tests)
                totals[2] += len(tree.leaves)
                totals[3] += len(model.checks[name])
            page.append("")
        if count:
            (out / tag / "INDEX.md").write_text("\n".join(page), encoding="utf-8")
            index.append(f"- [{title}]({tag}/INDEX.md) — {count} trees")
            print(f"{tag}  {count} trees", flush=True)
    stats = (f"{totals[0]:,} trees, {totals[1]:,} decisions, {totals[2]:,} leaves. "
             f"Passed {totals[3]:,} source checks.")
    if blocked:
        report.insert(2, f"{blocked:,} leaves have conflicting tests.\n")
        (out / "CONFLICTS.txt").write_text("\n".join(report), encoding="utf-8")
        index.extend(["", f"[Contradictory paths](CONFLICTS.txt) cover {blocked:,} leaves."])
    index.extend(["", "## Reading a tree", "",
                  "Each path groups repeated tests on the same feature. All its conditions must hold. "
                  "For the exact order of tests, start at step 1 in the full tree. "
                  "Line numbers refer to the original CLM. Leaf numbers start at zero.", "",
                  "Quoted symbols use this language’s Clarus alphabet. Case matters. "
                  "An edge means a value is outside the available context. "
                  "The marker notyet means the engine has not computed that value yet. "
                  "Some codes have only numeric names.", "",
                  "The files cover CLM trees, including constant trees. Separate tables, "
                  "formulas and engine adjustments can affect the final speech. "
                  "Edit the source CLM to change the model.", "", stats, ""])
    (out / "INDEX.md").write_text("\n".join(index), encoding="utf-8")
    print(stats)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    action = parser.add_mutually_exclusive_group(required=True)
    action.add_argument("--out", type=Path, help="directory for the complete text export")
    action.add_argument("--leaf", nargs=4, metavar=("LOCALE", "MODEL", "TREE", "NUMBER"),
                        help="print the path to one zero-based leaf")
    args = parser.parse_args()
    if args.out:
        export(args.out)
        return
    tag, stage, name, number = args.leaf
    path = ROOT / "lang" / tag / "data" / f"{stage}.clm"
    if not re.fullmatch("[a-z]{4}", tag) or stage not in STAGES or not path.is_file():
        parser.error("unknown locale or model")
    model = Model(path)
    if name not in model.trees:
        parser.error(f"choose a tree from {', '.join(model.trees)}")
    tree = Tree(model, name)
    if not number.isdecimal() or int(number) >= len(tree.leaves):
        parser.error(f"choose a leaf from 0 to {len(tree.leaves) - 1}")
    print("\n".join(tree.render(int(number))))


if __name__ == "__main__":
    main()
