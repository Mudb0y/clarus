#!/usr/bin/env python3
"""Check the US delivery rules against an installation with the rules omitted.

    python3 -B tests/tools/check_delivery.py control candidate

These five texts have identical words and segment plans on both sides.
Request syllabic L explicitly since ordinary US speech now uses xl.
"""

import argparse
import csv
from pathlib import Path
import subprocess
import tempfile


def render(prefix, path, text):
    path.mkdir()
    cmd = [prefix / "tools/clarus-stage", "-L", "enus", "-A", "-w", path / "audio.wav"]
    for stage in ("L3", "L5", "LE"):
        cmd.extend(["--emit", f"{stage}={path}/{stage}"])
    subprocess.run([*cmd, "--", text], check=True, stdout=subprocess.DEVNULL)


def rows(path):
    with path.open(encoding="latin1", newline="") as stream:
        return list(csv.DictReader(stream, delimiter="\t"))


def targets(path, sound, track):
    """Return pairs of (time relative to segment start in ms, target value)."""
    starts = {s["seg"]: int(s["start_ms"]) for s in rows(path / "L3") if s["sound"] == sound}
    return [(int(p["time_ms"]) - starts[p["seg"]], int(p["value"])) for p in rows(path / "L5")
            if p["kind"] == "point" and p["seg"] in starts and p["param"] == track]


def check(control, candidate, text, probes):
    with tempfile.TemporaryDirectory() as tmp:
        a, b = Path(tmp) / "old", Path(tmp) / "new"
        render(control, a, text)
        render(candidate, b, text)
        if (a / "L3").read_bytes() != (b / "L3").read_bytes():
            raise ValueError(f"{text} changed the plan")
        # A pitch change can shift sample offsets even with the same ms plan.
        # Hold the payload fixed and check the measured offset bound separately.
        limit = 5 if ("p", "F0") in probes else 0
        events = [(path / "LE").read_bytes().splitlines() for path in (a, b)]
        for old, new in zip(*events, strict=True):
            i, event = old.split(b"	", 1)
            j, other = new.split(b"	", 1)
            if event != other or abs(int(i) - int(j)) > limit:
                raise ValueError(f"{text} changed event {old!r} to {new!r}")
        if (a / "audio.wav").read_bytes() == (b / "audio.wav").read_bytes():
            raise ValueError(f"{text} unchanged audio")
        for (sound, track), expected in probes.items():
            pair = (targets(a, sound, track), targets(b, sound, track))
            if pair != expected:
                raise ValueError(f"{text} {sound} {track}: expected {expected}, got {pair}")
            print(text, sound, track, pair[0], "->", pair[1])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("control", type=Path)
    parser.add_argument("candidate", type=Path)
    args = parser.parse_args()
    a, b = args.control, args.candidate
    check(a, b, "Computer.", {
        ("x", "F1"): ([(20, 540), (91, 540)], [(40, 470), (91, 470)]),
    })
    check(a, b, "Computer hardware, thread.", {
        ("p", "F0"): ([(19, 901)], [(19, 1044), (245, 1222)]),
    })
    check(a, b, "`[.1te.0bL].", {
        ("L", "F1"): ([(30, 400), (154, 400)], [(30, 450), (154, 450)]),
        ("L", "B2"): ([(30, 100), (154, 100)], [(30, 200), (154, 200)]),
        ("L", "B3"): ([(30, 150), (154, 150)], [(30, 400), (154, 400)]),
        ("L", "AV"): ([(1, 54), (154, 50)], [(1, 49), (154, 45)]),
    })
    check(a, b, "`[.1sIm.0pL] `[.1pi.0pL].", {
        ("L", "AV"): ([(51, 54), (134, 50), (51, 52), (188, 49)],
                      [(16, 49), (134, 45), (16, 47), (188, 44)]),
    })
    check(a, b, "Shirt.", {
        ("R", "F1"): ([(40, 440), (152, 440)], [(10, 440), (152, 440)]),
        ("R", "AV"): ([(1, 54), (192, 52)], [(1, 54), (192, 52)]),
    })


if __name__ == "__main__":
    main()
