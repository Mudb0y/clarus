"""Stand-in for NVDA's speech.commands: the commands a synthesizer receives. A prosody command's
newValue is the configured value (DEFAULTS, as NVDA reads config.conf["speech"][synth]) changed by
its offset or multiplier, as in NVDA."""

DEFAULTS = {"pitch": 50, "rate": 50, "volume": 100}


class SynthCommand:
	pass


class IndexCommand(SynthCommand):
	def __init__(self, index):
		self.index = index

	def __repr__(self):
		return f"IndexCommand({self.index})"


class CharacterModeCommand(SynthCommand):
	def __init__(self, state):
		self.state = state
		self.isDefault = not state


class LangChangeCommand(SynthCommand):
	def __init__(self, lang):
		self.lang = lang
		self.isDefault = not lang


class BreakCommand(SynthCommand):
	def __init__(self, time=0):
		self.time = time


class PhonemeCommand(SynthCommand):
	def __init__(self, ipa, text=None):
		self.ipa = ipa
		self.text = text


class BaseProsodyCommand(SynthCommand):
	settingName = None

	def __init__(self, offset=0, multiplier=1):
		if offset != 0 and multiplier != 1:
			raise ValueError("offset and multiplier both specified")
		self._offset = offset
		self._multiplier = multiplier
		self.isDefault = offset == 0 and multiplier == 1

	@property
	def defaultValue(self):
		return DEFAULTS[self.settingName]

	@property
	def multiplier(self):
		if self._multiplier != 1:
			return self._multiplier
		if self._offset == 0:
			return 1
		return float(self.defaultValue + self._offset) / self.defaultValue

	@property
	def newValue(self):
		if self._offset != 0:
			val = self.defaultValue + self._offset
		elif self._multiplier != 1:
			val = self.defaultValue * self._multiplier
		else:
			val = self.defaultValue
		return int(max(0, min(100, val)))


class PitchCommand(BaseProsodyCommand):
	settingName = "pitch"


class RateCommand(BaseProsodyCommand):
	settingName = "rate"


class VolumeCommand(BaseProsodyCommand):
	settingName = "volume"
