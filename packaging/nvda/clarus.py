"""NVDA speech driver for the in-process Clarus ECI library."""
import ctypes as C
from collections import OrderedDict
from pathlib import Path
from queue import SimpleQueue
from threading import Event, Thread

import config
import nvwave
from logHandler import log
from speech.commands import CharacterModeCommand, IndexCommand, LangChangeCommand
from synthDriverHandler import (
    SynthDriver as BaseSynthDriver,
    VoiceInfo,
    synthDoneSpeaking,
    synthIndexReached,
)

_DLL = Path(__file__).with_name("clarusNative") / "eci.dll"
_CALLBACK = C.CFUNCTYPE(C.c_int, C.c_void_p, C.c_int, C.c_long, C.c_void_p)
_SAMPLE_RATE = 11025
_BUFFER_SAMPLES = 512
# ECI dialect, NVDA locale, display name and text encoding.
_VOICES = (
    (0x10000, "en_US", "English (US)", "cp1252"),
    (0x10001, "en_GB", "English (UK)", "cp1252"),
    (0x40000, "de_DE", "German", "cp1252"),
    (0x20000, "es_ES", "Spanish (Spain)", "cp1252"),
    (0x20001, "es_MX", "Spanish (Latin America)", "cp1252"),
    (0x30000, "fr_FR", "French (France)", "cp1252"),
    (0x30001, "fr_CA", "French (Canada)", "cp1252"),
    (0x50000, "it_IT", "Italian", "cp1252"),
    (0x110000, "pl_PL", "Polish", "utf-8"),
    (0x80000, "ja_JP", "Japanese", "cp932"),
    (0x90000, "fi_FI", "Finnish", "cp1252"),
    (0x70000, "pt_BR", "Portuguese (Brazil)", "cp1252"),
    (0xA0000, "ko_KR", "Korean", "cp949"),
    (0x60000, "zh_CN", "Mandarin (China)", "gbk"),
    (0x60001, "zh_TW", "Mandarin (Taiwan)", "big5"),
)


def _load_library():
    lib = C.WinDLL(str(_DLL))
    handle, integer = C.c_void_p, C.c_int
    signatures = {
        "eciNewEx": (handle, integer),
        "eciDelete": (handle, handle),
        "eciGetAvailableLanguages": (integer, C.POINTER(integer), C.POINTER(integer)),
        "eciRegisterCallback": (None, handle, _CALLBACK, handle),
        "eciSetOutputBuffer": (integer, handle, integer, C.POINTER(C.c_short)),
        "eciSetParam": (integer, handle, integer, integer),
        "eciSetVoiceParam": (integer, handle, integer, integer, integer),
        "eciAddText": (integer, handle, C.c_char_p),
        "eciInsertIndex": (integer, handle, integer),
        "eciSynthesize": (integer, handle),
        "eciSynchronize": (integer, handle),
        "eciStop": (integer, handle),
    }
    for name, (result, *arguments) in signatures.items():
        function = getattr(lib, name)
        function.restype = result
        function.argtypes = arguments
    return lib


class SynthDriver(BaseSynthDriver):
    name = "clarus"
    description = "Clarus"
    supportedSettings = (
        BaseSynthDriver.VoiceSetting(),
        BaseSynthDriver.RateSetting(),
        BaseSynthDriver.PitchSetting(),
        BaseSynthDriver.VolumeSetting(),
    )
    supportedCommands = {IndexCommand, CharacterModeCommand, LangChangeCommand}
    supportedNotifications = {synthIndexReached, synthDoneSpeaking}

    @classmethod
    def check(cls):
        try:
            _load_library()
        except (OSError, AttributeError):
            return False
        return True

    def __init__(self):
        super().__init__()
        self._lib = _load_library()
        languages = (C.c_int * 64)()
        count = C.c_int(len(languages))
        if self._lib.eciGetAvailableLanguages(languages, C.byref(count)):
            raise RuntimeError("Could not enumerate Clarus languages")
        available = set(languages[:count.value])
        self._voices = {
            locale: (dialect, label, encoding)
            for dialect, locale, label, encoding in _VOICES if dialect in available
        }
        if not self._voices:
            raise RuntimeError("The Clarus DLL has no available voices")
        self._voice = next(iter(self._voices))
        self._rate, self._pitch, self._volume = 50, 50, 100
        self._buffer = (C.c_short * _BUFFER_SAMPLES)()
        self._callback = _CALLBACK(self._on_eci_event)
        self._queue = SimpleQueue()
        self._generation = Event()
        self._active = self._generation
        self._player = nvwave.WavePlayer(
            channels=1, samplesPerSec=_SAMPLE_RATE, bitsPerSample=16,
            outputDevice=config.conf["audio"]["outputDevice"],
        )
        self._handle = None
        try:
            self._open_voice(self._voice)
            self._worker = Thread(target=self._run, name="Clarus speech", daemon=True)
            self._worker.start()
        except Exception:
            if self._handle:
                self._lib.eciDelete(self._handle)
            self._player.close()
            raise

    def _open_voice(self, locale):
        # Open the stream in its initial language so its text converter starts in the right mode.
        handle = self._lib.eciNewEx(self._voices[locale][0])
        if not handle:
            raise RuntimeError(f"Could not initialize Clarus for {locale}")
        try:
            self._lib.eciRegisterCallback(handle, self._callback, None)
            if not self._lib.eciSetOutputBuffer(handle, _BUFFER_SAMPLES, self._buffer):
                raise RuntimeError("Could not set the Clarus audio buffer")
            if self._lib.eciSetParam(handle, 0, 1) < 0:  # Queue input until eciSynthesize.
                raise RuntimeError("Could not set Clarus synthesis mode")
            if self._lib.eciSetParam(handle, 5, _SAMPLE_RATE) < 0:
                raise RuntimeError("Could not set the Clarus sample rate")
        except Exception:
            self._lib.eciDelete(handle)
            raise
        if self._handle:
            self._lib.eciDelete(self._handle)
        self._handle = handle
        self._stream_voice = locale

    def _getAvailableVoices(self):
        return OrderedDict(
            (locale, VoiceInfo(locale, label, locale))
            for locale, (_, label, _) in self._voices.items()
        )

    def _get_voice(self):
        return self._voice

    def _set_voice(self, value):
        if value in self._voices:
            self._voice = value

    def _get_language(self):
        return self._voice

    def _get_rate(self):
        return self._rate

    def _set_rate(self, value):
        self._rate = value

    def _get_pitch(self):
        return self._pitch

    def _set_pitch(self, value):
        self._pitch = value

    def _get_volume(self):
        return self._volume

    def _set_volume(self, value):
        self._volume = value

    def speak(self, speechSequence):
        self._queue.put((self._generation, tuple(speechSequence), self._voice,
                         self._rate, self._pitch, self._volume))

    def cancel(self):
        self._generation.set()
        self._generation = Event()
        self._player.stop()

    def pause(self, switch):
        self._player.pause(switch)

    def terminate(self):
        self.cancel()
        self._queue.put(None)
        self._worker.join()
        self._lib.eciDelete(self._handle)
        self._player.close()
        super().terminate()

    def _on_eci_event(self, handle, message, value, data):
        if self._active.is_set():
            return 2  # eciDataAbort
        try:
            if message == 0:  # eciWaveformBuffer
                self._player.feed(C.string_at(self._buffer, value * C.sizeof(C.c_short)))
            elif message == 2:  # eciIndexReply
                self._player.sync()
                if not self._active.is_set():
                    synthIndexReached.notify(synth=self, index=value)
        except Exception:
            log.exception("Clarus audio delivery failed")
            return 2
        return 1  # eciDataProcessed

    def _set_param(self, param, value):
        if self._lib.eciSetParam(self._handle, param, value) < 0:
            raise RuntimeError(f"Clarus rejected parameter {param}: {value}")

    def _select_voice(self, locale, rate, pitch, volume):
        for param, value in ((6, round(40 + rate * 1.6)), (2, pitch), (7, volume)):
            if self._lib.eciSetVoiceParam(self._handle, 0, param, value) < 0:
                raise RuntimeError(f"Clarus rejected voice parameter {param}: {value}")
        return self._voices[locale][2]

    def _locale(self, language, default):
        if not language:
            return default
        language = language.replace("-", "_")
        if language in self._voices:
            return language
        base = language.split("_")[0]
        if default.split("_")[0] == base:
            return default
        return next((locale for locale in self._voices if locale.split("_")[0] == base), default)

    def _synthesize(self, sequence, voice, rate, pitch, volume):
        if voice != self._stream_voice:
            self._open_voice(voice)
        encoding = self._select_voice(voice, rate, pitch, volume)
        spelling = 0
        self._set_param(2, spelling)
        for item in sequence:
            if self._active.is_set():
                return
            if isinstance(item, str):
                text = item.replace("\0", " ").encode(encoding, errors="replace")
                if text and not self._lib.eciAddText(self._handle, text):
                    raise RuntimeError("Clarus rejected text")
            elif isinstance(item, IndexCommand):
                if not self._lib.eciInsertIndex(self._handle, item.index):
                    raise RuntimeError("Clarus rejected a speech index")
            elif isinstance(item, CharacterModeCommand):
                spelling = int(item.state)
                self._set_param(2, spelling)
            elif isinstance(item, LangChangeCommand):
                locale = self._locale(item.lang, voice)
                if locale != self._stream_voice:
                    self._flush()
                    if self._active.is_set():
                        return
                    self._open_voice(locale)
                    encoding = self._select_voice(locale, rate, pitch, volume)
                    self._set_param(2, spelling)
        self._flush()
        if not self._active.is_set():
            self._player.idle()

    def _flush(self):
        if not self._active.is_set():
            if not self._lib.eciSynthesize(self._handle):
                raise RuntimeError("Clarus could not start synthesis")
            if not self._lib.eciSynchronize(self._handle) and not self._active.is_set():
                raise RuntimeError("Clarus could not complete synthesis")

    def _run(self):
        while (job := self._queue.get()) is not None:
            self._active, *utterance = job
            if self._active.is_set():
                continue
            try:
                self._synthesize(*utterance)
            except Exception:
                log.exception("Clarus synthesis failed")
                self._lib.eciStop(self._handle)
                self._player.stop()
            if self._active.is_set():
                self._lib.eciStop(self._handle)
                self._player.stop()
            else:
                synthDoneSpeaking.notify(synth=self)
