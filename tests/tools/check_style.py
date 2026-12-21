#!/usr/bin/env python3
"""Verify the Linden example with ordinary speech and a fixed timing plan.

Pass two Clarus installation prefixes, the default build and the build with
-Dstyle=docs/examples/linden.style. No reference models are required.
"""

import argparse
import csv
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/dev"))
import compare_stages


def render(prefix, path, plan=None, text="Take a walk."):
    path.mkdir()
    cmd = [prefix / "tools/clarus-stage", "-L", "enus", "-v", "2",
           "-w", path / "voice.wav"]
    for stage in ("L3", "L5", "L6", "LE"):
        cmd.extend(["--emit", f"{stage}={path}/{stage}.tsv"])
    if plan:
        cmd.extend(["--force", f"L3={plan}"])
    else:
        cmd.extend(["--", text])
    subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL)
    return path


def rows(path, level):
    # Preserve arbitrary language bytes while reading the ASCII plan columns.
    with (path / f"{level}.tsv").open(encoding="latin1", newline="") as stream:
        return list(csv.DictReader(stream, delimiter="\t"))


def check(ok, message):
    if not ok:
        raise ValueError(message)


def verify(base, styled, output):
    old = render(base, output / "base")
    new = render(styled, output / "linden")
    before = rows(old, "L3")
    after = rows(new, "L3")
    check([s["sound"] for s in before] == ["t", "e", "k", "x", "w", "c", "k", "_"],
          "unexpected US English control utterance")
    print("Segment  Stress  Duration (ms)  Lead (ms)")
    for a, b in zip(before, after, strict=True):
        check((a["sound"], a["syll_stress"]) == (b["sound"], b["syll_stress"]),
              "the performance changed the segment or stress")
        print(f'{a["sound"]:>7}  {a["syll_stress"]:>6}  {a["dur_ms"]:>4} -> {b["dur_ms"]:<4}   '
              f'{a["lead_ms"]:>3} -> {b["lead_ms"]}')
    check(int(after[1]["dur_ms"]) > int(before[1]["dur_ms"]), "expected a longer stressed vowel")
    check(int(after[3]["dur_ms"]) < int(before[3]["dur_ms"]), "expected a shorter weak vowel")
    check(int(after[1]["lead_ms"]) > int(before[1]["lead_ms"]), "expected a longer transition")
    for artifact in ("voice.wav", "L6.tsv", "LE.tsv"):
        check((old / artifact).read_bytes() != (new / artifact).read_bytes(), f"unchanged {artifact}")

    verify_fixed(base, styled, output, old, {"F0", "F1"})

    # A light schwa after /k/ has no explicit F2 or F3 targets. After /l/
    # the same weak vowel has all three, and is again segment 3.
    example = output / "friend"
    example.mkdir()
    other = render(base, example / "base", text="Call a friend.")
    verify_fixed(base, styled, example, other, {"F0", "F1", "F2", "F3"})


def verify_fixed(base, styled, output, old, expected):
    before = rows(old, "L3")
    check(before[3]["sound"] == "x" and before[3]["syll_stress"] == "0",
          "expected a weak vowel at segment 3")
    # Reuse the same plan on BOTH sides. This isolates operations on pitch
    # and formants from the effects of timing on target selection.
    fixed = [render(p, output / name, old / "L3.tsv")
             for p, name in ((base, "control"), (styled, "fixed"))]
    for level in ("L3", "LE"):
        check((fixed[0] / f"{level}.tsv").read_bytes() == (fixed[1] / f"{level}.tsv").read_bytes(),
              f"fixed timing changed {level}")
    check((fixed[0] / "voice.wav").read_bytes() != (fixed[1] / "voice.wav").read_bytes(),
          "fixed timing should still change the sound")
    blends = {"F1": (500, 18), "F2": (1500, 15), "F3": (2500, 8)}
    seen = set()
    for a, b in zip(*(rows(path, "L5") for path in fixed), strict=True):
        value, got = int(a.pop("value")), int(b.pop("value"))
        check(a == b, f"changed target identity or time at point {a['point']}")
        target = a["param"]
        seg = int(a["seg"])
        want = value
        if a["kind"] == "point" and value > 0:
            if target == "F0" and before[seg]["syll_stress"] in ("0", "1"):
                pct = 105 if before[seg]["syll_stress"] == "1" else 98
                want = value * pct // 100
            elif seg == 3 and target in blends:
                center, weight = blends[target]
                delta = abs(center - value) * weight // 100
                want += delta if center > value else -delta
        check(want == got, f"{target} at segment {seg} expected {want}, got {got}")
        if value != got and target not in seen:
            print(f"Fixed timing, segment {seg} {target} {value} -> {got}")
            seen.add(target)
    check(expected <= seen, f"missing pitch or vowel edits {expected - seen}")


def check_languages(base, styled):
    fields = ("sound", "stress", "syll", "syll_stress", "word", "w_accent", "phrase")
    changed = total = 0
    for tag in compare_stages.SAMPLES:
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            session = compare_stages.sample_session(path, tag)
            a, b = path / "base", path / "styled"
            compare_stages.render(base, a, session)
            compare_stages.render(styled, b, session)
            before, after = rows(a, "L3"), rows(b, "L3")
            count = 0
            for x, y in zip(before, after, strict=True):
                check(all(x[k] == y[k] for k in fields), f"{tag} changed the linguistic plan")
                count += x["dur_ms"] != y["dur_ms"]
            check(count and (a / "audio.wav").read_bytes() != (b / "audio.wav").read_bytes(),
                  f"{tag} expected Linden to change timing and audio")
            print(f"{tag} changed {count} of {len(before)} durations")
            changed += count
            total += len(before)
    print(f"{changed} of {total} durations changed across the sample set")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("base", type=Path)
    parser.add_argument("styled", type=Path)
    parser.add_argument("--out", type=Path, help="keep the renders in a new directory")
    parser.add_argument("--all-languages", action="store_true", help="also check all 15 language samples")
    args = parser.parse_args()
    if args.out:
        args.out.mkdir(parents=True)
        verify(args.base, args.styled, args.out)
    else:
        with tempfile.TemporaryDirectory() as output:
            verify(args.base, args.styled, Path(output))
    if args.all_languages:
        check_languages(args.base, args.styled)


if __name__ == "__main__":
    main()
