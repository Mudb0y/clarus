#!/usr/bin/env python3
"""Propose explicit spelling families from one or more matching Clarus verb tables.

Read original Clarus TSV files or a headerless clarus-datac table:verbs dump.
Write the body of a verbs source to standard output. Keep the corresponding
data origin and attribution in the header when using the result.
"""

import argparse
import re
import sys
from pathlib import Path


# Only complete sets earn a pattern. Order breaks ties between spellings
# sharing a form. This infers spelling relationships, not lexical senses.
PATTERNS = {
    "regular": "- s ed ing",
    "drop-e": "e es ed ing",
    "plus-es": "- es ed ing",
    "final-y": "y ies ied ying",
    "add-k": "c cs cked cking",
    "keep-e": "e es ed eing",
    "final-ie": "ie ies ied ying",
}
for letter in "bcdfghjklmnprstvwxyz":
    PATTERNS["double-" + letter] = f"{letter} {letter}s {letter*2}ed {letter*2}ing"
ROLES = ("base", "third", "past", "ing")


def read_table(path):
    words = {}
    for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if line.startswith("#") or not line:
            continue
        if not re.fullmatch(r"[a-z]{1,64}\tverb(-noun)?", line):
            raise ValueError(f"{path}:{number} expected a spelling and verb or verb-noun")
        word, kind = line.split("\t")
        if word in words:
            raise ValueError(f"{path}:{number} duplicate {word}")
        words[word] = kind
    if not words:
        raise ValueError(f"{path} has no verb forms")
    return words


def group(words):
    remaining = set(words)
    families = {}
    ordered = sorted(words)
    for name, spec in PATTERNS.items():
        endings = [s if s != "-" else "" for s in spec.split()]
        for base in ordered:
            if base not in remaining or not base.endswith(endings[0]):
                continue
            stem = base.removesuffix(endings[0])
            forms = [stem + s for s in endings]
            if remaining.issuperset(forms):
                families[base] = (name, forms)
                remaining.difference_update(forms)
    for word in remaining:
        families[word] = ("only", [word])
    return families


def render(words, families):
    yield "# Replace the base ending to spell the base, third person, past and -ing forms."
    yield "# A dash is the empty ending. 'only' lists a single spelling."
    used = {name for name, _ in families.values()}
    for name, spec in PATTERNS.items():
        if name in used:
            yield f"@pattern {name} {spec}"
    yield ""
    yield "# noun= lists the forms also tagged as nouns in the source."
    for word, (name, forms) in sorted(families.items()):
        nouns = [role for role, form in zip(ROLES, forms) if words[form] == "verb-noun"]
        yield f"{word} {name}" + (" noun=" + ",".join(nouns) if nouns else "")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("tables", type=Path, nargs="+")
    args = parser.parse_args()
    try:
        words = read_table(args.tables[0])
        for path in args.tables[1:]:
            if read_table(path) != words:
                raise ValueError(f"{path} differs from {args.tables[0]}")
    except (OSError, ValueError) as error:
        parser.error(str(error))
    families = group(words)
    singles = sum(name == "only" for name, _ in families.values())
    print(f"{len(words)} forms, {len(families) - singles} families, {singles} single spellings",
          file=sys.stderr)
    print("\n".join(render(words, families)))


if __name__ == "__main__":
    main()
