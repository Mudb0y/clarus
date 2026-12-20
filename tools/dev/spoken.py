"""Read clarus-stage segment, feature and pitch traces for rule_view."""

import csv
from dataclasses import dataclass
from itertools import chain, pairwise
from pathlib import Path
import shutil
import subprocess
import tempfile

from tree_text import CATEGORIES

VOWELS = {CATEGORIES["class"].index(name) for name in ("vowel", "diphthong")}


@dataclass
class Segment:
    number: int
    stretch: int
    sound: str
    start: int
    duration: int
    lead: int
    role: str
    vectors: dict[str, dict[str, str]]

    def summary(self):
        transition = "yes" if "transition" in self.vectors else "-"
        return (f"{self.number:5}  {self.sound:8} {self.start:7} {self.duration:7} {self.lead:7}"
                f"  {self.role:9}  {transition}")

    def context(self, layout, track):
        key = "targets" if layout.stem == "targets" else track
        if key not in self.vectors:
            raise ValueError(f"segment {self.number} ({self.sound}, {self.role}) has no {track} input")
        # A trace contains the full engine vector. The compiler takes only
        # fields declared by the language for this feature set.
        group = "dur" if key in ("nucleus", "consonant") else "local"
        with layout.open(encoding="utf-8") as source:
            fields = [line.split()[2] for line in source if line.startswith(f"uses {group} ")]
        vector = self.vectors[key]
        missing = set(fields).difference(vector)
        if missing:
            raise ValueError(f"missing {group} features {sorted(missing)}, rebuild clarus-stage")
        return [f"{name}={vector[name]}" for name in fields]


def feature_vectors(path):
    """Keep the last transition estimate and the independent acoustic input."""
    headers = {}
    vectors = {}
    with path.open(encoding="ascii") as source:
        rows = (line.rstrip("\r\n").split("\t") for line in source)
        for row, following in pairwise(chain(rows, [[]])):
            kind = row[0]
            if kind == "#":
                headers[row[1]] = row[5:]
            elif kind in ("local", "dur"):
                key = tuple(row[1:4])
                # targets.c observe() emits local and anchors together, in that
                # order. All other local rows come from lead_of_with() in dur.c.
                if kind == "local":
                    kind = "targets" if following[:4] == ["anchors", *key] else "transition"
                vectors.setdefault(key, {})[kind] = dict(zip(headers[row[0]], row[4:], strict=True))
    return vectors


def read_segments(plan, features):
    vectors = feature_vectors(features)
    segments = {}
    heads = set()
    with plan.open(encoding="latin1", newline="") as source:
        for row in csv.DictReader(source, delimiter="\t", quoting=csv.QUOTE_NONE):
            key = row["utt"], row["stretch"], row["seg"]
            number = int(row["seg"])
            if number in segments or key not in vectors:
                raise ValueError(f"inconsistent segment trace at {number}")
            inputs = vectors[key]
            role = "pause"
            if row["syll"] == "-":
                inputs.pop("transition", None)  # Pauses use pause.lead.
            else:
                # clarus_dur_head selects the first vowel or diphthong in
                # plan order. Its duration vector may arrive after the coda.
                syllable = key[:2] + (row["syll"],)
                dur = inputs.pop("dur")
                role = "consonant"
                if syllable not in heads and int(dur["cls"]) in VOWELS:
                    heads.add(syllable)
                    role = "nucleus"
                inputs[role] = dur
            segments[number] = Segment(number, int(row["stretch"]), row["sound"], int(row["start_ms"]),
                                       int(row["dur_ms"]), int(row["lead_ms"]), role, inputs)
    if not segments:
        raise ValueError("the text produced no speech segments")
    return segments


@dataclass
class PitchPoint:
    number: int
    stretch: int
    time: int
    tenths: int
    segment: int
    rule: int


def read_pitch(path):
    """Keep the original point IDs, which also count non-pitch targets."""
    points = {}
    with path.open(encoding="ascii", newline="") as source:
        for row in csv.DictReader(source, delimiter="\t", quoting=csv.QUOTE_NONE):
            if row["param"] != "F0":
                continue
            number = int(row["point"])
            if number in points:
                raise ValueError(f"duplicate pitch point {number}")
            points[number] = PitchPoint(number, int(row["stretch"]), int(row["time_ms"]), int(row["value"]),
                                        int(row["seg"]), int(row["clarus_rule"]))
    if not points:
        raise ValueError("the text produced no pitch points")
    return points


def trace(prefix, language, text, wav=None, *, pitch=False):
    # Session text takes the same native bytes as tests/corpus/*-plain.cls.
    # Escape every byte to keep whitespace and backslashes inside one item.
    if not text.strip() or "\0" in text or "`" in text:
        raise ValueError("use nonempty plain text without nulls or inline annotations")
    codec = {"plpl": "utf-8", "kokr": "cp949", "jajp": "cp932", "zhcn": "gb2312", "zhtw": "big5"}
    escaped = "".join(f"\\x{b:02x}" for b in text.encode(codec.get(language, "cp1252")))
    with tempfile.TemporaryDirectory() as tmp:
        session, plan, features = (Path(tmp) / s for s in ("input.cls", "plan.tsv", "features.tsv"))
        session.write_text(f"lang {language}\ntext {escaped}\nthen\n", encoding="ascii")
        audio = Path(tmp) / "speech.wav"
        command = [prefix / "tools/clarus-stage", "--session", session]
        if pitch:
            command.extend(["--emit", f"L5={plan}"])
        else:
            command.extend(["--emit", f"L3={plan}", "--emit", f"features={features}"])
        if wav is not None:
            command.extend(["-w", audio])
        subprocess.run(command, stdout=subprocess.DEVNULL, check=True)
        try:
            records = read_pitch(plan) if pitch else read_segments(plan, features)
        except (KeyError, IndexError) as exc:
            raise ValueError(f"incomplete trace from clarus-stage ({exc})") from exc
        if wav is not None:
            with audio.open("rb") as source, wav.open("xb") as dest:
                shutil.copyfileobj(source, dest)
        return records
