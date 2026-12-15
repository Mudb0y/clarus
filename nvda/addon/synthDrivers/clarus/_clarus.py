# _clarus.py -- a ctypes binding of the Clarus C API (include/clarus.h) for the NVDA driver.
#
# Nothing here imports NVDA: the module loads clarus.dll for the architecture of the Python that
# runs it (x86, x64 or arm64, from the folders beside this file) and wraps the calls the driver
# makes. tests/nvda/ loads it against the library of a Linux build the same way.
#
# The library is MIT licensed; see LICENSE and NOTICE in the add-on.

import ctypes
import os
import struct
import sys
from ctypes import (
	CFUNCTYPE,
	POINTER,
	Structure,
	c_char_p,
	c_int,
	c_int32,
	c_size_t,
	c_uint,
	c_uint8,
	c_uint32,
	c_uint64,
	c_void_p,
)

# ---- the header's constants ---------------------------------------------------------------------

OK = 0
ERR_INVALID_ARGUMENT = -1
ERR_UNSUPPORTED = -3
ERR_BUSY = -4
ERR_CANCELLED = -5
ERR_SYNTHESIS = -8

PARAM_GENDER = 0
PARAM_HEAD_SIZE = 1
PARAM_PITCH = 2
PARAM_PITCH_RANGE = 3
PARAM_ROUGHNESS = 4
PARAM_BREATHINESS = 5
PARAM_RATE = 6
PARAM_VOLUME = 7
PARAM_TEXT_MODE = 16
PARAM_READ_YEARS = 17
PARAM_ABBREVIATIONS = 18
PARAM_BUILTIN_DICTIONARY = 19
PARAM_CLARITY = 20
PARAM_PHONEME_EVENTS = 21
PARAM_SAMPLE_RATE = 32
PARAM_SAMPLE_FORMAT = 33
PARAM_WIDEBAND = 34

TEXT_NORMAL = 0
TEXT_SPELL = 1
TEXT_SPELL_ALL = 2

EVENT_AUDIO = 1
EVENT_MARK = 2
EVENT_PHONEME = 3
EVENT_SOUND = 4
EVENT_END = 5

CONTINUE = 0
STOP = 1

INPUT_ANNOTATIONS = 1
INPUT_SSML = 2

NUL_TERMINATED = ctypes.c_size_t(-1).value

#: The version of the API this binding was written against, as CLARUS_VERSION writes it.
BINDING_VERSION = (1 << 16) | (0 << 8) | 0


# ---- the header's structures --------------------------------------------------------------------


class Language(Structure):
	_fields_ = [
		("tag", c_char_p),
		("name", c_char_p),
		("native_name", c_char_p),
		("voice_count", c_size_t),
	]


class Voice(Structure):
	_fields_ = [
		("language", POINTER(Language)),
		("index", c_size_t),
		("id", c_char_p),
		("name", c_char_p),
		("gender", c_int32),
		("head_size", c_int32),
		("pitch", c_int32),
		("pitch_range", c_int32),
		("roughness", c_int32),
		("breathiness", c_int32),
		("rate", c_int32),
		("volume", c_int32),
	]


class Mouth(Structure):
	_fields_ = [
		(name, c_uint8)
		for name in (
			"height",
			"width",
			"upturn",
			"jaw_open",
			"teeth_upper",
			"teeth_lower",
			"tongue",
			"lip_tension",
		)
	]


class Event(Structure):
	_fields_ = [
		("type", c_int),
		("sample_rate", c_uint32),
		("offset", c_uint64),
		("samples", c_void_p),
		("sample_count", c_size_t),
		("id", c_int32),
		("name", c_char_p),
		("mouth", Mouth),
	]


#: int (*clarus_event_fn)(void *user, const clarus_event *event); the C default calling convention
#: on every architecture, __cdecl on 32-bit Windows.
EVENT_FN = CFUNCTYPE(c_int, c_void_p, POINTER(Event))


class ClarusError(Exception):
	def __init__(self, function, status, text):
		super().__init__(f"{function}: {text} ({status})")
		self.function = function
		self.status = status


# ---- finding the library ------------------------------------------------------------------------


def architecture():
	"""The architecture of this Python process: "x86", "x64" or "arm64".

	A DLL loads only into a process of its own architecture, so this is the interpreter's, not the
	machine's: a 32-bit NVDA on 64-bit Windows is x86, an x64 NVDA on an ARM64 PC is x64.
	"""
	version = sys.version.upper()
	if "ARM64" in version or "AARCH64" in version:
		return "arm64"
	if struct.calcsize("P") == 8:
		return "x64"
	return "x86"


#: Set by a test to load a given library file in place of the add-on's own.
LIBRARY_OVERRIDE = None


def library_candidates(base=None):
	"""The files to try, in order, for this process."""
	if LIBRARY_OVERRIDE:
		return [LIBRARY_OVERRIDE]
	base = base or os.path.dirname(os.path.abspath(__file__))
	arch = architecture()
	names = [os.path.join(base, arch, "clarus.dll")]
	if arch == "arm64":
		# An ARM64EC process can also load an x64 library.
		names.append(os.path.join(base, "x64", "clarus.dll"))
	return names


# ---- the library --------------------------------------------------------------------------------


class Library:
	"""clarus.dll, loaded once, with the prototypes of the calls the driver makes."""

	def __init__(self, path=None):
		errors = []
		self.dll = None
		for candidate in [path] if path else library_candidates():
			try:
				self.dll = ctypes.CDLL(candidate)
				self.path = candidate
				break
			except OSError as e:
				errors.append(f"{candidate}: {e}")
		if self.dll is None:
			raise OSError("Clarus library not loaded: " + "; ".join(errors))
		d = self.dll
		self._proto("clarus_status_string", c_char_p, c_int)
		self._proto("clarus_version", c_uint32)
		self._proto("clarus_version_string", c_char_p)
		self._proto("clarus_language_count", c_size_t)
		self._proto("clarus_language_get", POINTER(Language), c_size_t)
		self._proto("clarus_language_find", POINTER(Language), c_char_p)
		self._proto("clarus_language_voice", POINTER(Voice), POINTER(Language), c_size_t)
		self._proto("clarus_language_find_voice", POINTER(Voice), POINTER(Language), c_char_p)
		self._proto("clarus_engine_new", c_int, c_char_p, POINTER(c_void_p))
		self._proto("clarus_engine_free", None, c_void_p)
		self._proto("clarus_engine_set_handler", c_int, c_void_p, EVENT_FN, c_void_p)
		self._proto("clarus_engine_language", POINTER(Language), c_void_p)
		self._proto("clarus_engine_set_language", c_int, c_void_p, c_char_p)
		self._proto("clarus_engine_set_voice", c_int, c_void_p, POINTER(Voice))
		self._proto("clarus_engine_set_param", c_int, c_void_p, c_int, c_int32)
		self._proto("clarus_engine_get_param", c_int, c_void_p, c_int, POINTER(c_int32))
		self._proto("clarus_engine_push_text", c_int, c_void_p, c_char_p, c_size_t, c_uint)
		self._proto("clarus_engine_push_mark", c_int, c_void_p, c_int32)
		self._proto("clarus_engine_finish", c_int, c_void_p)
		self._proto("clarus_engine_cancel", None, c_void_p)
		self.version = d.clarus_version()
		if (self.version >> 16) != (BINDING_VERSION >> 16):
			raise OSError(
				f"Clarus library {self.version_string()} is not version {BINDING_VERSION >> 16}.x",
			)
		self.languages = []
		for i in range(d.clarus_language_count()):
			lang = d.clarus_language_get(i)
			if lang:
				self.languages.append(LanguageInfo(self, lang))

	def _proto(self, name, restype, *argtypes):
		f = getattr(self.dll, name)
		f.restype = restype
		f.argtypes = argtypes

	def version_string(self):
		return self.dll.clarus_version_string().decode("ascii", "replace")

	def status_string(self, status):
		return self.dll.clarus_status_string(status).decode("utf-8", "replace")

	def check(self, function, status):
		if status != OK:
			raise ClarusError(function, status, self.status_string(status))
		return status

	def find_language(self, tag):
		"""The language a tag names (BCP 47, "_" for "-" allowed), with the library's fallbacks, or
		None."""
		ptr = self.dll.clarus_language_find(tag.encode("ascii", "replace") if tag else None)
		if not ptr:
			return None
		key = ctypes.addressof(ptr.contents)
		for lang in self.languages:
			if lang.address == key:
				return lang
		return None


def _text(value):
	return value.decode("utf-8", "replace") if value else ""


class VoiceInfo:
	"""A built-in voice, copied out of the library's static record (which stays valid while the
	library is loaded; the pointer is kept for clarus_engine_set_voice)."""

	def __init__(self, ptr):
		v = ptr.contents
		self.ptr = ptr
		self.index = v.index
		self.id = _text(v.id)
		self.name = _text(v.name)
		self.gender = v.gender
		self.head_size = v.head_size
		self.pitch = v.pitch
		self.pitch_range = v.pitch_range
		self.roughness = v.roughness
		self.breathiness = v.breathiness
		self.rate = v.rate
		self.volume = v.volume


class LanguageInfo:
	def __init__(self, library, ptr):
		lang = ptr.contents
		self.ptr = ptr
		self.address = ctypes.addressof(lang)
		self.tag = _text(lang.tag)
		self.name = _text(lang.name)
		self.native_name = _text(lang.native_name)
		self.voices = []
		for i in range(lang.voice_count):
			v = library.dll.clarus_language_voice(ptr, i)
			if v:
				self.voices.append(VoiceInfo(v))

	def voice(self, voice_id):
		"""The voice with this id, or the language's default voice."""
		for v in self.voices:
			if v.id == voice_id:
				return v
		return self.voices[0] if self.voices else None


class Engine:
	"""One clarus_engine. Every method but cancel() must be called from one thread at a time
	(the driver's worker); cancel() may be called from any thread."""

	def __init__(self, library, language=None):
		self.lib = library
		handle = c_void_p()
		library.check(
			"clarus_engine_new",
			library.dll.clarus_engine_new(language.encode("ascii") if language else None, ctypes.byref(handle)),
		)
		self.handle = handle
		self._handler = None

	def free(self):
		if self.handle:
			self.lib.dll.clarus_engine_free(self.handle)
			self.handle = None

	def set_handler(self, fn):
		"""fn(event: Event) -> CONTINUE or STOP, called on the thread that speaks."""

		def trampoline(user, event):
			try:
				return STOP if fn(event.contents) == STOP else CONTINUE
			except Exception:  # an exception must not cross into C
				return STOP

		self._handler = EVENT_FN(trampoline)  # kept alive as long as the engine may call it
		self.lib.check(
			"clarus_engine_set_handler",
			self.lib.dll.clarus_engine_set_handler(self.handle, self._handler, None),
		)

	def set_param(self, param, value):
		return self.lib.dll.clarus_engine_set_param(self.handle, param, int(value))

	def get_param(self, param):
		value = c_int32()
		self.lib.check(
			"clarus_engine_get_param",
			self.lib.dll.clarus_engine_get_param(self.handle, param, ctypes.byref(value)),
		)
		return value.value

	def set_voice(self, voice):
		return self.lib.dll.clarus_engine_set_voice(self.handle, voice.ptr)

	def set_language(self, tag):
		return self.lib.dll.clarus_engine_set_language(self.handle, tag.encode("ascii", "replace"))

	def language(self):
		ptr = self.lib.dll.clarus_engine_language(self.handle)
		return _text(ptr.contents.tag) if ptr else ""

	def push_text(self, text, flags=0):
		data = text.encode("utf-8", "replace") if isinstance(text, str) else text
		return self.lib.dll.clarus_engine_push_text(self.handle, data, len(data), flags)

	def push_mark(self, mark_id):
		return self.lib.dll.clarus_engine_push_mark(self.handle, int(mark_id))

	def finish(self):
		return self.lib.dll.clarus_engine_finish(self.handle)

	def cancel(self):
		if self.handle:
			self.lib.dll.clarus_engine_cancel(self.handle)
