# Clarus for Linda: the binding to libeci and the thread that owns the engine instance.
# MIT License; see LICENSE at the top of the Clarus repository.

"""Clarus's libeci, driven from one thread.

libeci refuses a call on an instance while another call on it is under way, and delivers its
callbacks on the thread that polls it, so every call on the instance is made by the engine thread
here. Speech, cancelling and the end of the driver reach it through a queue and a generation number.
"""

import ctypes
import os
import platform
import queue
import threading
import time
import typing
from collections.abc import Callable

from logHandler import log

if typing.TYPE_CHECKING:
	import nvwave

WAVEFORM_BUFFER = 0
INDEX_REPLY = 2
DATA_PROCESSED = 1
DATA_ABORT = 2

INPUT_TYPE = 1
TEXT_MODE = 2
SAMPLE_RATE = 5
LANGUAGE = 9

GENDER, HEAD_SIZE, PITCH, FLUCTUATION, ROUGHNESS, BREATHINESS, SPEED, VOLUME = range(8)
VOICE_PARAMS = 8
VOICE_LIMITS = (1, 100, 100, 100, 100, 100, 250, 100)
VOICE_ANNOTATIONS = ("vg", "vh", "vb", "vf", "vr", "vy", "vs", "vv")
PRESETS = range(1, 9)

SAMPLE_RATE_CODES = {0: 8000, 1: 11025, 2: 22050, 3: 16000, 4: 32000, 5: 44100, 6: 48000}
BUFFER_SAMPLES = 1024
POLL_INTERVAL = 0.002

ECICallback = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_void_p, ctypes.c_int, ctypes.c_long, ctypes.c_void_p)


class Language(typing.NamedTuple):
	id: int
	tag: str
	locale: str
	name: str
	codec: str


LANGUAGES = (
	Language(0x00010000, "enus", "en_US", "American English", "cp1252"),
	Language(0x00010001, "engb", "en_GB", "British English", "cp1252"),
	Language(0x00040000, "dede", "de_DE", "German", "cp1252"),
	Language(0x00020000, "eses", "es_ES", "Castilian Spanish", "cp1252"),
	Language(0x00020001, "esus", "es_MX", "Mexican Spanish", "cp1252"),
	Language(0x00030000, "frfr", "fr_FR", "French", "cp1252"),
	Language(0x00030001, "frca", "fr_CA", "Canadian French", "cp1252"),
	Language(0x00050000, "itit", "it_IT", "Italian", "cp1252"),
	Language(0x00110000, "plpl", "pl_PL", "Polish", "utf-8"),
	Language(0x00080000, "jajp", "ja_JP", "Japanese", "cp932"),
	Language(0x00090000, "fifi", "fi_FI", "Finnish", "cp1252"),
	Language(0x00070000, "ptbr", "pt_BR", "Brazilian Portuguese", "cp1252"),
	Language(0x000A0000, "kokr", "ko_KR", "Korean", "cp949"),
	Language(0x00060000, "zhcn", "zh_CN", "Mandarin Chinese", "gb2312"),
	Language(0x00060001, "zhtw", "zh_TW", "Taiwanese Mandarin", "big5"),
)
LANGUAGES_BY_ID = {language.id: language for language in LANGUAGES}
MANDARIN = (0x00060000, 0x00060001)


class Preset(typing.NamedTuple):
	name: str
	params: tuple[int, ...]


class Text(typing.NamedTuple):
	text: str


class Index(typing.NamedTuple):
	index: int


class TextMode(typing.NamedTuple):
	mode: int


class VoiceParam(typing.NamedTuple):
	param: int
	value: int


class SwitchLanguage(typing.NamedTuple):
	language: int


class Pause(typing.NamedTuple):
	ms: int


Item = Text | Index | TextMode | VoiceParam | SwitchLanguage | Pause


class Utterance(typing.NamedTuple):
	language: int
	voice: tuple[int, ...]
	items: list[Item]


def libraryPath() -> str:
	machine = {"amd64": "x86_64", "arm64": "aarch64"}.get(
		platform.machine().lower(), platform.machine().lower()
	)
	return os.path.join(os.path.dirname(__file__), "lib", machine, "libeci.so.1")


def encode(text: str, codec: str) -> bytes:
	text = text.replace("\0", " ")
	try:
		return text.encode(codec, errors="strict")
	except UnicodeEncodeError:
		pass
	out = []
	for char in text:
		try:
			out.append(char.encode(codec))
		except UnicodeEncodeError:
			out.append(b" ")
	return b"".join(out)


def _bind(lib: ctypes.CDLL) -> None:
	h = ctypes.c_void_p
	signatures = {
		"eciNewEx": (h, [ctypes.c_int]),
		"eciDelete": (h, [h]),
		"eciGetAvailableLanguages": (
			ctypes.c_int,
			[ctypes.POINTER(ctypes.c_int), ctypes.POINTER(ctypes.c_int)],
		),
		"eciRegisterCallback": (None, [h, ECICallback, ctypes.c_void_p]),
		"eciSetOutputBuffer": (ctypes.c_int, [h, ctypes.c_int, ctypes.c_void_p]),
		"eciAddText": (ctypes.c_int, [h, ctypes.c_char_p]),
		"eciInsertIndex": (ctypes.c_int, [h, ctypes.c_int]),
		"eciSynthesize": (ctypes.c_int, [h]),
		"eciSpeaking": (ctypes.c_int, [h]),
		"eciStop": (ctypes.c_int, [h]),
		"eciGetParam": (ctypes.c_int, [h, ctypes.c_int]),
		"eciSetParam": (ctypes.c_int, [h, ctypes.c_int, ctypes.c_int]),
		"eciGetVoiceParam": (ctypes.c_int, [h, ctypes.c_int, ctypes.c_int]),
		"eciSetVoiceParam": (ctypes.c_int, [h, ctypes.c_int, ctypes.c_int, ctypes.c_int]),
		"eciGetVoiceName": (ctypes.c_int, [h, ctypes.c_int, ctypes.c_char_p]),
		"eciVersion": (None, [ctypes.c_char_p]),
	}
	for name, (restype, argtypes) in signatures.items():
		function = getattr(lib, name)
		function.restype = restype
		function.argtypes = argtypes


class Engine:
	def __init__(
		self,
		path: str,
		language: int,
		makePlayer: Callable[[int], "nvwave.WavePlayer"],
		onIndex: Callable[[int], None],
		onDone: Callable[[], None],
	):
		self._lib = lib = ctypes.CDLL(path)
		_bind(lib)
		self._onIndex = onIndex
		self._onDone = onDone
		version = ctypes.create_string_buffer(32)
		lib.eciVersion(version)
		self.version = version.value.decode("ascii", "replace")
		count = ctypes.c_int(64)
		ids = (ctypes.c_int * 64)()
		if lib.eciGetAvailableLanguages(ids, ctypes.byref(count)) != 0:
			raise RuntimeError("libeci reports no language")
		self.languages = [ids[i] for i in range(count.value) if ids[i] in LANGUAGES_BY_ID]
		if not self.languages:
			raise RuntimeError("libeci holds none of the languages this driver knows")
		if language not in self.languages:
			language = self.languages[0]
		self._presets: dict[int, list[Preset]] = {}
		self._buffer = (ctypes.c_short * BUFFER_SAMPLES)()
		self._callback = ECICallback(self._onMessage)
		self._h = None
		self._newInstance(language)
		code = lib.eciGetParam(self._h, SAMPLE_RATE)
		self.sampleRate = SAMPLE_RATE_CODES.get(code, code)
		self.player = makePlayer(self.sampleRate)
		self._generation = 0
		self._jobGeneration = 0
		self._delivered = False
		self._jobs: queue.SimpleQueue[tuple[int, Utterance] | None] = queue.SimpleQueue()
		self._thread = threading.Thread(target=self._run, name="synthDrivers.clarus.Engine", daemon=True)
		self._thread.start()

	def presets(self, language: int) -> list[Preset]:
		if language not in self._presets:
			h = self._lib.eciNewEx(language)
			if not h:
				raise RuntimeError(f"libeci could not make an instance for language {language:#x}")
			try:
				presets = []
				for number in PRESETS:
					name = ctypes.create_string_buffer(64)
					self._lib.eciGetVoiceName(h, number, name)
					params = tuple(self._lib.eciGetVoiceParam(h, number, k) for k in range(VOICE_PARAMS))
					presets.append(Preset(name.value.decode("cp1252", "replace"), params))
			finally:
				self._lib.eciDelete(h)
			self._presets[language] = presets
		return self._presets[language]

	def speak(self, utterance: Utterance) -> None:
		self._jobs.put((self._generation, utterance))

	def cancel(self) -> None:
		self._generation += 1
		self.player.stop()

	def terminate(self) -> None:
		self.cancel()
		self._jobs.put(None)
		self._thread.join(5)
		if self._thread.is_alive():
			log.error("Clarus's engine thread did not end; its instance is left as it is")
			return
		self._lib.eciDelete(self._h)
		self._h = None
		self.player.close()

	def _newInstance(self, language: int) -> None:
		lib = self._lib
		h = lib.eciNewEx(language)
		if not h:
			raise RuntimeError(f"libeci could not make an instance for language {language:#x}")
		lib.eciRegisterCallback(h, self._callback, None)
		if not lib.eciSetOutputBuffer(h, BUFFER_SAMPLES, self._buffer):
			lib.eciDelete(h)
			raise RuntimeError("libeci refused the output buffer")
		lib.eciSetParam(h, INPUT_TYPE, 0)
		if self._h:
			lib.eciDelete(self._h)
		self._h = h
		self._baseLanguage = self._language = language
		self._mandarin = language if language in MANDARIN else None
		self._voice = [lib.eciGetVoiceParam(h, 0, k) for k in range(VOICE_PARAMS)]
		self._textMode = 0

	def _cancelled(self) -> bool:
		return self._jobGeneration != self._generation

	def _run(self) -> None:
		while True:
			job = self._jobs.get()
			if job is None:
				break
			generation, utterance = job
			if generation != self._generation:
				continue
			self._jobGeneration = generation
			try:
				self._speak(utterance)
			except Exception:
				log.exception("Clarus could not speak")
				self._lib.eciStop(self._h)

	def _annotate(self, annotations: str) -> None:
		lib = self._lib
		lib.eciSetParam(self._h, INPUT_TYPE, 1)
		lib.eciAddText(self._h, annotations.encode("ascii"))
		lib.eciSetParam(self._h, INPUT_TYPE, 0)

	def _switchLanguage(self, language: int) -> None:
		if language == self._language or language not in self.languages:
			return
		if language in MANDARIN:
			# An instance that has spoken one Mandarin goes silent for good once switched to the other.
			if self._mandarin not in (None, language):
				return
			self._mandarin = language
		if self._lib.eciSetParam(self._h, LANGUAGE, language) < 0:
			log.debugWarning(f"Clarus refused language {language:#x}")
			return
		self._language = language
		# After a switch to some languages libeci sends only the settings that differ from the
		# language's first preset, though the engine still holds the previous language's.
		# Annotations reach the engine whatever it is thought to hold.
		self._annotate(
			" ".join(f"`{name}{value}" for name, value in zip(VOICE_ANNOTATIONS, self._voice))
			+ f" `ts{self._textMode} ",
		)

	def _setVoiceParam(self, param: int, value: int) -> None:
		value = max(0, min(VOICE_LIMITS[param], value))
		if value != self._voice[param] and self._lib.eciSetVoiceParam(self._h, 0, param, value) >= 0:
			self._voice[param] = value

	def _setTextMode(self, mode: int) -> None:
		if mode != self._textMode and self._lib.eciSetParam(self._h, TEXT_MODE, mode) >= 0:
			self._textMode = mode

	def _speak(self, utterance: Utterance) -> None:
		if utterance.language != self._baseLanguage and utterance.language in self.languages:
			self._newInstance(utterance.language)
		lib, h = self._lib, self._h
		for param, value in enumerate(utterance.voice):
			self._setVoiceParam(param, value)
		self._setTextMode(0)
		self._switchLanguage(utterance.language)
		for item in utterance.items:
			if self._cancelled():
				lib.eciStop(h)
				return
			if isinstance(item, Text):
				lib.eciAddText(h, encode(item.text, LANGUAGES_BY_ID[self._language].codec))
			elif isinstance(item, Index):
				lib.eciInsertIndex(h, item.index)
			elif isinstance(item, VoiceParam):
				self._setVoiceParam(item.param, item.value)
			elif isinstance(item, TextMode):
				self._setTextMode(item.mode)
			elif isinstance(item, SwitchLanguage):
				self._switchLanguage(item.language)
			elif isinstance(item, Pause):
				self._annotate(f" `p{max(1, min(item.ms, 30000))} ")
		lib.eciSynthesize(h)
		while not self._cancelled():
			self._delivered = False
			if not lib.eciSpeaking(h):
				break
			if not self._delivered:
				time.sleep(POLL_INTERVAL)
		if self._cancelled():
			lib.eciStop(h)
			return
		self.player.idle()
		if self._cancelled():
			return
		self._onDone()

	def _onMessage(self, h: int, message: int, param: int, data: int) -> int:
		try:
			self._delivered = True
			if self._cancelled():
				return DATA_ABORT
			if message == WAVEFORM_BUFFER and param > 0:
				self.player.feed(ctypes.string_at(self._buffer, param * 2))
			elif message == INDEX_REPLY:
				index = param
				self.player.feed(b"", onDone=lambda: self._onIndex(index))
			if self._cancelled():
				self.player.stop()
				return DATA_ABORT
		except Exception:
			log.exception("Clarus callback")
		return DATA_PROCESSED
