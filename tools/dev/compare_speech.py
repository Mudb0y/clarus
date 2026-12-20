#!/usr/bin/env python3
"""Compare two Clarus installations byte for byte. Requires Python 3.10+.

    python3 tools/dev/compare_speech.py work/baseline zig-out
    python3 tools/dev/compare_speech.py work/baseline zig-out --language en-US
    python3 tools/dev/compare_speech.py work/baseline zig-out --input-file

Supply installation prefixes, each containing its own bin/clarus and library.
The sentences are small, independent test inputs. Use the reference models
and the full test suite for additional coverage.
"""

import argparse
import os
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
from pathlib import Path


SAMPLES = {
    "en-US": "I read a book on December 18, 2026.",
    "en-GB": "The train leaves London at 9:15.",
    "de-DE": "Ein kleiner Test mit fünf Wörtern.",
    "es-ES": "¡Buenos días! Son las diez.",
    "es-MX": "El próximo autobús sale mañana.",
    "fr-FR": "Il fait très beau aujourd’hui.",
    "fr-CA": "Bonjour, le train pour Montréal est arrivé.",
    "it-IT": "La città di Roma è bellissima.",
    "pl-PL": "Zażółć gęślą jaźń. Jest godzina ósma.",
    "ja-JP": "今日はいい天気ですね。明日は東京に行きます。",
    "fi-FI": "Hyvää huomenta! Tänään on kaunis päivä.",
    "pt-BR": "Bom dia, hoje é um dia bonito.",
    "ko-KR": "안녕하세요. 오늘은 날씨가 좋습니다.",
    "zh-CN": "你好，今天北京的天气很好。",
    "zh-TW": "您好，今天臺北的天氣很好。",
}

ENGLISH = (
    "Kitty, city, meeting, a better letter and a bottle of water.",
    "The rider and the writer heard a ladder rattle in Seattle.",
    "I heard Helen ask how he found her old yellow hat.",
    "Is it an eye or an ear? We ought to open it again.",
    "One apple, eight oranges. At noon I eat a pear.",
    "What a pretty little city. Put it on the table.",
    "The other artist arrived at eight. It was an odd event.",
    "History, honest, honor, human, high, hurry, home.",
    "Her only hour off is at eight or nine.",
    "I am a little bit late today. Meet me at the theater.",
    "A red oak and a tall elm. A tall and silent hill.",
    "I am already out of ideas about our unusual order.",
)


@dataclass(frozen=True)
class Case:
    tag: str
    text: str
    voice: int
    speed: int | None = None
    sample_rate: int | None = None

    def arguments(self):
        rate = self.sample_rate or (11025 if self.voice % 2 else 22050)
        args = ["-L", self.tag, "-v", str(self.voice), "-R", str(rate)]
        if self.speed is not None:
            args.extend(["-s", str(self.speed), "-A"])
        return args


def cases(tags):
    for tag in tags:
        sample = SAMPLES[tag]
        for voice in range(1, 9):
            yield Case(tag, sample, voice)
        # Change head size twice, including an explicit pause and a repeated sentence.
        split = sample.find(" ")
        if split < 1:
            split = len(sample) // 2
        text = f"{sample[:split]} `vh87 {sample[split:].lstrip()} `p125 `vh28 {sample}"
        for rate in (0, 20, 50, 100, 150, 250):
            yield Case(tag, text, 3, rate)
        if tag == "en-US":
            for text in ENGLISH:
                for voice in range(1, 9):
                    yield Case(tag, text, voice)


def voice_cases(tags):
    # Exercise voice classes on both sides of the head-size cutoff.
    # A nonzero roughness also selects per-point codes for a male voice.
    for tag in tags:
        for gender, head, breath in ((0, 50, 0), (0, 50, 30), (1, 29, 0),
                                     (1, 30, 0), (1, 50, 99), (1, 50, 100)):
            text = f"`vg{gender} `vh{head} `vy{breath} `vr15 {SAMPLES[tag]}"
            for rate in (8000, 11025, 48000):
                yield Case(tag, text, 1, 100, rate)


def render(prefix, path, case, input_file):
    exe = prefix / "bin" / ("clarus.exe" if os.name == "nt" else "clarus")
    env = os.environ.copy()
    # Do not let a caller's library search path select the same build twice.
    for key in ("LD_LIBRARY_PATH", "DYLD_LIBRARY_PATH"):
        env[key] = os.pathsep.join([str(exe.parent), str(prefix / "lib"), *([env[key]] if env.get(key) else [])])
    wav = path.with_suffix(".wav")
    events = path.with_suffix(".evt")
    text = [case.text]
    if input_file:
        # A Windows command line can lose characters outside the active
        # code page. Give both engines exactly the same bytes via -f.
        source = path.with_suffix(".txt")
        source.write_bytes(case.text.encode("utf-8"))
        text = ["-f", source]
    subprocess.run([exe, *case.arguments(), "-e", events, "-o", wav, *text],
                   env=env, check=True, timeout=90)
    audio = wav.read_bytes()
    log = events.read_bytes()
    if len(audio) <= 44 or not log or b"\tend\t" not in log.splitlines()[-1]:
        raise ValueError(f"{exe} produced empty or incomplete output")
    return audio, log


def compare(reference, candidate, case, input_file=False):
    with tempfile.TemporaryDirectory() as tmp:
        a = render(reference, Path(tmp) / "old", case, input_file)
        b = render(candidate, Path(tmp) / "new", case, input_file)
    for name, old, new in (("events", a[1], b[1]), ("WAV", a[0], b[0])):
        if old != new:
            pos = next((i for i, (x, y) in enumerate(zip(old, new)) if x != y), min(len(old), len(new)))
            number = old.count(b"\n", 0, pos) + 1
            line = f", line {number}" if name == "events" else ""
            raise ValueError(f"{name} differ at byte {pos}{line} ({len(old)} vs {len(new)} bytes)")
    return len(a[0]), len(a[1])


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("--language", action="append", choices=SAMPLES)
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--input-file", action="store_true", help="send identical UTF-8 files to both CLIs")
    parser.add_argument("--voice-sweep", action="store_true", help="also test voice class boundaries at three sample rates")
    args = parser.parse_args()
    reference, candidate = args.reference.resolve(), args.candidate.resolve()
    if reference == candidate or args.jobs < 1:
        parser.error("use distinct installation prefixes and at least one worker")
    tasks = list(cases(args.language or SAMPLES))
    if args.voice_sweep:
        tasks.extend(voice_cases(args.language or SAMPLES))
    waves = logs = 0
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        futures = [pool.submit(compare, reference, candidate, case, args.input_file) for case in tasks]
        for case, future in zip(tasks, futures):
            try:
                wav, log = future.result()
            except (OSError, ValueError, subprocess.SubprocessError) as error:
                for pending in futures:
                    pending.cancel()
                print(f"{error}\nReproduce with {case.arguments()} and {case.text!r}", file=sys.stderr)
                return 1
            waves += wav
            logs += log
    print(f"{len(tasks)} matches, {waves:,} WAV bytes and {logs:,} event bytes")
    return 0


if __name__ == "__main__":
    sys.exit(main())
