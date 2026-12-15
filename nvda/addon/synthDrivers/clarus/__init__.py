# synthDrivers/clarus -- Clarus as an NVDA speech synthesizer.
#
# The engine (clarus.dll, for x86, x64 or arm64, whichever this NVDA is) is driven from one worker
# thread: NVDA's thread turns each speech sequence into a list of steps and queues it, and only the
# worker calls into the engine, so settings changed while speech is in progress can never race
# with synthesis. The worker applies the whole voice at the start of every utterance, speaks the
# steps, and feeds the audio to NVDA's player, attaching each index to the audio before it. The
# one call made from NVDA's thread is clarus_engine_cancel(), which the library allows from any
# thread.

import ctypes
import queue
import threading
from collections import OrderedDict

import addonHandler
import config
import languageHandler
import nvwave
from autoSettingsUtils.driverSetting import BooleanDriverSetting, DriverSetting
from autoSettingsUtils.utils import StringParameterInfo
from logHandler import log
from speech.commands import (
	BreakCommand,
	CharacterModeCommand,
	IndexCommand,
	LangChangeCommand,
	PhonemeCommand,
	PitchCommand,
	RateCommand,
	VolumeCommand,
)
from synthDriverHandler import SynthDriver as BaseSynthDriver
from synthDriverHandler import VoiceInfo, synthDoneSpeaking, synthIndexReached

from . import _clarus

addonHandler.initTranslation()

#: The engine's native rate, and the rate wideband output is made at.
NARROW_RATE = 11025
WIDE_RATE = 22050
#: The worker's stack: synthesis needs up to 256 KiB, and Python's frames of the event handler
#: run on top of it.
WORKER_STACK = 2 * 1024 * 1024
#: Audio is handed to the player in pieces of at least this long (the engine's own are a frame).
FEED_SECONDS = 0.05
#: The rate at NVDA's 100 without and with rate boost (the engine goes to 250).
RATE_TOP = 100
RATE_TOP_BOOSTED = 250


def _rateBoostSetting():
	factory = getattr(BaseSynthDriver, "RateBoostSetting", None)
	if factory is not None:
		return factory()
	# Translators: The label of a setting that makes the fastest speaking rates faster still.
	return BooleanDriverSetting("rateBoost", _("Rate boos&t"), availableInSettingsRing=True)


def _scaleAbout(value, centre, top=100):
	"""NVDA's 0..100 onto the engine's 0..top, with NVDA's 50 at the voice's own centre."""
	value = max(0, min(100, int(value)))
	if value <= 50:
		return round(centre * value / 50)
	return round(centre + (top - centre) * (value - 50) / 50)


def _outputDevice():
	try:
		return config.conf["audio"]["outputDevice"]
	except KeyError:
		return config.conf["speech"]["outputDevice"]


class _Utterance:
	"""What the worker needs to speak one speech sequence: the voice as the settings were when
	it was queued, and the steps."""

	__slots__ = ("generation", "voice", "params", "rate", "steps")

	def __init__(self, generation, voice, params, rate, steps):
		self.generation = generation
		self.voice = voice
		self.params = params
		self.rate = rate
		self.steps = steps


class SynthDriver(BaseSynthDriver):
	name = "clarus"
	# Translators: The name of the synthesizer in NVDA's list.
	description = _("Clarus")

	supportedSettings = (
		BaseSynthDriver.VoiceSetting(),
		BaseSynthDriver.VariantSetting(),
		BaseSynthDriver.RateSetting(),
		_rateBoostSetting(),
		BaseSynthDriver.PitchSetting(),
		BaseSynthDriver.InflectionSetting(),
		BaseSynthDriver.VolumeSetting(),
		DriverSetting(
			"clarity",
			# Translators: The label of a setting for how crisply consonants are spoken.
			_("Consonant &clarity"),
			availableInSettingsRing=True,
			defaultVal="0",
			# Translators: The name of the clarity setting in the settings ring.
			displayName=_("Clarity"),
		),
		BooleanDriverSetting(
			"wideband",
			# Translators: The label of a setting that adds the higher frequencies to the voice.
			_("&Wideband audio"),
			defaultVal=False,
		),
	)
	supportedCommands = {
		IndexCommand,
		CharacterModeCommand,
		LangChangeCommand,
		BreakCommand,
		PitchCommand,
		RateCommand,
		VolumeCommand,
		PhonemeCommand,
	}
	supportedNotifications = {synthIndexReached, synthDoneSpeaking}

	_library = None

	@classmethod
	def _loadLibrary(cls):
		if cls._library is None:
			cls._library = _clarus.Library()
		return cls._library

	@classmethod
	def check(cls):
		try:
			cls._loadLibrary()
			return True
		except Exception:
			log.debugWarning("Clarus is not available", exc_info=True)
			return False

	def __init__(self):
		super().__init__()
		self._lib = self._loadLibrary()
		if not self._lib.languages:
			raise RuntimeError("the Clarus library has no languages")
		log.info(f"Using Clarus {self._lib.version_string()} from {self._lib.path}")
		self._engine = _clarus.Engine(self._lib)
		self._engine.set_handler(self._onEvent)

		# The settings, as NVDA sees them; the worker reads a copy with every utterance.
		self._language = self._lib.find_language(languageHandler.getLanguage()) or self._lib.languages[0]
		self._variant = self._language.voices[0].id
		self._rate = 50
		self._rateBoost = False
		self._pitch = 50
		self._inflection = 50
		self._volume = 100
		self._clarity = "0"
		self._wideband = False

		self._generation = 0
		self._lock = threading.Lock()
		self._queue = queue.Queue()
		self._player = None
		self._playerRate = 0
		# Worker state for the utterance in progress.
		self._speaking = None
		self._pending = bytearray()
		self._feedBytes = 0

		old = threading.stack_size()
		try:
			threading.stack_size(WORKER_STACK)
			self._thread = threading.Thread(target=self._run, name="synthDrivers.clarus", daemon=True)
		finally:
			threading.stack_size(old)
		self._thread.start()

	def terminate(self):
		try:
			self.cancel()
			self._queue.put(None)
			self._thread.join()
			if self._player is not None:
				self._player.close()
				self._player = None
		finally:
			self._engine.free()
			super().terminate()

	# ---- voices and settings -----------------------------------------------------------------

	def _getAvailableVoices(self):
		voices = OrderedDict()
		for lang in self._lib.languages:
			voices[lang.tag] = VoiceInfo(lang.tag, lang.name, lang.tag.replace("-", "_"))
		return voices

	def _get_voice(self):
		return self._language.tag

	def _set_voice(self, value):
		lang = self._lib.find_language(value)
		if lang is None:
			raise ValueError(f"Clarus has no language {value!r}")
		self._language = lang
		if lang.voice(self._variant).id != self._variant:
			self._variant = lang.voices[0].id

	def _get_language(self):
		return self._language.tag.replace("-", "_")

	def _getAvailableVariants(self):
		return OrderedDict((v.id, VoiceInfo(v.id, v.name)) for v in self._language.voices)

	def _get_variant(self):
		return self._variant

	def _set_variant(self, value):
		self._variant = self._language.voice(value).id

	def _get_rate(self):
		return self._rate

	def _set_rate(self, value):
		self._rate = max(0, min(100, int(value)))

	def _get_rateBoost(self):
		return self._rateBoost

	def _set_rateBoost(self, value):
		self._rateBoost = bool(value)

	def _get_pitch(self):
		return self._pitch

	def _set_pitch(self, value):
		self._pitch = max(0, min(100, int(value)))

	def _get_inflection(self):
		return self._inflection

	def _set_inflection(self, value):
		self._inflection = max(0, min(100, int(value)))

	def _get_volume(self):
		return self._volume

	def _set_volume(self, value):
		self._volume = max(0, min(100, int(value)))

	def _get_availableClaritys(self):
		return OrderedDict(
			(
				# Translators: Consonant clarity: the engine's natural reading.
				("0", StringParameterInfo("0", _("Natural"))),
				# Translators: Consonant clarity: no glottal stops, cross-word flaps or dropped h.
				("1", StringParameterInfo("1", _("Crisp consonants"))),
				# Translators: Consonant clarity: crisp, and no flapping at all, for very fast speech.
				("2", StringParameterInfo("2", _("Full clarity"))),
			),
		)

	def _get_clarity(self):
		return self._clarity

	def _set_clarity(self, value):
		self._clarity = str(value) if str(value) in ("0", "1", "2") else "0"

	def _get_wideband(self):
		return self._wideband

	def _set_wideband(self, value):
		self._wideband = bool(value)

	# The engine's values for NVDA's, about the current voice.

	def _voiceInfo(self):
		return self._language.voice(self._variant)

	def _engineRate(self, value):
		top = RATE_TOP_BOOSTED if self._rateBoost else RATE_TOP
		return round(max(0, min(100, int(value))) * top / 100)

	def _enginePitch(self, value):
		return _scaleAbout(value, self._voiceInfo().pitch)

	def _engineInflection(self, value):
		return _scaleAbout(value, self._voiceInfo().pitch_range)

	def _engineVolume(self, value):
		# NVDA's 100 is the voice's own level (voices are made at 90 to 100, below clipping).
		return round(self._voiceInfo().volume * max(0, min(100, int(value))) / 100)

	# ---- speaking ----------------------------------------------------------------------------

	def speak(self, speechSequence):
		steps = []
		spelling = False
		for item in speechSequence:
			if isinstance(item, str):
				if item:
					steps.append(("text", item.encode("utf-8", "replace"), 0))
			elif isinstance(item, IndexCommand):
				steps.append(("mark", item.index))
			elif isinstance(item, CharacterModeCommand):
				spelling = bool(item.state)
				mode = _clarus.TEXT_SPELL if spelling else _clarus.TEXT_NORMAL
				steps.append(("param", _clarus.PARAM_TEXT_MODE, mode))
			elif isinstance(item, PitchCommand):
				steps.append(("param", _clarus.PARAM_PITCH, self._enginePitch(item.newValue)))
			elif isinstance(item, RateCommand):
				steps.append(("param", _clarus.PARAM_RATE, self._engineRate(item.newValue)))
			elif isinstance(item, VolumeCommand):
				steps.append(("param", _clarus.PARAM_VOLUME, self._engineVolume(item.newValue)))
			elif isinstance(item, LangChangeCommand):
				lang = self._lib.find_language(item.lang) if item.lang else None
				steps.append(("language", (lang or self._language).tag))
			elif isinstance(item, BreakCommand):
				if item.time > 0:
					steps.append(("text", f" `p{int(item.time)} ".encode("ascii"), _clarus.INPUT_ANNOTATIONS))
			elif isinstance(item, PhonemeCommand):
				if item.text:
					steps.append(("text", item.text.encode("utf-8", "replace"), 0))
			else:
				log.debugWarning(f"Clarus: unsupported speech command {item!r}")
		voice = self._voiceInfo()
		params = (
			(_clarus.PARAM_RATE, self._engineRate(self._rate)),
			(_clarus.PARAM_PITCH, self._enginePitch(self._pitch)),
			(_clarus.PARAM_PITCH_RANGE, self._engineInflection(self._inflection)),
			(_clarus.PARAM_VOLUME, self._engineVolume(self._volume)),
			(_clarus.PARAM_TEXT_MODE, _clarus.TEXT_NORMAL),
			(_clarus.PARAM_CLARITY, int(self._clarity)),
			(_clarus.PARAM_WIDEBAND, 1 if self._wideband else 0),
		)
		rate = WIDE_RATE if self._wideband else NARROW_RATE
		with self._lock:
			self._queue.put(_Utterance(self._generation, voice, params, rate, steps))

	def cancel(self):
		with self._lock:
			self._generation += 1
			try:
				while True:
					self._queue.get_nowait()
			except queue.Empty:
				pass
			self._engine.cancel()
			if self._player is not None:
				self._player.stop()

	def pause(self, switch):
		with self._lock:
			if self._player is not None:
				self._player.pause(switch)

	# ---- the worker --------------------------------------------------------------------------

	def _run(self):
		while True:
			utterance = self._queue.get()
			if utterance is None:
				return
			try:
				self._speakOne(utterance)
			except Exception:
				log.error("Clarus: speaking failed", exc_info=True)

	def _current(self, utterance):
		return utterance.generation == self._generation

	def _ensurePlayer(self, rate):
		"""The player for this sample rate, made anew when the rate changes."""
		with self._lock:
			if self._player is not None and self._playerRate == rate:
				return self._player
			old = self._player
			self._player = None
		if old is not None:
			old.close()
		player = nvwave.WavePlayer(
			channels=1,
			samplesPerSec=rate,
			bitsPerSample=16,
			outputDevice=_outputDevice(),
		)
		with self._lock:
			self._player = player
			self._playerRate = rate
		return player

	def _speakOne(self, utterance):
		if not self._current(utterance):
			return
		e = self._engine
		player = self._ensurePlayer(utterance.rate)
		# The whole voice, every time: inline changes of the last utterance (a pitch for a
		# capital, a language switch) were made through the same parameters.
		e.set_param(_clarus.PARAM_SAMPLE_RATE, utterance.rate)
		e.set_voice(utterance.voice)
		for param, value in utterance.params:
			e.set_param(param, value)
		self._speaking = utterance
		self._pending = bytearray()
		self._feedBytes = max(2, int(utterance.rate * FEED_SECONDS) * 2)
		status = _clarus.OK
		try:
			for step in utterance.steps:
				if not self._current(utterance):
					break
				kind = step[0]
				if kind == "text":
					status = e.push_text(step[1], step[2])
				elif kind == "mark":
					status = e.push_mark(step[1])
				elif kind == "param":
					status = e.set_param(step[1], step[2])
				elif kind == "language":
					status = e.set_language(step[1])
				if status == _clarus.ERR_CANCELLED:
					break
				if status not in (_clarus.OK, _clarus.ERR_SYNTHESIS):
					log.debugWarning(f"Clarus: {kind} step: {self._lib.status_string(status)}")
			if status != _clarus.ERR_CANCELLED:
				status = e.finish()
		finally:
			self._speaking = None
		if status == _clarus.ERR_CANCELLED or not self._current(utterance):
			# Anything fed after NVDA stopped the player is old speech: drop it.
			with self._lock:
				if self._player is player:
					player.stop()
			return
		self._flush(player)
		if not self._queue.empty():
			return
		# Nothing more to say: wait for the audio to play, and if still nothing has been queued
		# (sync, not idle, first: idle would close the device under speech that arrives meanwhile),
		# let the player go idle and say so.
		player.sync()
		if self._queue.empty() and self._current(utterance):
			player.idle()
			synthDoneSpeaking.notify(synth=self)

	def _flush(self, player, onDone=None):
		data = bytes(self._pending)
		self._pending = bytearray()
		if data or onDone is not None:
			player.feed(data, onDone=onDone)

	def _onEvent(self, event):
		"""The engine's handler, on the worker thread."""
		utterance = self._speaking
		if utterance is None or not self._current(utterance):
			return _clarus.STOP
		player = self._player
		if player is None:
			return _clarus.STOP
		if event.type == _clarus.EVENT_AUDIO:
			if event.sample_count:
				self._pending += ctypes.string_at(event.samples, event.sample_count * 2)
				if len(self._pending) >= self._feedBytes:
					self._flush(player)
		elif event.type == _clarus.EVENT_MARK:
			index = event.id
			self._flush(player, onDone=lambda index=index: self._indexReached(index))
		return _clarus.CONTINUE if self._current(utterance) else _clarus.STOP

	def _indexReached(self, index):
		synthIndexReached.notify(synth=self, index=index)
