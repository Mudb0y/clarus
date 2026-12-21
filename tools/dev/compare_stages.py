#!/usr/bin/env python3
"""Compare speech and diagnostic traces from two builds of clarus-stage.

    python3 tools/dev/compare_stages.py before after
    python3 tools/dev/compare_stages.py before x86 --emulator qemu-i386
"""

import argparse
from pathlib import Path
import subprocess
import tempfile

from compare_speech import SAMPLES


TRACES = ("L3", "L5", "L6", "LE", "features", "phones", "heights", "holds", "segs", "cuts")
ENCODINGS = {"plpl": "utf-8", "kokr": "cp949", "jajp": "cp932", "zhcn": "gb2312", "zhtw": "big5"}


def render(prefix, path, session, emulator=None):
    path.mkdir()
    cmd = [prefix / "tools/clarus-stage", "--session", session, "-w", path / "audio.wav"]
    for stage in TRACES:
        cmd.extend(["--emit", f"{stage}={path}/{stage}.tsv"])
    if emulator:
        cmd.insert(0, emulator)
    subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL)


def language_code(tag):
    return "esus" if tag == "es-MX" else tag.replace("-", "").lower()


def sample_session(path, tag):
    lang = language_code(tag)
    text = SAMPLES[tag].encode(ENCODINGS.get(lang, "cp1252"))
    escaped = "".join(f"\\x{b:02x}" for b in text)
    session = path / "say.cls"
    session.write_text(f"lang {lang}\ntext {escaped}\nthen\n", encoding="ascii")
    return session


def compare(args, path, tag):
    session = sample_session(path, tag)
    a, b = path / "reference", path / "candidate"
    render(args.reference, a, session)
    render(args.candidate, b, session, args.emulator)
    for name in ["audio.wav", *(f"{stage}.tsv" for stage in TRACES)]:
        old, new = (v.joinpath(name).read_bytes() for v in (a, b))
        if old != new:
            pos = next((i for i, pair in enumerate(zip(old, new)) if pair[0] != pair[1]),
                       min(len(old), len(new)))
            raise ValueError(f"{tag} {name} differs at byte {pos} ({len(old)} vs {len(new)} bytes)")
        if name == "audio.wav" and len(old) <= 44:
            raise ValueError(f"{tag} missing samples")
        if name in ("L3.tsv", "L5.tsv", "L6.tsv", "LE.tsv") and len(old.splitlines()) < 2:
            raise ValueError(f"{tag} missing {name} rows")
    print(f"{tag} WAV and {len(TRACES)} traces match", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("--emulator", help="run the candidate through this executable")
    parser.add_argument("--language", action="append", choices=SAMPLES)
    args = parser.parse_args()
    if args.reference.resolve() == args.candidate.resolve():
        parser.error("use distinct installation prefixes")
    for tag in args.language or SAMPLES:
        with tempfile.TemporaryDirectory() as tmp:
            compare(args, Path(tmp), tag)


if __name__ == "__main__":
    main()
