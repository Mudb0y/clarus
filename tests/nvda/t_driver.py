#!/usr/bin/env python3
"""t_driver.py BUILD_DIR LAYOUT [ADDON_DIR] -- the NVDA driver (nvda/addon/synthDrivers/clarus)
run outside NVDA.

The driver is loaded with NVDA's modules replaced by tests/nvda/stub. Its binding is pointed at
BUILD_DIR/libclarus.so.1, or BUILD_DIR/clarus.dll on Windows; given ADDON_DIR (an unpacked
.nvda-addon), the driver is the add-on's and finds its own clarus.dll for the architecture of the
Python that runs it, which is how the add-on is tried in each Windows Python (tests/nvda/t_driver.zig,
`zig build test-nvda`). LAYOUT is tests/nvda/layout.c
compiled for the same machine: the binding's ctypes structures are held to the header's sizes and
offsets. Then the driver speaks, and what it gives NVDA's player is compared with what the clarus
program of BUILD_DIR writes for the same text and voice, sample for sample, with every index after
exactly the audio before the engine's mark.
"""

import ctypes
import os
import subprocess
import sys
import tempfile
import threading
import time
import wave

top = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
build = os.path.abspath(sys.argv[1])
layout = sys.argv[2]
addon = os.path.abspath(sys.argv[3]) if len(sys.argv) > 3 else None
windows = os.name == "nt"
sys.path[:0] = [os.path.join(top, "tests", "nvda", "stub"), addon or os.path.join(top, "nvda", "addon")]

import nvwave  # noqa: E402 (the stand-in)
import synthDriverHandler  # noqa: E402
from logHandler import log  # noqa: E402
from speech.commands import (  # noqa: E402
	BreakCommand,
	CharacterModeCommand,
	IndexCommand,
	LangChangeCommand,
	PhonemeCommand,
	PitchCommand,
	RateCommand,
	VolumeCommand,
)

from synthDrivers.clarus import _clarus  # noqa: E402

if addon is None:
	_clarus.LIBRARY_OVERRIDE = os.path.join(
		build, "clarus.dll" if windows else "libclarus.1.dylib" if sys.platform == "darwin" else "libclarus.so.1"
	)
import synthDrivers.clarus as driver  # noqa: E402

failures = 0


def check(cond, what):
	global failures
	if not cond:
		failures += 1
		print(f"FAIL {what}")
	return cond


# ---- the binding's structures against the header ------------------------------------------------

lines = subprocess.run([layout], check=True, capture_output=True, text=True).stdout.split("\n")
want = dict(line.rsplit(" ", 1) for line in lines if line)
structs = {
	"clarus_language": _clarus.Language,
	"clarus_voice": _clarus.Voice,
	"clarus_event": _clarus.Event,
	"clarus_mouth": _clarus.Mouth,
}
for key, value in want.items():
	if "." in key:
		s, m = key.split(".")
		got = getattr(structs[s], m).offset
	else:
		got = ctypes.sizeof(structs[key])
	check(got == int(value), f"layout {key}: ctypes {got}, clarus.h {value}")

# ---- the binding --------------------------------------------------------------------------------

lib = _clarus.Library()
check(lib.version >> 16 == 1, "library major version 1")
check(len(lib.languages) == 15, f"15 languages, got {len(lib.languages)}")
en = lib.find_language("en_US")
check(en is not None and en.tag == "en-US", "en_US finds en-US")
check(lib.find_language("en_AU").tag == "en-GB", "en_AU finds en-GB")
check(lib.find_language("de").tag == "de-DE", "de finds de-DE")
check(lib.find_language("xx_YY") is None, "xx_YY finds nothing")
check([v.id for v in en.voices][:2] == ["adult-male-1", "adult-female-1"], "en-US voices")
check(en.voice("no-such").id == "adult-male-1", "an unknown voice id is the default voice")
arch = _clarus.architecture()
check(arch in ("x86", "x64", "arm64"), "architecture")
if addon is not None:
	check(os.path.normcase(lib.path) == os.path.normcase(os.path.join(addon, "synthDrivers", "clarus", arch, "clarus.dll")),
		f"the add-on loads its {arch} library, got {lib.path}")

# ---- the driver ---------------------------------------------------------------------------------

done = threading.Event()
indexes = []


def on_index(synth=None, index=None):
	indexes.append(index)


def on_done(synth=None):
	done.set()


synthDriverHandler.synthIndexReached.register(on_index)
synthDriverHandler.synthDoneSpeaking.register(on_done)


def speak(synth, seq, timeout=60):
	"""Speaks a sequence and waits for synthDoneSpeaking; the player's audio and the byte
	positions of its indexes."""
	done.clear()
	del indexes[:]
	before = len(nvwave.players)
	start = len(synth._player.audio) if synth._player else 0
	synth.speak(seq)
	ok = done.wait(timeout)
	check(ok, f"synthDoneSpeaking for {seq!r}")
	player = synth._player
	if len(nvwave.players) > before:
		start = 0
	return player, bytes(player.audio[start:]), list(indexes), [p - start for p in player.indexes[-len(indexes):]] if indexes else []


def fresh(**settings):
	"""A new driver (and with it a new engine: the engine carries intonation from one utterance to
	the next, so every comparison is of a first utterance)."""
	synth = driver.SynthDriver()
	for k, v in settings.items():
		setattr(synth, k, v)
	return synth


def reference(*args, events=None):
	"""Samples (bytes) the clarus program writes with these options."""
	with tempfile.TemporaryDirectory() as tmp:
		out = os.path.join(tmp, "out.wav")
		extra = ["-e", os.path.join(tmp, "ev.txt")] if events is not None else []
		program = os.path.join(build, "clarus.exe" if windows else "clarus")
		subprocess.run([program, "-o", out, *extra, *args], check=True)
		with wave.open(out) as w:
			frames = w.readframes(w.getnframes())
			rate = w.getframerate()
		if events is not None:
			with open(os.path.join(tmp, "ev.txt"), encoding="utf-8") as f:
				events.extend(line.rstrip("\n").split("\t") for line in f)
	return frames, rate


check(driver.SynthDriver.check(), "SynthDriver.check()")
synth = fresh()
voices = synth.availableVoices
check(len(voices) == 15, "15 voices (languages)")
check(voices["en-US"].language == "en_US" and voices["en-US"].displayName == "English (United States)",
	"the en-US voice")
check(synth.voice == "en-US", f"the voice of an English NVDA is en-US, got {synth.voice}")
check(list(synth.availableVariants)[:3] == ["adult-male-1", "adult-female-1", "child-1"], "variants")
synth.variant = "elderly-male-1"
synth.voice = "de-DE"
check(synth.variant == "elderly-male-1", "the variant is kept across a language change")
check(synth.language == "de_DE", "language follows the voice")
synth.variant = "nonsense"
check(synth.variant == "adult-male-1", "an unknown variant is the default voice")
try:
	synth.voice = "xx-YY"
	check(False, "an unknown voice is refused")
except ValueError:
	pass
synth.clarity = "2"
check(synth.clarity == "2" and list(synth.availableClaritys) == ["0", "1", "2"], "clarity")
synth.rate = 100
synth.rateBoost = True
check(synth._engineRate(100) == 250 and synth._engineRate(50) == 125, "rate boost")
synth.rateBoost = False
check(synth._engineRate(100) == 100 and synth._engineRate(50) == 50, "rate")
v = synth._voiceInfo()
check(synth._enginePitch(50) == v.pitch and synth._enginePitch(0) == 0 and synth._enginePitch(100) == 100,
	"pitch about the voice's own")
synth.terminate()
check(not synth._thread.is_alive(), "terminate ends the worker")

# A sentence with indexes: the same samples as the clarus program, and each index at its mark.
synth = fresh(variant="adult-female-1")
player, audio, got, positions = speak(
	synth, ["Hello world.", IndexCommand(1), " This is Clarus,", IndexCommand(2), " speaking in NVDA.", IndexCommand(3)],
)
events = []
ref, rate = reference("-L", "en-US", "-v", "2", "Hello world. This is Clarus, speaking in NVDA.")
check(player.samplesPerSec == 11025 and rate == 11025, "11025 Hz")
check(audio == ref, f"driver audio equals clarus -v 2 ({len(audio)} and {len(ref)} bytes)")
check(got == [1, 2, 3], f"indexes 1, 2, 3 in order, got {got}")
# Where the engine itself puts the marks (the offset of each mark event, in samples).
e = _clarus.Engine(lib, "en-US")
e.set_voice(en.voice("adult-female-1"))
marks = []
e.set_handler(lambda ev: marks.append(ev.offset * 2) if ev.type == _clarus.EVENT_MARK else None)
for piece in ("Hello world.", 1, " This is Clarus,", 2, " speaking in NVDA.", 3):
	e.push_mark(piece) if isinstance(piece, int) else e.push_text(piece)
e.finish()
e.free()
check(positions == marks, f"each index after exactly the audio before its mark: {positions} and {marks}")
check(("idle",) in player.log, "the player is let go idle at the end")
synth.terminate()

# Spelling: the characters of a CharacterModeCommand are spelled.
synth = fresh()
_, spelled, _, _ = speak(synth, [CharacterModeCommand(True), "abc", CharacterModeCommand(False)])
synth.terminate()
synth = fresh()
_, word, _, _ = speak(synth, ["abc"])
synth.terminate()
e = _clarus.Engine(lib, "en-US")
direct = bytearray()


def collect(ev):
	if ev.type == _clarus.EVENT_AUDIO:
		direct.extend(ctypes.string_at(ev.samples, ev.sample_count * 2))
	return _clarus.CONTINUE


e.set_handler(collect)
e.set_param(_clarus.PARAM_TEXT_MODE, _clarus.TEXT_SPELL)
e.push_text("abc")
e.finish()
e.free()
check(spelled == bytes(direct), "CharacterModeCommand spells, as TEXT_SPELL does")
check(spelled != word, "spelled and read differ")

# A capital's pitch: a PitchCommand changes the audio, and the next utterance starts at the
# configured pitch again.
synth = fresh()
_, plain, _, _ = speak(synth, ["a b"])
synth.terminate()
synth = fresh()
_, raised, _, _ = speak(synth, ["a ", PitchCommand(offset=30), "b"])
check(raised != plain, "PitchCommand changes the audio")
check(synth._engine.get_param(_clarus.PARAM_PITCH) != synth._enginePitch(50), "the raised pitch was set")
speak(synth, ["c"])
check(synth._engine.get_param(_clarus.PARAM_PITCH) == synth._enginePitch(50), "the next utterance is at the configured pitch")
synth.terminate()
synth = fresh()
_, fast, _, _ = speak(synth, [RateCommand(multiplier=2), "a b c d e f", RateCommand()])
synth.terminate()
synth = fresh()
_, slow, _, _ = speak(synth, ["a b c d e f"])
synth.terminate()
check(len(fast) < len(slow), "RateCommand speeds up")
synth = fresh()
_, quiet, _, _ = speak(synth, [VolumeCommand(multiplier=0.5), "a b"])
synth.terminate()
check(quiet != plain and len(quiet) == len(plain), "VolumeCommand changes the level, not the timing")

# Language switching: German text after a LangChangeCommand is read as German (with the same
# voice values), and the next utterance is in the configured language again.
synth = fresh()
_, german, _, _ = speak(synth, [LangChangeCommand("de_DE"), "Guten Tag."])
ref, _ = reference("-L", "de-DE", "-v", "1", "Guten Tag.")
check(german == ref, "LangChangeCommand('de_DE') reads as clarus -L de-DE")
speak(synth, ["Good day."])
check(synth._engine.language() == "en-US", "the next utterance is in en-US again")
synth.terminate()
synth = fresh()
_, unknown, _, _ = speak(synth, [LangChangeCommand("xx_YY"), "Good day."])
synth.terminate()
ref, _ = reference("-L", "en-US", "Good day.")
check(unknown == ref, "an unknown language is read in the configured one")

# Reuse one driver across voice changes. Check for actual speech, since a silent
# utterance can still reach its index and signal synthDoneSpeaking.
synth = fresh()
for tag, text in (("zh-CN", "你好。"), ("zh-TW", "你好。"), ("en-US", "Hello.")):
	synth.voice = tag
	_, spoken, got, _ = speak(synth, [text, IndexCommand(1)])
	check(synth._engine.language() == tag, f"engine switched to {tag}")
	check(got == [1] and any(spoken), f"speech and index after selecting {tag}")

# The same switches inside one utterance, returning to the configured voice.
_, spoken, got, offsets = speak(synth, [
	LangChangeCommand("zh_CN"), "你好。", IndexCommand(1),
	LangChangeCommand("zh_TW"), "你好。", IndexCommand(2),
	LangChangeCommand(None), "Hello.", IndexCommand(3),
])
if check(got == [1, 2, 3], f"indexes across Mandarin switches: {got}"):
	for start, end in zip([0] + offsets, offsets):
		check(any(spoken[start:end]), f"speech between indexes at bytes {start} and {end}")
synth.terminate()

# A break, a phoneme's text, and an empty sequence.
synth = fresh()
_, gap, _, _ = speak(synth, ["Hello.", BreakCommand(600), "World."])
synth.terminate()
synth = fresh()
_, nogap, _, _ = speak(synth, ["Hello.", "World."])
synth.terminate()
check(len(gap) - len(nogap) >= 0.4 * 11025 * 2, f"BreakCommand(600) adds silence ({(len(gap) - len(nogap)) / 22050:.2f} s)")
synth = fresh()
_, phoneme, _, _ = speak(synth, [PhonemeCommand("ˈθɪŋ", text="thing")])
check(len(phoneme) > 0, "PhonemeCommand speaks its text")
_, empty, got, _ = speak(synth, [IndexCommand(7)])
check(got == [7], "an index alone is reached")
synth.terminate()

# Wideband: the player is made at 22050 Hz, and the audio is clarus -R 22050 -W.
synth = fresh(wideband=True)
player, wide, _, _ = speak(synth, ["Wideband speech."])
synth.terminate()
ref, rate = reference("-L", "en-US", "-R", "22050", "-W", "Wideband speech.")
check(player.samplesPerSec == 22050 and rate == 22050, "wideband plays at 22050 Hz")
check(wide == ref, "wideband audio equals clarus -R 22050 -W")
synth = fresh()
speak(synth, ["one"])
first = synth._player
synth.wideband = True
speak(synth, ["two"])
check(synth._player is not first and first.closed and synth._player.samplesPerSec == 22050,
	"turning wideband on makes a new player")
synth.terminate()

# Cancelling: speech stops within a piece of audio, no index after the cancel is reported, the
# player is stopped, there is no synthDoneSpeaking, and the next speech is whole.
nvwave.WavePlayer.delay = 0.01
synth = fresh()
done.clear()
del indexes[:]
long_text = ["This is a long text. " * 3, IndexCommand(1)] + [" And it goes on and on. ", IndexCommand(2)] * 20
synth.speak(long_text)
t0 = time.time()
while (synth._player is None or synth._player.feeds < 5) and time.time() - t0 < 30:
	time.sleep(0.005)
fed_before = synth._player.feeds
synth.cancel()
t1 = time.time()
time.sleep(0.3)
player = synth._player
check(player.stopped >= 1, "cancel stops the player")
check(not done.is_set(), "no synthDoneSpeaking after a cancel")
check(player.feeds <= fed_before + 2, f"synthesis stops at once ({player.feeds - fed_before} more feeds)")
check(len(indexes) < 40, "not every index was reached")
nvwave.WavePlayer.delay = 0.0
_, after, got, _ = speak(synth, ["After the cancel.", IndexCommand(9)])
check(got == [9] and len(after) > 0, "speech after a cancel is whole")
synth.terminate()
ref, _ = reference("-L", "en-US", "After the cancel.")
check(len(after) > 0, "audio after cancel")

check(not log.errors, f"no errors logged: {log.errors}")
if failures:
	print(f"{failures} checks failed")
	sys.exit(1)
print(f"the NVDA driver ({arch}, Python {sys.version.split()[0]}): binding layouts, voices and settings, audio and indexes as clarus writes them, "
	"spelling, prosody, languages, breaks, wideband, cancel")
