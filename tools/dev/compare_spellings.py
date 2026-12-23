#!/usr/bin/env python3
"""Compare English pronunciation and spelling fallback use in two installations.

    python3 -B tools/dev/compare_spellings.py work/baseline zig-out

Requires native static libraries and a compiler with GNU ld --wrap support.
No tracing code is added to either engine. Counts refer to test inputs,
not to the frequency of unknown words in everyday text.
"""

import argparse
import os
from pathlib import Path
import random
import re
import shlex
import string
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[2]
STEMS = """can to rose magic vast eye door happy press invent angry start fear
           walk stew run runny read world main three top bank milk test ally
           hope ship author cross zip tralen mirk xispo""".split()


def cases(locale):
    words = set()
    for path in (ROOT / "lang" / locale / "cases").glob("*.tsv"):
        for line in path.read_bytes().splitlines():
            match = re.match(rb"([a-z]+(?:'[a-z]+)?)\tpron:", line)
            if match:
                words.add(match[1].decode("ascii"))
    return sorted(words)


def affixed():
    group = None
    for line in (ROOT / "lang/en/data/affixes.rules").read_text(encoding="utf-8").splitlines():
        row = line.partition("#")[0].strip()
        if not row:
            continue
        if row.startswith("["):
            group = row
            continue
        if group not in ("[prefixes]", "[suffixes]", "[clitics]"):
            raise ValueError(f"unknown affix group {group!r}")
        spelling = row.split()[0]
        for stem in STEMS:
            yield spelling + stem if group == "[prefixes]" else stem + spelling


def build(prefix, output, *, trial=False):
    cc = shlex.split(os.environ.get("CC", "cc"))
    experiment = []
    if trial:
        from compile_spelling import generate
        generate(output.parent)
        experiment = ["-DCLARUS_TRIAL_SPELLING", "-I", output.parent,
                      ROOT / "tools/dev/probes/spelling_rules.c"]
    subprocess.run([*cc, "-std=c11", "-Os", *experiment, "-DCLARUS_RULE_VM", "-I", ROOT / "include", "-I", ROOT / "src",
                    "-Wl,--wrap=clarus_g2p_exec", ROOT / "tools/dev/probes/spellings.c",
                    prefix / "lib/libclarus-static.a", "-pthread", "-o", output], check=True)
    return output


def read(probe, tag, words, disable=False):
    cmd = [probe, tag]
    if disable:
        cmd.append("--disable")
    data = "".join(word + "\n" for word in words).encode("ascii")
    rows = subprocess.check_output(cmd, input=data).splitlines()
    if not words or len(rows) != len(words):
        raise ValueError(f"{probe} {tag} returned {len(rows)} readings for {len(words)} inputs")
    results = []
    for row in rows:
        count, phones = row.split(b"\t", 1)
        results.append((int(count), phones))
    return results


def compare(before, after, tag, name, words):
    original = read(before, tag, words)
    current = read(after, tag, words)
    for word, left, right in zip(words, original, current):
        if left != right:
            raise ValueError(f"{tag} {word!r} (call count, phones) changed from {left} to {right}")
    hits = sum(count > 0 for count, _ in original)
    print(f"{tag} {name} matched, {hits} of {len(words)} inputs reached the fallback")
    if name == "cases":
        if not hits:
            raise ValueError(f"{tag} probe did not observe the fallback, check linker wrapping")
        disabled = read(after, tag, words, disable=True)
        changed = sum(a[1] != b[1] for a, b in zip(current, disabled))
        print(f"{tag} {changed} case readings changed when disabling the fallback")


def samples():
    rng = random.Random(3141)
    for locale, tag in (("enus", "en-US"), ("engb", "en-GB")):
        yield tag, "cases", cases(locale)
        yield tag, "affixes", list(affixed())
        generated = ["".join(rng.choices(string.ascii_lowercase, k=rng.randint(3, 19)))
                     for _ in range(1600)]
        yield tag, "generated", generated


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        before = build(args.reference, Path(tmp) / "before")
        after = build(args.candidate, Path(tmp) / "after")
        for tag, name, words in samples():
            compare(before, after, tag, name, words)


if __name__ == "__main__":
    main()
