#!/usr/bin/env python3
"""Replay the inputs in lang/*/cases through two native Clarus libraries.

    python3 -B tools/dev/compare_cases.py work/baseline zig-out
    python3 -B tools/dev/compare_cases.py work/baseline zig-out --mode marked --language ja-JP

Pass Linux installation prefixes or paths to native shared libraries.
This compares public events, including sample blocks, with a known build.
The unit tests separately check the linguistic expectations in each row.
"""

import argparse
import ctypes as c
from dataclasses import dataclass
from pathlib import Path
import re

from compare_speech import SAMPLES
from compare_stages import language_code


ROOT = Path(__file__).resolve().parents[2]
ENCODINGS = {"jajp": "cp932", "kokr": "cp949", "zhcn": "gbk", "zhtw": "cp950"}

# Parameter IDs and event layout from include/clarus.h. The public default
# format is native int16. Only copy the fields defined for each kind.
SETTINGS = {"text-mode": 16, "number-mode": 17, "abbreviations": 18, "builtin-dict": 19, "clarity": 20}
RATE, PHONEME_EVENTS, SAMPLE_RATE, WIDEBAND = 6, 21, 32, 34
AUDIO, MARK, PHONEME, SOUND, END = range(1, 6)


@dataclass(frozen=True)
class Case:
    source: str
    text: bytes
    settings: tuple
    annotations: int


def polish_charset():
    table = (ROOT / "lang/plpl/data/charset.tsv").read_text(encoding="utf-8")
    return {int(code, 16): chr(int(scalar, 16))
            for code, scalar in re.findall(r"^(0x[0-9A-Fa-f]+)\tU\+([0-9A-Fa-f]+)\t", table, re.M)}


def read_cases(path, code, polish):
    settings = {}
    annotations = 0
    for line, row in enumerate(path.read_bytes().splitlines(), 1):
        if not row or row.startswith(b"#"):
            continue
        source = f"{code}/{path.name}:{line}"
        if row.startswith(b"!"):
            match = re.fullmatch(rb"!set ([a-z-]+)=([0-9]+)", row)
            if not match:
                raise ValueError(f"{source} has an invalid setting")
            key, value = match[1].decode("ascii"), int(match[2])
            if key == "annotations" and value in (0, 1):
                annotations = value
            elif key in SETTINGS:
                settings[SETTINGS[key]] = value
            else:
                raise ValueError(f"{source} has an unsupported setting {row!r}")
            continue
        fields = row.split(b"\t", 2)
        if len(fields) != 3:
            raise ValueError(f"{source} needs an input, expectation and source")
        raw = re.sub(rb"\\x([0-9A-Fa-f]{2})", lambda m: bytes([int(m[1], 16)]), fields[0])
        try:
            if code == "plpl":
                text = "".join(polish[byte] for byte in raw)
            else:
                text = raw.decode(ENCODINGS.get(code, "cp1252"))
        except (KeyError, UnicodeError) as exc:
            raise ValueError(f"{source} cannot decode {raw!r}") from exc
        yield Case(source, text.encode("utf-8"), tuple(settings.items()), annotations)


def cases(tag):
    code = language_code(tag)
    polish = polish_charset() if code == "plpl" else None
    for path in sorted((ROOT / "lang" / code / "cases").glob("*.tsv")):
        yield from read_cases(path, code, polish)


class Language(c.Structure):
    _fields_ = [("tag", c.c_char_p), ("name", c.c_char_p), ("native_name", c.c_char_p),
                ("voice_count", c.c_size_t)]


class Event(c.Structure):
    _fields_ = [
        ("type", c.c_int), ("sample_rate", c.c_uint32), ("offset", c.c_uint64),
        ("samples", c.c_void_p), ("sample_count", c.c_size_t),
        ("id", c.c_int32), ("name", c.c_char_p), ("mouth", c.c_uint8 * 8),
    ]


Handler = c.CFUNCTYPE(c.c_int, c.c_void_p, c.POINTER(Event))


def snapshot(event):
    if event.type == AUDIO:
        if event.sample_count and not event.samples:
            raise ValueError("audio event with no sample data")
        payload = c.string_at(event.samples, 2 * event.sample_count)
    elif event.type == MARK:
        payload = (event.id, event.name)
    elif event.type == PHONEME:
        payload = (event.name, bytes(event.mouth))
    elif event.type == SOUND:
        payload = event.name
    elif event.type == END:
        payload = None
    else:
        raise ValueError(f"unknown event {event.type}")
    return event.type, event.sample_rate, event.offset, payload


def library(path):
    if path.is_dir():
        path = path / "lib/libclarus.so"
    lib = c.CDLL(str(path.resolve()))
    ptr, text, size, number = c.c_void_p, c.c_char_p, c.c_size_t, c.c_int
    lib.clarus_engine_new.argtypes = [text, c.POINTER(ptr)]
    lib.clarus_engine_free.argtypes = [ptr]
    lib.clarus_engine_free.restype = None
    lib.clarus_engine_set_handler.argtypes = [ptr, Handler, ptr]
    lib.clarus_engine_set_param.argtypes = [ptr, number, c.c_int32]
    lib.clarus_engine_language.argtypes = [ptr]
    lib.clarus_engine_language.restype = c.POINTER(Language)
    lib.clarus_language_count.argtypes = []
    lib.clarus_language_count.restype = size
    lib.clarus_language_get.argtypes = [size]
    lib.clarus_language_get.restype = c.POINTER(Language)
    lib.clarus_language_voice.argtypes = [c.POINTER(Language), size]
    lib.clarus_language_voice.restype = ptr
    lib.clarus_engine_set_voice.argtypes = [ptr, ptr]
    lib.clarus_engine_push_text.argtypes = [ptr, text, size, c.c_uint]
    lib.clarus_engine_push_mark.argtypes = [ptr, c.c_int32]
    lib.clarus_engine_finish.argtypes = [ptr]
    lib.clarus_engine_speak.argtypes = [ptr, text, size, c.c_uint]
    return lib


def render(lib, tag, case, index, mode):
    events = []
    errors = []

    @Handler
    def capture(_, pointer):
        try:
            events.append(snapshot(pointer.contents))
            return 0
        except Exception as exc:
            # Exceptions must not escape a ctypes callback.
            errors.append(exc)
            return 1

    def check(function, *args):
        status = function(*args)
        if errors:
            raise errors[0]
        if status:
            raise ValueError(f"{case.source} {lib._name} {function.__name__} returned {status}")

    engine = c.c_void_p()
    check(lib.clarus_engine_new, tag.encode("ascii"), c.byref(engine))
    try:
        language = lib.clarus_engine_language(engine)
        if not language or language.contents.tag != tag.encode("ascii"):
            raise ValueError(f"{lib._name} does not provide {tag}")
        check(lib.clarus_engine_set_handler, engine, capture, None)
        check(lib.clarus_engine_set_param, engine, PHONEME_EVENTS, 1)
        if mode != "normal":
            voice = lib.clarus_language_voice(language, index % 8)
            check(lib.clarus_engine_set_voice, engine, voice)
            rate = (8000, 11025, 22050, 44100, 48000)[index % 5]
            check(lib.clarus_engine_set_param, engine, SAMPLE_RATE, rate)
            check(lib.clarus_engine_set_param, engine, RATE, (37 * index) % 251)
            check(lib.clarus_engine_set_param, engine, WIDEBAND, (index // 8) % 2)
        for key, value in case.settings:
            check(lib.clarus_engine_set_param, engine, key, value)
        data = case.text
        if mode == "marked":
            # Never split a UTF-8 character. Marks may land inside a word.
            cut = len(data) // 2
            while cut and data[cut] & 0xC0 == 0x80:
                cut -= 1
            check(lib.clarus_engine_push_text, engine, data[:cut], cut, case.annotations)
            check(lib.clarus_engine_push_mark, engine, index + 1)
            check(lib.clarus_engine_push_text, engine, data[cut:], len(data) - cut, case.annotations)
            check(lib.clarus_engine_finish, engine)
        else:
            check(lib.clarus_engine_speak, engine, data, len(data), case.annotations)
    finally:
        lib.clarus_engine_free(engine)
    if not events or events[-1][0] != END or any(e[0] == END for e in events[:-1]):
        raise ValueError(f"{case.source} {lib._name} did not finish with a single end event")
    if mode == "marked":
        marks = [payload[0] for kind, _, _, payload in events if kind == MARK]
        if marks.count(index + 1) != 1:
            raise ValueError(f"{case.source} {lib._name} expected one mark with ID {index + 1}")
    return events


def compare(case, expected, actual):
    if expected != actual:
        index = next((i for i, (a, b) in enumerate(zip(expected, actual)) if a != b),
                     min(len(expected), len(actual)))
        raise ValueError(f"{case.source} event {index + 1} differs for {case.text!r}")
    return sum(len(payload) for kind, _, _, payload in expected if kind == AUDIO)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("--language", action="append", choices=SAMPLES)
    parser.add_argument("--mode", choices=("normal", "varied", "marked"), default="normal",
                        help="vary voice and rate per row, optionally inserting a numbered mark")
    args = parser.parse_args()
    old, new = library(args.reference), library(args.candidate)
    if old._handle == new._handle:
        parser.error("select two different libraries")
    count = audio = events = 0
    for tag in args.language or SAMPLES:
        start = count
        for index, case in enumerate(cases(tag)):
            a = render(old, tag, case, index, args.mode)
            b = render(new, tag, case, index, args.mode)
            audio += compare(case, a, b)
            events += len(a)
            count += 1
        if count == start:
            parser.error(f"no cases for {tag}")
        print(f"{tag} {count - start} matches", flush=True)
    print(f"{count:,} matches, {audio:,} sample bytes and {events:,} events including audio blocks")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError) as error:
        raise SystemExit(f"compare_cases.py: {error}") from None
