"""NVDA speech driver for the in-process Clarus ECI library."""
import ctypes as C
from collections import OrderedDict
from dataclasses import dataclass, replace
from pathlib import Path
from queue import SimpleQueue
from threading import Condition, Event, Lock, Thread

import config
import nvwave
from autoSettingsUtils.driverSetting import BooleanDriverSetting, DriverSetting, NumericDriverSetting
from autoSettingsUtils.utils import StringParameterInfo
from logHandler import log
from speech.commands import CharacterModeCommand, IndexCommand, LangChangeCommand
from synthDriverHandler import (
    SynthDriver as BaseSynthDriver,
    VoiceInfo,
    synthDoneSpeaking,
    synthIndexReached,
)

_DLL = Path(__file__).with_name("clarusEciNative") / "eci.dll"
_CALLBACK = C.CFUNCTYPE(C.c_int, C.c_void_p, C.c_int, C.c_long, C.c_void_p)
_SAMPLE_RATE = 11025
_BUFFER_SAMPLES = 512
_PRESETS = range(1, 9)
_SAMPLE_RATES = (8000, 11025, 16000, 22050, 32000, 44100, 48000)
_DEFAULT_PARAM_LOCK = Lock()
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


@dataclass(frozen=True)
class _Settings:
    variant: str = "1"
    rate: int = 50
    pitch: int = 50
    volume: int = 100
    inflection: int = 30
    headSize: int = 50
    roughness: int = 0
    breathiness: int = 0
    gender: str = "0"
    abbreviationDictionary: bool = False
    phrasePrediction: bool = False
    voiceTags: bool = False
    builtInDictionary: bool = True
    numberMode: bool = True
    pauseMode: str = "1"
    sampleRate: str = "11025"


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
        "eciSetDefaultParam": (integer, integer, integer),
        "eciCopyVoice": (integer, handle, integer, integer),
        "eciGetVoiceName": (integer, handle, integer, handle),
        "eciGetVoiceParam": (integer, handle, integer, integer),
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
    name = "clarusEci"
    description = "Clarus ECI"
    supportedSettings = (
        BaseSynthDriver.VoiceSetting(),
        BaseSynthDriver.VariantSetting(),
        BaseSynthDriver.RateSetting(),
        BaseSynthDriver.PitchSetting(),
        BaseSynthDriver.InflectionSetting(),
        BaseSynthDriver.VolumeSetting(),
        NumericDriverSetting("headSize", "&Head size", defaultVal=50),
        NumericDriverSetting("roughness", "Rou&ghness", defaultVal=0),
        NumericDriverSetting("breathiness", "&Breathiness", defaultVal=0),
        DriverSetting("gender", "Voice g&ender", defaultVal="0"),
        BooleanDriverSetting("abbreviationDictionary", "Use &abbreviation dictionary"),
        BooleanDriverSetting("phrasePrediction", "Phrase &prediction"),
        BooleanDriverSetting("voiceTags", "Process &ECI tags"),
        BooleanDriverSetting("builtInDictionary", "Use built-in &pronunciation dictionary", defaultVal=True),
        BooleanDriverSetting("numberMode", "Read four-digit numbers as &years where supported", defaultVal=True),
        DriverSetting("pauseMode", "Shorten pa&uses", defaultVal="1"),
        DriverSetting("sampleRate", "&Sample rate", defaultVal="11025"),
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
        self._settings = _Settings()
        self._buffer = (C.c_short * _BUFFER_SAMPLES)()
        self._callback = _CALLBACK(self._on_eci_event)
        self._queue = SimpleQueue()
        self._generation = Event()
        self._active = self._generation
        self._audio_state = Condition()
        self._paused = False
        self._player = self._create_player(_SAMPLE_RATE)
        self._player_rate = _SAMPLE_RATE
        self._handle = None
        try:
            self._open_voice(self._voice, self._settings)
            self._variants = self._read_variants()
            self._preset_timbre = self._read_preset_timbre(self._voice)
            self._settings = replace(self._settings, **self._preset_timbre["1"])
            self._worker = Thread(target=self._run, name="Clarus speech", daemon=True)
            self._worker.start()
        except Exception:
            if self._handle:
                self._lib.eciDelete(self._handle)
            self._player.close()
            raise

    @staticmethod
    def _create_player(sample_rate):
        return nvwave.WavePlayer(
            channels=1, samplesPerSec=sample_rate, bitsPerSample=16,
            outputDevice=config.conf["audio"]["outputDevice"],
        )

    def _new_handle(self, locale, phrase_prediction):
        # ECI parameter 11 is read from the process default at instance creation.
        with _DEFAULT_PARAM_LOCK:
            previous = self._lib.eciSetDefaultParam(11, int(phrase_prediction))
            if previous < 0:
                raise RuntimeError("Could not set Clarus phrase prediction")
            try:
                return self._lib.eciNewEx(self._voices[locale][0])
            finally:
                self._lib.eciSetDefaultParam(11, previous)

    def _open_voice(self, locale, settings):
        # Open the stream in its initial language so its text converter starts in the right mode.
        handle = self._new_handle(locale, settings.phrasePrediction)
        if not handle:
            raise RuntimeError(f"Could not initialize Clarus for {locale}")
        try:
            self._lib.eciRegisterCallback(handle, self._callback, None)
            if not self._lib.eciSetOutputBuffer(handle, _BUFFER_SAMPLES, self._buffer):
                raise RuntimeError("Could not set the Clarus audio buffer")
            if self._lib.eciSetParam(handle, 0, 1) < 0:  # Queue input until eciSynthesize.
                raise RuntimeError("Could not set Clarus synthesis mode")
            if self._lib.eciSetParam(handle, 5, int(settings.sampleRate)) < 0:
                raise RuntimeError("Could not set the Clarus sample rate")
        except Exception:
            self._lib.eciDelete(handle)
            raise
        if self._handle:
            self._lib.eciDelete(self._handle)
        self._handle = handle
        self._stream = (locale, settings.phrasePrediction, settings.sampleRate)
        self._stream_variant = None

    def _read_variants(self):
        variants = OrderedDict()
        for number in _PRESETS:
            name = C.create_string_buffer(31)
            if not self._lib.eciGetVoiceName(self._handle, number, name):
                raise RuntimeError(f"Could not read Clarus preset {number}")
            variants[str(number)] = StringParameterInfo(str(number), name.value.decode("ascii"))
        return variants

    def _read_preset_timbre(self, locale):
        # Settings queries must not use the worker's live stream.
        handle = self._new_handle(locale, False)
        if not handle:
            raise RuntimeError(f"Could not read Clarus presets for {locale}")
        try:
            presets = {}
            for preset in _PRESETS:
                gender, head_size, inflection, roughness, breathiness = (
                    self._lib.eciGetVoiceParam(handle, preset, param) for param in (0, 1, 3, 4, 5)
                )
                presets[str(preset)] = dict(gender=str(gender), headSize=head_size,
                                           inflection=inflection, roughness=roughness,
                                           breathiness=breathiness)
            return presets
        finally:
            self._lib.eciDelete(handle)

    def _getAvailableVoices(self):
        return OrderedDict(
            (locale, VoiceInfo(locale, label, locale))
            for locale, (_, label, _) in self._voices.items()
        )

    def _get_voice(self):
        return self._voice

    def _set_voice(self, value):
        if value in self._voices and value != self._voice:
            self._preset_timbre = self._read_preset_timbre(value)
            self._voice = value

    def _get_language(self):
        return self._voice

    def _getAvailableVariants(self):
        return self._variants

    def _get_variant(self):
        return self._settings.variant

    def _set_variant(self, value):
        if value in self._preset_timbre and value != self._settings.variant:
            self._settings = replace(self._settings, variant=value, **self._preset_timbre[value])

    def _get_availableGenders(self):
        return OrderedDict((key, StringParameterInfo(key, label))
                           for key, label in (("0", "Male"), ("1", "Female")))

    def _get_availablePausemodes(self):
        choices = (("0", "Never"), ("1", "Only at text end"), ("2", "Always"))
        return OrderedDict((key, StringParameterInfo(key, label)) for key, label in choices)

    def _get_availableSamplerates(self):
        return OrderedDict((str(rate), StringParameterInfo(str(rate), f"{rate:,} Hz"))
                           for rate in _SAMPLE_RATES)

    def _get_rate(self):
        return self._settings.rate

    def _set_rate(self, value):
        self._settings = replace(self._settings, rate=value)

    def _get_pitch(self):
        return self._settings.pitch

    def _set_pitch(self, value):
        self._settings = replace(self._settings, pitch=value)

    def _get_volume(self):
        return self._settings.volume

    def _set_volume(self, value):
        self._settings = replace(self._settings, volume=value)

    def _get_inflection(self):
        return self._settings.inflection

    def _set_inflection(self, value):
        self._settings = replace(self._settings, inflection=value)

    def _get_headSize(self):
        return self._settings.headSize

    def _set_headSize(self, value):
        self._settings = replace(self._settings, headSize=value)

    def _get_roughness(self):
        return self._settings.roughness

    def _set_roughness(self, value):
        self._settings = replace(self._settings, roughness=value)

    def _get_breathiness(self):
        return self._settings.breathiness

    def _set_breathiness(self, value):
        self._settings = replace(self._settings, breathiness=value)

    def _get_gender(self):
        return self._settings.gender

    def _set_gender(self, value):
        if value in ('0', '1'):
            self._settings = replace(self._settings, gender=value)

    def _get_abbreviationDictionary(self):
        return self._settings.abbreviationDictionary

    def _set_abbreviationDictionary(self, value):
        self._settings = replace(self._settings, abbreviationDictionary=value)

    def _get_phrasePrediction(self):
        return self._settings.phrasePrediction

    def _set_phrasePrediction(self, value):
        self._settings = replace(self._settings, phrasePrediction=value)

    def _get_voiceTags(self):
        return self._settings.voiceTags

    def _set_voiceTags(self, value):
        self._settings = replace(self._settings, voiceTags=value)

    def _get_builtInDictionary(self):
        return self._settings.builtInDictionary

    def _set_builtInDictionary(self, value):
        self._settings = replace(self._settings, builtInDictionary=value)

    def _get_numberMode(self):
        return self._settings.numberMode

    def _set_numberMode(self, value):
        self._settings = replace(self._settings, numberMode=value)

    def _get_pauseMode(self):
        return self._settings.pauseMode

    def _set_pauseMode(self, value):
        if value in ('0', '1', '2'):
            self._settings = replace(self._settings, pauseMode=value)

    def _get_sampleRate(self):
        return self._settings.sampleRate

    def _set_sampleRate(self, value):
        if value in map(str, _SAMPLE_RATES):
            self._settings = replace(self._settings, sampleRate=value)

    def speak(self, speechSequence):
        self._queue.put((self._generation, tuple(speechSequence), self._voice, self._settings))

    def cancel(self):
        with self._audio_state:
            self._generation.set()
            self._generation = Event()
            self._player.stop()
            self._paused = False
            self._audio_state.notify_all()

    def pause(self, switch):
        with self._audio_state:
            self._player.pause(switch)
            self._paused = switch
            self._audio_state.notify_all()

    def terminate(self):
        self.cancel()
        self._queue.put(None)
        self._worker.join()
        self._lib.eciDelete(self._handle)
        self._player.close()
        super().terminate()

    def _on_eci_event(self, handle, message, value, data):
        with self._audio_state:
            self._audio_state.wait_for(lambda: self._active.is_set() or not self._paused)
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

    def _select_voice(self, locale, settings):
        stream = (locale, settings.phrasePrediction, settings.sampleRate)
        if stream != self._stream:
            self._open_voice(locale, settings)
        # Inline tags can change the preset even when NVDA's selection is unchanged.
        if self._stream_variant != settings.variant:
            if not self._lib.eciCopyVoice(self._handle, int(settings.variant), 0):
                raise RuntimeError(f"Could not select Clarus preset {settings.variant}")
        self._stream_variant = None if settings.voiceTags else settings.variant
        voice_params = (
            (0, int(settings.gender)), (1, settings.headSize), (2, settings.pitch),
            (3, settings.inflection), (4, settings.roughness), (5, settings.breathiness),
            (6, round(40 + settings.rate * 1.6)), (7, settings.volume),
        )
        for param, value in voice_params:
            if self._lib.eciSetVoiceParam(self._handle, 0, param, value) < 0:
                raise RuntimeError(f"Clarus rejected voice parameter {param}: {value}")
        for param, value in (
            (1, settings.voiceTags), (3, not settings.abbreviationDictionary),
            (10, settings.numberMode), (33, int(settings.pauseMode)), (34, settings.builtInDictionary),
        ):
            self._set_param(param, int(value))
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

    def _synthesize(self, sequence, voice, settings):
        sample_rate = int(settings.sampleRate)
        if sample_rate != self._player_rate:
            player = self._create_player(sample_rate)
            with self._audio_state:
                self._player.close()
                self._player = player
                if self._paused:
                    self._player.pause(True)
                self._player_rate = sample_rate
        encoding = self._select_voice(voice, settings)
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
                if locale != self._stream[0]:
                    self._flush()
                    if self._active.is_set():
                        return
                    encoding = self._select_voice(locale, settings)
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
            failed = False
            try:
                self._synthesize(*utterance)
            except Exception:
                log.exception("Clarus synthesis failed")
                self._stream_variant = None
                failed = True
            if failed or self._active.is_set():
                self._lib.eciStop(self._handle)
                with self._audio_state:
                    self._player.stop()
                    if self._paused:
                        self._player.pause(True)
            if not self._active.is_set():
                synthDoneSpeaking.notify(synth=self)
