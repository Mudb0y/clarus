#!/usr/bin/env python3
"""Make a US English listening comparison and optionally verify a third build.

    python3 -B tools/dev/compare_english.py before after --out listening
    python3 -B tools/dev/compare_english.py before after --out listening --reference direct

Supply installation prefixes. The optional reference is a build of the
integrated PRs before moving the adjustments into delivery.rules.
"""

import argparse
import csv
from pathlib import Path
import tempfile
import wave

from compare_stages import TRACES, render


EXAMPLES = {
    14: "A little bottle.",
    15: "Audio. Audition.",
    16: "Setup. Start of the day.",
    17: "Computer.",
    18: "Computer setup, thread.",
    19: "Actually, usually, unusually.",
    20: "I'm gonna go.",
    21: "Hello there.",
    22: "What a blessed relief that was.",
    23: "You should go.",
    24: "On your screen.",
    25: "Table.",
    26: "Simple people.",
    27: "Are you sure?",
}


def frames(path):
    with wave.open(str(path), "rb") as wav:
        if wav.getparams()[:3] != (1, 2, 11025) or not wav.getnframes():
            raise ValueError(f"{path}: expected mono 16-bit 11025 Hz speech")
        return wav.readframes(wav.getnframes())


def check_reference(actual, expected, number):
    for name in ["audio.wav", *(f"{stage}.tsv" for stage in TRACES)]:
        if (actual / name).read_bytes() != (expected / name).read_bytes():
            raise ValueError(f"PR {number}: {name} differs from the direct integration")


def example(args, number, text, tmp):
    session = tmp / "say.cls"
    session.write_text(f"lang enus\ntext {text}\nthen\n", encoding="ascii")
    for mode in ("before", "after", "reference"):
        prefix = getattr(args, mode)
        if prefix:
            render(prefix, tmp / mode, session)
    if args.reference:
        check_reference(tmp / "after", tmp / "reference", number)
    old, new = (tmp / name / "audio.wav" for name in ("before", "after"))
    a, b = frames(old), frames(new)
    if a == b:
        raise ValueError(f"PR {number}: listening example has no change")
    for mode, source in (("before", old), ("after", new)):
        (args.out / f"{number}-{mode}.wav").write_bytes(source.read_bytes())
    return a, b


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("before", type=Path)
    parser.add_argument("after", type=Path)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--reference", type=Path)
    args = parser.parse_args()
    args.out.mkdir(exist_ok=True, parents=True)
    with wave.open(str(args.out / "pairs.wav"), "wb") as stream, \
            (args.out / "index.tsv").open("w", newline="", encoding="utf-8") as index:
        stream.setparams((1, 2, 11025, 0, "NONE", "not compressed"))
        table = csv.writer(index, delimiter="\t", lineterminator="\n")
        table.writerow(["PR", "before_seconds", "after_seconds", "text"])
        for number, text in EXAMPLES.items():
            with tempfile.TemporaryDirectory() as tmp:
                a, b = example(args, number, text, Path(tmp))
            start = stream.tell()
            stream.writeframesraw(a + bytes(2 * 4410))
            second = stream.tell()
            stream.writeframesraw(b + bytes(2 * 11025))
            table.writerow([number, f"{start / 11025:.3f}", f"{second / 11025:.3f}", text])
            print(number, text, flush=True)


if __name__ == "__main__":
    main()
