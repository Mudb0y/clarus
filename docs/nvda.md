# The NVDA add-on

`nvda/` is an add-on for the NVDA screen reader on Windows that makes Clarus one of its speech synthesizers. It is a Python synthesizer driver (`nvda/addon/synthDrivers/clarus/`) over the C API of `include/clarus.h`, and it carries `clarus.dll` for each kind of Windows.

## Building

From the top of a checkout, on any system Zig runs on:

```sh
zig build nvda-addon       # zig-out/nvda/clarus-1.0.0.nvda-addon
zig build test-nvda        # the add-on's driver, in 32-bit and in 64-bit Windows Python (on Windows)
```

`nvda-addon` builds `clarus.dll` for each of the three Windows architectures (`ReleaseSmall`, whatever `-Doptimize` says) and `tools/dist` puts them together with the driver. The add-on's version is the library's (`CLARUS_VERSION_*` in `include/clarus.h`) unless `-Dnvda-addon-version=` says otherwise; NVDA wants numbers and dots.

The package is a zip with `manifest.ini` at its top:

```
manifest.ini                      name clarus, version, NVDA 2024.1 to 2027.1
doc/en/readme.html                what NVDA's add-on store shows as help
synthDrivers/clarus/__init__.py   the driver
synthDrivers/clarus/_clarus.py    the ctypes binding of clarus.h
synthDrivers/clarus/x86/clarus.dll
synthDrivers/clarus/x64/clarus.dll
synthDrivers/clarus/arm64/clarus.dll
LICENSE, NOTICE, notices/         the licences of the engine and of the data its languages are made from
```

## Installing

Copy the `.nvda-addon` file to Windows and open it: NVDA asks whether to install it and then to restart. Then choose Clarus in NVDA's speech settings (NVDA+Control+S selects the synthesizer).

## Which library

A DLL loads only into a process of its own architecture, so the driver looks at the Python that runs it (`_clarus.architecture()`), not at the machine:

| NVDA | Its Python | The library |
|---|---|---|
| 2024.1 to 2025.x | 32-bit | `x86/clarus.dll` |
| 2026.1 and later | 64-bit | `x64/clarus.dll`, also when the PC is ARM64 and NVDA runs under x64 emulation |
| built for ARM64 | ARM64 | `arm64/clarus.dll` (then `x64/`, which an ARM64EC process can also load) |

All three libraries are built by Zig (clang with mingw-w64's runtime). They import only `KERNEL32.dll` and the C runtime that comes with Windows (the UCRT's `api-ms-win-crt-*`).

## Settings

| NVDA setting | What it does in Clarus |
|---|---|
| Voice | The language (`en-US`, `de-DE`, ...; 15 of them). NVDA's automatic language switching uses it too. |
| Variant | One of the language's eight voices (`adult-male-1`, `adult-female-1`, `child-1`, ...). Kept when the language changes. |
| Rate | 0 to 100 onto the engine's rate 0 to 100; 50 is about 176 words a minute, the rate most voices are made at. |
| Rate boost | 0 to 100 onto the engine's whole range, 0 to 250: the top is about five times as fast as without. |
| Pitch, Inflection | At 50 the voice's own pitch and pitch range; 0 and 100 are the engine's ends. |
| Volume | 100 is the voice's own level; lower is proportionally quieter. |
| Consonant clarity | Natural; Crisp consonants (no glottal stops, cross-word flaps or dropped h); Full clarity (no flapping at all), for very fast speech. `CLARUS_PARAM_CLARITY`. |
| Wideband audio | The player runs at 22,050 Hz and the engine adds the band above its native 11,025 Hz (`CLARUS_PARAM_WIDEBAND`). |

The driver handles every command NVDA sends a synthesizer: indexes (`clarus_engine_push_mark`), character mode (`CLARUS_TEXT_SPELL`), pitch for capitals, rate and volume changes, language changes (`clarus_engine_set_language`), breaks (a `` `p `` pause annotation), and phonemes (spoken as their text).

When NVDA asks for spelling, the driver uses each language’s letter names. For example, Mexican and Castilian Spanish read an isolated *y* as *i* in ordinary text and *ye* in character mode. British English says *zed* and US English says *zee* in both modes.

## How it works

NVDA calls the driver on its main thread; the engine is used by one worker thread only. `speak()` turns NVDA's speech sequence into a list of steps (text, a mark, a parameter, a language) with the settings of that moment, and queues it. The worker applies the whole voice at the start of every utterance (a pitch raised for a capital in the last one does not carry over), pushes the steps, and finishes. Audio from the engine's handler is collected and handed to NVDA's `nvwave.WavePlayer` in pieces of 50 ms; at each mark the audio before it is fed with the index as its `onDone`, so NVDA hears of the index when that audio has played. When the queue is empty the worker waits for the audio and reports `synthDoneSpeaking`.

`cancel()` is the one call into the engine from NVDA's thread: it empties the queue, calls `clarus_engine_cancel()` (which the library allows from any thread) and stops the player; the handler stops the utterance at its next event. The worker thread has a 2 MiB stack: synthesis needs up to 256 KiB, and Python's frames of the handler run on top of it.

## How it is tested

- `tests/nvda/t_driver.zig`, part of `zig build test`, runs the driver on the build machine with NVDA's modules replaced by `tests/nvda/stub/` (which follow NVDA's own interfaces) and the binding pointed at the build's `libclarus.so.1`, or `clarus.dll` on Windows (where the Python has to be of the library's architecture). It holds the binding's ctypes structures to the sizes and offsets of `clarus.h` (`tests/nvda/layout.c`), and the driver's audio to what `clarus` writes for the same text and voice, sample for sample; it checks that every index comes after exactly the audio before the engine's mark, spelling, prosody commands, language changes, breaks, wideband, and cancelling in the middle of speech.
- `zig build test-nvda` runs the same test on Windows from the built add-on, in each Windows Python that `CLARUS_WINPYTHON32`, `CLARUS_WINPYTHON64` and `CLARUS_WINPYTHONARM64` name (python.org's 3.11 32-bit is as NVDA up to 2025, 3.13 64-bit as NVDA 2026): each Python loads the add-on's own `clarus.dll` for its architecture, and the reference is `clarus.exe` of the same build.
- The ARM64 library is tested natively on ARM64 Windows by `zig build test -Dtarget=aarch64-windows-gnu`, which reads the DLL back (`tools/dev/check-exports.zig`) and holds its audio to the recorded hashes of `tests/selfhash/`, as on every target.

None of this is NVDA itself: before a release, the add-on should be tried in NVDA on Windows (32-bit NVDA 2025.x, 64-bit NVDA 2026.x and later, and an ARM64 PC).
