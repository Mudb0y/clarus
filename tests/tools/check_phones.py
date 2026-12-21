"""Replay the spoken examples against the segment compiler after a default zig build."""

import argparse
from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/dev"))
from compare_speech import SAMPLES
from phone_view import explain_phone, query
from spoken import trace


def check(prefix, lang, text):
    base = Path("lang") / lang / "data"
    records = trace(prefix, lang, text, phones=True)
    for phone in records.values():
        query(prefix, base, base / "realise.rules", phone, verify=True)
    print(lang, len(records), "phones,", sum(len(p.segments) for p in records.values()), "segments", flush=True)


def preview(prefix, lang, text, number, expected, **options):
    base = Path("lang") / lang / "data"
    path = base / "realise.rules"
    original = path.read_bytes()
    records = trace(prefix, lang, text, phones=True)
    with redirect_stdout(StringIO()) as output:
        explain_phone(prefix, base, records, number, **options)
    if path.read_bytes() != original or any(s not in output.getvalue() for s in expected):
        raise ValueError(f"{lang} phone {number} expected {expected}\n{output.getvalue()}")
    print(lang, output.getvalue().splitlines()[-1], flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--prefix", type=Path, default=Path("zig-out"))
    prefix = parser.parse_args().prefix
    languages = {"esus" if tag == "es-MX" else tag.lower().replace("-", ""): text for tag, text in SAMPLES.items()}
    if set(languages) != {p.parents[1].name for p in Path("lang").glob("*/data/realise.rules")}:
        parser.error("provide a speech sample for each language")
    for lang, text in languages.items():
        check(prefix, lang, text)
    # A single source line expands into distinct instructions for m and n.
    for lang in ("frca", "frfr"):
        preview(prefix, lang, "Un homme arrive avec une bonne idée.", 2,
                ["when next m,r,n -> link-next", "phone 15 (c)  c n/linked -> c m/linked", "1 of 2 uses"],
                action="link m")
    # One answer can be reached from two phone blocks and different
    # link-next alternatives. A detached edit must select both lines.
    text = "Il sort avec une bonne amie."
    preview(prefix, "frca", text, 3, ["pattern c-word-links", "apply c-word-links", "phone 3 (c:)",
                                     "phone 12 (c)", "2 of 2 uses"], action="plain")
    preview(prefix, "frca", text, 3, ["when next m,r,n -> plain", "otherwise link d", "phone 3 (c:)",
                                     "1 of 1 uses"], action="plain", local=True)
    text = "Hän haluaa huomenna hyvää kahvia."
    preview(prefix, "fifi", text, 1, ["apply vowel-after-h", "phone 1 (A)", "phone 9 (u)",
                                     "phone 17 (y)", "3 of 3 uses"], action="plain")
    preview(prefix, "fifi", text, 1, ["when two-back h -> double-h", "otherwise plain", "phone 1 (A)",
                                     "1 of 1 uses"], action="plain", local=True)
    preview(prefix, "jajp", "今日は晴れです。", 5, ["silent -> c", "1 of 1 uses"], action="plain")
    preview(prefix, "enus", "A bottle of water.", 3, ["F=t -> F=d", "2 of 2 uses"], action="from d")
    preview(prefix, "zhcn", SAMPLES["zh-CN"], 4, ["_j _X -> _X", "2 of 2 uses"], replacement="_X")
    text = "Un barco, un barco. En casa un vaso."
    preview(prefix, "esus", text, 1, ["group labial-context", "m=n -> n", "3 of 3 uses"], action="plain")
    preview(prefix, "esus", text, 1, ["spell n m", "0 of 4 uses"], replacement="m")


if __name__ == "__main__":
    main()
