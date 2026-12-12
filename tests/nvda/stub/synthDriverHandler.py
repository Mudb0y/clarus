"""Stand-in for NVDA's synthDriverHandler: the SynthDriver base class with NVDA's auto-properties
(an attribute x is _get_x / _set_x), its setting factories, VoiceInfo and the two notifications."""
from collections import OrderedDict

import extensionPoints
from autoSettingsUtils.driverSetting import BooleanDriverSetting, DriverSetting, NumericDriverSetting
from autoSettingsUtils.utils import StringParameterInfo

synthIndexReached = extensionPoints.Action()
synthDoneSpeaking = extensionPoints.Action()


class VoiceInfo(StringParameterInfo):
	def __init__(self, id, displayName, language=None):
		self.language = language
		super().__init__(id, displayName)


class _AutoProperties(type):
	def __new__(mcls, name, bases, ns):
		cls = super().__new__(mcls, name, bases, ns)
		names = set()
		for klass in cls.__mro__:
			for k in vars(klass):
				if k.startswith(("_get_", "_set_")):
					names.add(k[5:])
		for n in names:
			if n in ns and not isinstance(ns[n], property):
				continue

			def get(self, n=n):
				return getattr(self, "_get_" + n)()

			def put(self, value, n=n):
				f = getattr(type(self), "_set_" + n, None)
				if f is None:
					raise AttributeError(f"{n} cannot be set")
				f(self, value)

			setattr(cls, n, property(get, put))
		return cls


class SynthDriver(metaclass=_AutoProperties):
	name = ""
	description = ""
	supportedSettings = ()
	supportedCommands = frozenset()
	supportedNotifications = frozenset()

	@classmethod
	def VoiceSetting(cls):
		return DriverSetting("voice", "&Voice", availableInSettingsRing=True)

	@classmethod
	def VariantSetting(cls):
		return DriverSetting("variant", "V&ariant", availableInSettingsRing=True)

	@classmethod
	def RateSetting(cls, minStep=1):
		return NumericDriverSetting("rate", "&Rate", availableInSettingsRing=True, minStep=minStep)

	@classmethod
	def RateBoostSetting(cls):
		return BooleanDriverSetting("rateBoost", "Rate boos&t", availableInSettingsRing=True)

	@classmethod
	def VolumeSetting(cls, minStep=1):
		return NumericDriverSetting("volume", "V&olume", availableInSettingsRing=True, defaultVal=100)

	@classmethod
	def PitchSetting(cls, minStep=1):
		return NumericDriverSetting("pitch", "&Pitch", availableInSettingsRing=True)

	@classmethod
	def InflectionSetting(cls, minStep=1):
		return NumericDriverSetting("inflection", "&Inflection", availableInSettingsRing=True)

	@classmethod
	def check(cls):
		return False

	def __init__(self):
		pass

	def terminate(self):
		pass

	def _get_language(self):
		return self.availableVoices[self.voice].language

	def _get_availableLanguages(self):
		return {self.availableVoices[v].language for v in self.availableVoices}

	def _get_availableVoices(self):
		if not hasattr(self, "_availableVoices"):
			self._availableVoices = self._getAvailableVoices()
		return self._availableVoices

	def _get_availableVariants(self):
		return self._getAvailableVariants()

	def _getAvailableVariants(self):
		return OrderedDict()

	def isSupported(self, settingID):
		return any(s.id == settingID for s in self.supportedSettings)
