# Clarus for Linda: the synthesizer driver.
# MIT License; see LICENSE at the top of the Clarus repository.

import contextlib
import os
from collections import OrderedDict

import addonHandler
import config
import languageHandler
import nvwave
from autoSettingsUtils.driverSetting import NumericDriverSetting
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

from . import _eci

with contextlib.suppress(addonHandler.AddonError):
	addonHandler.initTranslation()

RATE_SCALE = 1.5
BOOSTED_RATE_SCALE = 2.5
BRITISH_REGIONS = {"GB", "UK", "IE", "AU", "NZ", "ZA", "IN"}
CHINESE_TRADITIONAL_REGIONS = {"TW", "HK", "MO"}


class SynthDriver(BaseSynthDriver):
	name = "clarus"
	description = "Clarus"

	supportedSettings = (
		BaseSynthDriver.VoiceSetting(),
		BaseSynthDriver.VariantSetting(),
		BaseSynthDriver.RateSetting(),
		BaseSynthDriver.RateBoostSetting(),
		BaseSynthDriver.PitchSetting(),
		BaseSynthDriver.InflectionSetting(),
		BaseSynthDriver.VolumeSetting(),
		NumericDriverSetting(
			"headSize",
			# Translators: Label for a setting in voice settings dialog.
			_("Head si&ze"),
			availableInSettingsRing=True,
			# Translators: Label for a setting in synth settings ring.
			displayName=_("Head size"),
		),
		NumericDriverSetting(
			"roughness",
			# Translators: Label for a setting in voice settings dialog.
			_("Ro&ughness"),
			availableInSettingsRing=True,
			defaultVal=0,
			# Translators: Label for a setting in synth settings ring.
			displayName=_("Roughness"),
		),
		NumericDriverSetting(
			"breathiness",
			# Translators: Label for a setting in voice settings dialog.
			_("Breat&hiness"),
			availableInSettingsRing=True,
			defaultVal=0,
			# Translators: Label for a setting in synth settings ring.
			displayName=_("Breathiness"),
		),
	)
	supportedCommands = frozenset(
		{
			IndexCommand,
			CharacterModeCommand,
			LangChangeCommand,
			BreakCommand,
			PitchCommand,
			RateCommand,
			VolumeCommand,
			PhonemeCommand,
		}
	)
	supportedNotifications = frozenset({synthIndexReached, synthDoneSpeaking})

	@classmethod
	def check(cls) -> bool:
		return os.path.isfile(_eci.libraryPath())

	def __init__(self):
		super().__init__()
		self._engine = _eci.Engine(
			_eci.libraryPath(),
			_eci.LANGUAGES[0].id,
			self._makePlayer,
			self._onIndexReached,
			self._onDoneSpeaking,
		)
		log.info(f"Using Clarus, libeci {self._engine.version}, at {self._engine.sampleRate} Hz")
		self._language = self._matchLanguage(languageHandler.getLanguage()) or self._engine.languages[0]
		self._variant = "1"
		self._rate = 50
		self._rateBoost = False
		self._volume = 100
		self._applyPreset()

	def _makePlayer(self, sampleRate: int) -> nvwave.WavePlayer:
		return nvwave.WavePlayer(
			channels=1,
			samplesPerSec=sampleRate,
			bitsPerSample=16,
			outputDevice=config.conf["audio"]["outputDevice"],
		)

	def terminate(self):
		self._engine.terminate()

	def _onIndexReached(self, index: int) -> None:
		synthIndexReached.notify(synth=self, index=index)

	def _onDoneSpeaking(self) -> None:
		synthDoneSpeaking.notify(synth=self)

	def _matchLanguage(self, lang: str | None) -> int | None:
		if not lang:
			return None
		lang = languageHandler.normalizeLanguage(lang) or lang
		primary, _sep, region = lang.partition("_")
		region = region.upper()
		available = [_eci.LANGUAGES_BY_ID[languageId] for languageId in self._engine.languages]
		for language in available:
			if language.locale.lower() == lang.lower():
				return language.id
		family = [language for language in available if language.locale.split("_")[0] == primary.lower()]
		if not family:
			return None
		preferred = {
			"en": "engb" if region in BRITISH_REGIONS else "enus",
			"es": "eses" if region in ("", "ES") else "esus",
			"fr": "frca" if region == "CA" else "frfr",
			"zh": "zhtw" if region in CHINESE_TRADITIONAL_REGIONS else "zhcn",
		}.get(primary.lower())
		for language in family:
			if language.tag == preferred:
				return language.id
		return family[0].id

	def speak(self, speechSequence):
		items: list[_eci.Item] = []
		for item in speechSequence:
			if isinstance(item, str):
				items.append(_eci.Text(item))
			elif isinstance(item, IndexCommand):
				items.append(_eci.Index(item.index))
			elif isinstance(item, CharacterModeCommand):
				items.append(_eci.TextMode(1 if item.state else 0))
			elif isinstance(item, LangChangeCommand):
				items.append(_eci.SwitchLanguage(self._matchLanguage(item.lang) or self._language))
			elif isinstance(item, BreakCommand):
				items.append(_eci.Pause(item.time))
			elif isinstance(item, PitchCommand):
				items.append(_eci.VoiceParam(_eci.PITCH, item.newValue))
			elif isinstance(item, RateCommand):
				items.append(_eci.VoiceParam(_eci.SPEED, self._speed(item.newValue)))
			elif isinstance(item, VolumeCommand):
				items.append(_eci.VoiceParam(_eci.VOLUME, item.newValue))
			elif isinstance(item, PhonemeCommand):
				if item.text:
					items.append(_eci.Text(item.text))
			else:
				log.error(f"Unknown speech: {item!r}")
		self._engine.speak(_eci.Utterance(self._language, self._voiceParams(), items))

	def cancel(self):
		self._engine.cancel()

	def pause(self, switch):
		self._engine.player.pause(switch)

	def _speed(self, rate: int) -> int:
		return round(max(0, min(100, rate)) * (BOOSTED_RATE_SCALE if self._rateBoost else RATE_SCALE))

	def _voiceParams(self) -> tuple[int, ...]:
		params = [0] * _eci.VOICE_PARAMS
		params[_eci.GENDER] = self._gender
		params[_eci.HEAD_SIZE] = self._headSize
		params[_eci.PITCH] = self._pitch
		params[_eci.FLUCTUATION] = self._inflection
		params[_eci.ROUGHNESS] = self._roughness
		params[_eci.BREATHINESS] = self._breathiness
		params[_eci.SPEED] = self._speed(self._rate)
		params[_eci.VOLUME] = self._volume
		return tuple(params)

	def _applyPreset(self) -> None:
		preset = self._engine.presets(self._language)[int(self._variant) - 1].params
		self._gender = preset[_eci.GENDER]
		self._headSize = preset[_eci.HEAD_SIZE]
		self._pitch = preset[_eci.PITCH]
		self._inflection = preset[_eci.FLUCTUATION]
		self._roughness = preset[_eci.ROUGHNESS]
		self._breathiness = preset[_eci.BREATHINESS]

	def _getAvailableVoices(self):
		voices = OrderedDict()
		for languageId in self._engine.languages:
			language = _eci.LANGUAGES_BY_ID[languageId]
			voices[language.tag] = VoiceInfo(language.tag, language.name, language.locale)
		return voices

	def _get_voice(self):
		return _eci.LANGUAGES_BY_ID[self._language].tag

	def _set_voice(self, identifier):
		for languageId in self._engine.languages:
			if _eci.LANGUAGES_BY_ID[languageId].tag == identifier:
				self._language = languageId
				return
		raise ValueError(f"Clarus has no voice {identifier!r}")

	def _getAvailableVariants(self):
		presets = self._engine.presets(self._language)
		return OrderedDict(
			(str(number), VoiceInfo(str(number), preset.name))
			for number, preset in enumerate(presets, start=1)
		)

	def _get_variant(self):
		return self._variant

	def _set_variant(self, value):
		self._variant = value if value in self.availableVariants else "1"
		self._applyPreset()

	def _get_rate(self):
		return self._rate

	def _set_rate(self, value):
		self._rate = value

	def _get_rateBoost(self):
		return self._rateBoost

	def _set_rateBoost(self, value):
		self._rateBoost = bool(value)

	def _get_pitch(self):
		return self._pitch

	def _set_pitch(self, value):
		self._pitch = value

	def _get_inflection(self):
		return self._inflection

	def _set_inflection(self, value):
		self._inflection = value

	def _get_volume(self):
		return self._volume

	def _set_volume(self, value):
		self._volume = value

	def _get_headSize(self):
		return self._headSize

	def _set_headSize(self, value):
		self._headSize = value

	def _get_roughness(self):
		return self._roughness

	def _set_roughness(self, value):
		self._roughness = value

	def _get_breathiness(self):
		return self._breathiness

	def _set_breathiness(self, value):
		self._breathiness = value
