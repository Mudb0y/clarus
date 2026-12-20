"""Reproduce the sound and stress checks for the controls in docs/EXCITATION.md.

Run from the checkout after zig build host. The amounts are editable.
"""

import argparse
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/dev"))
from compare_targets import stage_rules
from rule_view import coverage, scope_lines
from tree_text import rows


def check(prefix, base, aspiration):
    language = base.parent.name
    track = "AH" if aspiration else "AV"
    inputs = [base / f for f in ("phones.tsv", "mouth.tsv", "codes-core.tsv", "codes.tsv")]
    inputs.extend(stage_rules(base, "targets"))
    inputs.append(base / "targets.layout")

    def report(feature):
        command = [prefix / "host/clarus-datac", "--coverage", track + "/" + feature, *inputs]
        return subprocess.check_output(command).splitlines()

    filename = "aspiration.rules" if aspiration else "voicing.rules"
    lines = (base / filename).read_text(encoding="utf-8").splitlines()
    sounds = [name for kind, name, _ in rows(base / "phones.tsv") if kind == "sound"]
    classes = {name: group for kind, name, group in rows(base / "phones-features.tsv") if kind == "sound"}
    controls = {"vowel-drop": "vowel"}
    if aspiration:
        names = ("rhotic-outer", "rhotic-middle") if language == "itit" else ("rhotic-high", "rhotic-low")
        controls = dict.fromkeys(names, "liquid")
    elif language in ("enus", "engb"):
        controls.update({"primary-vowel-drop": "vowel", "nasal-drop": "nasal"})
    elif language == "frfr":
        controls["rhotic-drop"] = "liquid"
    elif language in ("zhcn", "zhtw"):
        controls["diphthong-drop"] = "diphthong"

    regions = report("snd")
    all_lines = set()
    for name, group in controls.items():
        selected = scope_lines(lines, track, name)
        entries, partial, labels = coverage(regions, selected, sounds)
        if not entries or any(classes.get(label) != group for label in labels):
            raise ValueError(f"{language} {name} expected {group}, got {labels}")
        if name == "rhotic-drop" and labels != ["r"]:
            raise ValueError(f"{language} {name} also reaches {labels}")
        if aspiration and (labels != ["R"] or (all_lines and all_lines != selected)):
            raise ValueError(f"{language} {name} must cover the same R-only pulses, got {labels}")
        if name == "primary-vowel-drop":
            stress = coverage(report("stress"), selected, ["none", "primary", "secondary", "mandarin"])
            if stress != (entries, partial, ["primary"]):
                raise ValueError(f"{language} {name} inconsistent stress coverage {stress[2]}")
        print(language, name, len(selected), len(entries), len(partial), flush=True)
        all_lines.update(selected)

    entries, partial, _ = coverage(regions, all_lines, sounds)
    return len(all_lines), len(entries), len(partial)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--prefix", type=Path, default=Path("zig-out"))
    parser.add_argument("--aspiration", action="store_true", help="check the AH rhotic pulses")
    args = parser.parse_args()
    print("Language Control Answers Entries Partial")
    files = sorted(Path("lang").glob("*/data/voicing.rules"))
    if len(files) != 15:
        parser.error("run from a checkout with all 15 language definitions")
    if args.aspiration:
        files = [p for p in files if p.parents[1].name in ("eses", "esus", "fifi", "itit")]
    counts = [check(args.prefix, path.parent, args.aspiration) for path in files]
    print("All controls", *map(sum, zip(*counts)))
