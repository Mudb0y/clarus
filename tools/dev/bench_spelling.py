#!/usr/bin/env python3
"""Measure isolated English spelling against the checked-in pronunciation dictionaries.

    python3 -B tools/dev/bench_spelling.py zig-out --sample development

The model and the dictionary share source material. These are compatibility
scores. A separate set of words is reserved for evaluating rule changes.
"""

import argparse
from collections import defaultdict
from dataclasses import dataclass
from pathlib import Path
import re
import subprocess
import tempfile
from zlib import crc32

from compare_spellings import ROOT, build, read, samples

LOCALES = (("enus", "en-US"), ("engb", "en-GB"))
READING = re.compile(r"(?:\.[012][A-Za-z@?]+)+")
NO_MARKS = str.maketrans("", "", ".012")


def lexicon(locale):
    readings = defaultdict(list)
    path = ROOT / "lang" / locale / "data/lexicon.tsv"
    for line in path.read_text(encoding="ascii").splitlines():
        if not line or line.startswith("#"):
            continue
        word, value = line.split("\t")
        if not re.fullmatch("[a-z]{3,18}", word) or not re.search("[aeiouy]", word):
            continue
        if not READING.fullmatch(value):
            raise ValueError(f"{path} has an unexpected reading for {word!r}: {value!r}")
        readings[word].append(value)
    return readings


def sample_words(readings, sample, limit=None):
    """Keep the same spelling on the same side of the split in both locales."""
    def order(word):
        return crc32(word.encode("ascii")), word

    groups = {"development": range(1), "evaluation": range(1, 5), "all": range(16)}
    words = [w for w in readings if order(w)[0] >> 28 in groups[sample]]
    return sorted(words, key=order)[:limit]


def distance(left, right):
    """Minimum single-phone insertions, deletions and substitutions."""
    row = list(range(len(right) + 1))
    for i, a in enumerate(left, 1):
        next_row = [i]
        for j, b in enumerate(right, 1):
            next_row.append(min(row[j] + 1, next_row[-1] + 1, row[j - 1] + (a != b)))
        row = next_row
    return row[-1]


@dataclass(frozen=True)
class Reading:
    marked: str
    phones: str
    stress: str
    syllables: tuple

    @classmethod
    def parse(cls, text):
        if not READING.fullmatch(text):
            raise ValueError(f"invalid reading {text!r}")
        parts = text.split(".")[1:]
        return cls(text, text.translate(NO_MARKS), "".join(p[0] for p in parts),
                   tuple(p[1:] for p in parts))


@dataclass
class Scores:
    words: int = 0
    exact: int = 0
    phones: int = 0
    syllables: int = 0
    stress: int = 0
    errors: int = 0
    reference_length: int = 0
    spelled: int = 0

    def add(self, actual, variants, spelled):
        self.words += 1
        self.spelled += spelled
        self.exact += actual in variants
        self.phones += any(actual.phones == v.phones for v in variants)
        self.syllables += any(actual.syllables == v.syllables for v in variants)
        self.stress += any(actual.stress == v.stress for v in variants)
        # Compare with the closest listed phone string. A tie uses lexicon order.
        delta, index = min((distance(actual.phones, v.phones), i) for i, v in enumerate(variants))
        self.errors += delta
        self.reference_length += len(variants[index].phones)

    def report(self, tag, method, seconds):
        values = [self.exact, self.phones, self.syllables, self.stress]
        match = [f"{value * 100 / self.words:.2f}" for value in values]
        print(tag, method, self.words, *match, f"{100 * self.errors / self.reference_length:.2f}",
              self.spelled, f"{seconds * 1e6 / self.words:.2f}", sep="\t", flush=True)


def isolated(probe, tag, words):
    payload = "".join(word + "\n" for word in words).encode("ascii")
    cmd = [probe, tag, "--isolated"]
    lines = subprocess.check_output(cmd, input=payload).decode("ascii").splitlines()
    if not words or len(lines) != len(words) + 1:
        raise ValueError(f"{tag} returned {len(lines)} lines for {len(words)} words")
    marker, ticks, rate = lines.pop().split("\t")
    if marker != "ticks" or int(ticks) < 0 or int(rate) <= 0:
        raise ValueError(f"invalid CPU timer for {tag}")
    rows = []
    for word, line in zip(words, lines):
        fallback, phones = line.split("\t")
        if fallback not in ("0", "1") or not READING.fullmatch(phones):
            raise ValueError(f"{tag} cannot read {word!r}: {line!r}")
        rows.append((Reading.parse(phones), fallback == "1"))
    return rows, int(ticks) / int(rate)


def score(words, dictionary, rows, show=0):
    result = Scores()
    for word, (got, fallback) in zip(words, rows, strict=True):
        variants = [Reading.parse(entry) for entry in dictionary[word]]
        result.add(got, variants, fallback)
        if show and got not in variants:
            print(word, got.marked, *dictionary[word], sep="\t")
            show -= 1
    return result


def short_spellings():
    """Exhaust closed stems and their final-e counterparts over a fixed alphabet."""
    return [onset + vowel + coda for onset in "bcdfghjklmnprstvz"
            for vowel in "aeiou" for coda in "bdfgklmnpstxz"]


def short_report(network, rules):
    """Compare two simple shapes, including invented spellings with no reference."""
    print("locale\tshape\twords\tchanged\tdifferent_phones\tdifferent_stress")
    for ending, shape in (("", "CVC"), ("e", "CVCe")):
        words = [w + ending for w in short_spellings()]
        for _, tag in LOCALES:
            original, _ = isolated(network, tag, words)
            candidate, _ = isolated(rules, tag, words)
            changed = phones = stress = 0
            for (a, _), (b, _) in zip(original, candidate, strict=True):
                changed += a != b
                phones += a.phones != b.phones
                stress += a.stress != b.stress
            print(tag, shape, len(words), changed, phones, stress, sep="\t", flush=True)


def overlap(words, reference, network, rules):
    """Measure changed readings separately from differences in reference coverage."""
    same = both = original = candidate = 0
    for word, (a, _), (b, _) in zip(words, network, rules, strict=True):
        same += a == b
        left = a.marked in reference[word]
        right = b.marked in reference[word]
        both += left and right
        original += left and not right
        candidate += right and not left
    return same, both, original, candidate, len(words) - both - original - candidate


def usage(network, rules):
    """Run the actual front end. Changes must be confined to fallback users."""
    print("locale\tsample\twords\tfallback\tchanged")
    for tag, name, words in samples():
        original, candidate = read(network, tag, words), read(rules, tag, words)
        calls = changed = 0
        for word, (count, before), (trial, after) in zip(words, original, candidate, strict=True):
            if count != trial or (not count and before != after):
                raise ValueError(f"{tag} {word!r} changed outside the spelling fallback")
            calls += count > 0
            changed += before != after
        print(tag, name, len(words), calls, changed, sep="\t", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("prefix", type=Path)
    parser.add_argument("--sample", choices=["development", "evaluation", "all"], default="development")
    parser.add_argument("--method", choices=["network", "rules", "both"], default="network")
    parser.add_argument("--usage", action="store_true", help="compare normal fallback use and short spellings with --method both")
    parser.add_argument("--limit", type=int, help="maximum spellings per locale")
    parser.add_argument("--show", type=int, default=0, help="print this many mismatches per locale")
    args = parser.parse_args()
    if (args.limit is not None and args.limit < 1) or args.show < 0:
        parser.error("--limit must be positive and --show must be nonnegative")
    if args.usage and args.method != "both":
        parser.error("--usage requires --method both")
    print("locale\tmethod\twords\texact%\tphones%\tsyllables%\tstress%\tphone_error%\tspelled\tus/word")
    with tempfile.TemporaryDirectory() as tmp:
        methods = ["network", "rules"] if args.method == "both" else [args.method]
        probes = {name: build(args.prefix, Path(tmp) / name, trial=name == "rules")
                  for name in methods}
        comparisons = []
        for locale, tag in LOCALES:
            reference = lexicon(locale)
            words = sample_words(reference, args.sample, args.limit)
            results = {}
            for method, probe in probes.items():
                results[method], elapsed = isolated(probe, tag, words)
                score(words, reference, results[method], args.show).report(tag, method, elapsed)
            if args.method == "both":
                counts = overlap(words, reference, results["network"], results["rules"])
                comparisons.append((tag, len(words), *counts))
        if comparisons:
            print("locale\twords\tidentical\tboth_exact\tnetwork_only\trules_only\tneither")
            for row in comparisons:
                print(*row, sep="\t", flush=True)
        if args.usage:
            usage(probes["network"], probes["rules"])
            short_report(probes["network"], probes["rules"])


if __name__ == "__main__":
    main()
