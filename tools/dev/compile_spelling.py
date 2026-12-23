"""Compile the experimental English spelling rules for the native probe."""

from pathlib import Path
import re
from string import ascii_lowercase

RULES = Path(__file__).with_name("spelling") / "english.rules"
LETTERS = ascii_lowercase
PHONES = "pbtdkgfvTDszSZhCJmnGlrywiIeEAacoUuHxXRYWONML"
VOWELS = "iIeEAa@coUuHxXRYWONML"
ACCENTS = ["plain", "weak", "secondary", "tonic", "compound"]
CONTEXT = re.compile(r"(\^?[a-zA-Z]*)\[([a-z]+)\]([a-zA-Z]*\$?)")


class Pool:
    def __init__(self):
        self.data = bytearray()
        self.offsets = {}

    def add(self, text):
        if text not in self.offsets:
            self.offsets[text] = len(self.data)
            self.data.extend(text.encode("ascii") + b"\0")
        if len(self.data) > 65536:
            raise ValueError("the string pool needs wider offsets")
        return self.offsets[text]


def sounds(text, british, marked=False):
    valid = PHONES + ("@" if british else "")
    if marked:
        if text.count("1") != 1 or not re.fullmatch(f"(?:[012][{VOWELS}]|[{valid}])+", text) or (
                not british and "@" in text):
            raise ValueError(f"expected a marked reading with one primary stress, got {text!r}")
        return text
    parts = text.split("/")
    if len(parts) > 2 or not all(p == "-" or p and not set(p).difference(valid) for p in parts):
        raise ValueError(f"invalid grapheme output {text!r}")
    parts = [p.replace("-", "") for p in parts]
    if len(parts) == 1:
        parts *= 2
    if len({bool(set(p).intersection(VOWELS)) for p in parts}) != 1:
        raise ValueError(f"only the strong form or only the weak form has a vowel in {text!r}")
    return parts


def compile_rules(source):
    """Use one pool and an index by first letter. Keep order within each letter."""
    pool = Pool()
    pool.add("")
    groups, exceptions, rows = {}, {}, {}
    defaults = set()
    for number, line in enumerate(source.splitlines(), 1):
        fields = line.partition("#")[0].split()
        if not fields:
            continue
        try:
            accent = fields.pop() if fields[-1] in ACCENTS else "plain"
            if accent != "plain" and (not fields or "[" not in fields[0]):
                raise ValueError("stress requires a grapheme pattern")
            if len(fields) not in (2, 3):
                raise ValueError("expected a pattern, a US reading and an optional GB reading")
            pattern, us, gb = fields[0], fields[1], fields[-1]
            if re.fullmatch("[A-Z]", pattern):
                if len(fields) != 2 or pattern in groups or not re.fullmatch("[a-z]+", us):
                    raise ValueError("invalid or duplicate letter class")
                groups[pattern] = pool.add(us)
                continue
            if pattern.startswith("!"):
                word = pattern[1:]
                if not re.fullmatch("[a-z]+", word) or word in exceptions:
                    raise ValueError("invalid or duplicate exception")
                exceptions[word] = (pool.add(word), pool.add(sounds(us, False, True)),
                                    pool.add(sounds(gb, True, True)))
                continue
            match = CONTEXT.fullmatch(pattern)
            if not match or pattern in rows:
                raise ValueError("invalid or duplicate context")
            left, key, right = match.groups()
            if key[0] in defaults:
                raise ValueError(f"unreachable after [{key[0]}]")
            if any(c.isupper() and c not in groups for c in left + right):
                raise ValueError("undefined letter class")
            if not left and not right and len(key) == 1:
                defaults.add(key)
            a, b = sounds(us, False), sounds(gb, True)
            if bool(set(a[0]).intersection(VOWELS)) != bool(set(b[0]).intersection(VOWELS)):
                raise ValueError("dialects disagree about the presence of a vowel")
            if accent != "plain" and not set(a[0]).intersection(VOWELS):
                raise ValueError("stress requires a vowel")
            if accent in ("weak", "secondary") and not left.startswith("^"):
                raise ValueError("initial stress needs a left anchor")
            if accent in ("tonic", "compound") and not right.endswith("$"):
                raise ValueError("final stress needs a right anchor")
            rows[pattern] = (pool.add(key), pool.add(left[::-1]), pool.add(right),
                             *map(pool.add, a + b), ACCENTS.index(accent))
        except ValueError as exc:
            raise ValueError(f"line {number} ({line.split()[0]}): {exc}") from exc
    missing = sorted(set(LETTERS) - defaults)
    if missing:
        raise ValueError(f"no default for {', '.join(missing)}")
    if len(rows) > 65535:
        raise ValueError("too many grapheme rules")

    def first(pattern):
        return pattern.split("[")[1][0]

    def array(decl, values):
        rows = ["    {" + ", ".join(map(str, v)) + "}" for v in values]
        return f"static const {decl}[] = {{\n" + ",\n".join(rows) + "\n};\n"

    ordered = sorted(rows, key=first)
    starts = [sum(first(p) < c for p in ordered) for c in LETTERS] + [len(ordered)]
    return ("/* Generated by compile_spelling.py. */\n"
            + "enum { " + ", ".join("ACCENT_" + a.upper() for a in ACCENTS) + " };\n"
            + "static const char pool[] = {\n"
            + "\n".join("    " + ", ".join(map(str, pool.data[i:i+24])) + ","
                        for i in range(0, len(pool.data), 24)) + "\n};\n"
            + array("struct group groups", [(ord(c), v) for c, v in groups.items()] + [(0, 0)])
            + array("struct exception exceptions", [*exceptions.values(), (0, 0, 0)])
            + "static const uint16_t start[] = {" + ", ".join(map(str, starts)) + "};\n"
            + array("struct grapheme steps", [rows[p] for p in ordered]))


def generate(folder):
    (folder / "spelling_data.h").write_text(compile_rules(RULES.read_text(encoding="ascii")),
                                            encoding="ascii")
