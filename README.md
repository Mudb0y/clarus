# Clarus

Clarus is a self-contained, MIT-licensed C11 formant text-to-speech engine. It implements an ECI-compatible C programming interface (`include/eci.h`, `libeci.so.1`), supports 15 languages, and includes command-line tools (`clarus`, `clarus-events`) and a Speech Dispatcher output module (`sd_clarus`).

## Overview

- **Self-contained C11 runtime.** Written in C11 (`libc`, `libm`, and POSIX threads on Linux and macOS; Win32 threads/synchronization in `port/win32/` for Windows cross-builds). Language lexicons, rules, inventories, and acoustic models are compiled into embedded C data packs at build time by the host compiler `clarus-datac`, so the library opens no external data files at run time and requires no Python runtime.
- **ECI-compatible API (`include/eci.h`).** `libeci.so.1` exports the 72 symbols listed in `src/eci/exports.txt` and preserves ECI handle, callback, voice, parameter, dictionary, phoneme-report, and SSML filter semantics.
- **Deterministic fixed-point synthesis.** All acoustic track generation (`src/seam/`), frame generation, and cascade/parallel formant synthesis (`src/synth/`) run in integer arithmetic with bounded per-utterance arena memory. Native synthesis runs at 8,000 Hz or 11,025 Hz; higher output rates (`11026`–`48000` Hz, including the standard ECI rate codes for 16,000, 22,050, 32,000, 44,100, and 48,000 Hz) are produced by a deterministic fixed-point Kaiser-windowed sinc resampler (`src/resample/`). The separate `eciWideband` companion voice is currently unimplemented (`CLARUS_E_NOSYS`).
- **15 supported languages.** Registered in `Makefile` (`LANG_ORDER`) and compiled into `libeci` by default:
  - **US English** (`enus`, `0x00010000`)
  - **British English** (`engb`, `0x00010001`)
  - **German** (`dede`, `0x00040000`)
  - **Castilian Spanish** (`eses`, `0x00020000`)
  - **Mexican Spanish** (`esus`, `0x00020001`)
  - **French** (`frfr`, `0x00030000`)
  - **Canadian French** (`frca`, `0x00030001`)
  - **Italian** (`itit`, `0x00050000`)
  - **Polish** (`plpl`, `0x00110000`)
  - **Japanese** (`jajp`, `0x00080000`)
  - **Finnish** (`fifi`, `0x00090000`)
  - **Brazilian Portuguese** (`ptbr`, `0x00070000`)
  - **Korean** (`kokr`, `0x000A0000`)
  - **Mandarin Chinese** (`zhcn`, `0x00060000`)
  - **Taiwanese Mandarin** (`zhtw`, `0x00060001`)

## Building and Testing

You can build with a standard Linux C11 toolchain (`gcc` / `cc`, GNU Make), on macOS with the Xcode command-line tools (Apple clang and the GNU Make 3.81 they ship), or inside the reproducible Nix development shell provided by `flake.nix`.

```sh
# Using the Nix development shell (recommended if Nix is installed):
nix develop -c make
nix develop -c make WERROR=1 check
nix develop -c make CONFIG=asan TEST_TIMEOUT=600 WERROR=1 check

# Or directly on Linux with gcc and GNU Make, or on macOS with the Xcode command-line tools:
make
make WERROR=1 check
make CONFIG=asan TEST_TIMEOUT=600 WERROR=1 check
```

On macOS the library is `libeci.1.dylib` (install name `@rpath/libeci.1.dylib`, with a `libeci.dylib` symlink) instead of `libeci.so.1`; everything else is the same. One ECI behaviour differs: a 64-bit Apple process has no memory below 4 GiB (its `__PAGEZERO` reservation, which the arm64 kernel requires), so the three callback messages whose `int` parameter is an address (`eciPhonemeIndexReply`, `eciStringIndexReply`, `eciAudioIndexReply`) are never sent there. Audio, `eciIndexReply` marks and everything else are bit-identical to Linux. See [docs/using.md](docs/using.md#macos).

### Build Targets and Options

Run `make help` to list targets and variables. Key targets:

- **`all` (default):** Builds `libclarus.a`, `libeci.so.1` (with `libeci.so` and `eci.so` symlinks; `libeci.1.dylib` and `libeci.dylib` on macOS), CLI programs (`build/<config>/clarus`, `build/<config>/clarus-events`), developer tools (`build/<config>/tools/*`), and host tools (`build/<config>/host/clarus-datac`, `gen_pitch`, `gen_synth`, `gen_units`).
- **`lib`, `cli`, `tools`:** Build only the shared library, CLI programs, or host/developer tools.
- **`speechd`:** Builds the Speech Dispatcher module (`build/<config>/sd_clarus`) via `speechd/build.sh` when `speech-dispatcher` development files are available via `pkg-config`.
- **`check`:** Builds and runs all unit tests (`tests/unit/`), public API tests (`tests/api/`), CLI tests (`tests/cli/`), self-hash session checks (`tests/selfhash/`), vector tests (`tests/vectors/`), Speech Dispatcher protocol tests (`tests/speechd/`, skipped if `speech-dispatcher` dev headers/libs are absent), and static architecture checks (`tools/dev/check-exports.sh`, `check-layers.sh`, `check-lexline.sh`).
- **`clean`:** Removes `build/`.

Key `make` variables:

- **`CONFIG`:** `release` (default, `-O2`), `debug` (`-O0 -g`), `asan` (AddressSanitizer + UndefinedBehaviorSanitizer with `-fno-sanitize-recover=undefined`), `tsan` (ThreadSanitizer), or `cov` (`--coverage`). Output goes to `build/<CONFIG>/`.
- **`WERROR=1`:** Turns all compiler warnings into errors (`-Werror`).
- **`LANGS="..."`:** Space-separated subset of language tags (first is the default language). Defaults to every language in `LANG_ORDER` that has `lang/<tag>/module.mk`.
- **`STRICT=1`:** Fails `make check` if any test exits with skip status `77`.
- **`TEST_TIMEOUT=N`:** Per-test timeout in seconds for `tests/run.sh` (default `120`; `600` is recommended under `CONFIG=asan`).
- **`TARGET=mingw64` / `TARGET=mingw32`:** Cross-builds Windows `eci.dll`, `libeci.dll.a`, `eci.ini`, and `clarus.exe` (inside `nix develop .#windows`; see [packaging/WINDOWS.md](packaging/WINDOWS.md)).

## Command-Line Tools and C API

Speak text to a WAV file with `clarus`:

```sh
build/release/clarus -o hello.wav 'The cat sat on the mat.'
build/release/clarus -L list
build/release/clarus -L engb -v 2 -s 60 -o british.wav 'Good morning.'
build/release/clarus -A -o pron.wav '`[.1hE.0lo] there.'
```

Inspect callback events, mouth records, index marks, or phoneme reports (`-G`) with `clarus-events`:

```sh
build/release/clarus-events -A '`i1 Hello world.'
build/release/clarus-events -G 'The cat sat on the mat.'
```

For full CLI options, C API linking instructions, annotation usage, and a minimal C program, see [docs/using.md](docs/using.md) and [docs/examples/hello.c](docs/examples/hello.c).

## Speech Dispatcher Setup

`sd_clarus` connects Clarus to Speech Dispatcher (`speech-dispatcher`) so Linux screen readers such as Orca, Emacspeak, BRLTTY, or speakup can use it:

```sh
make
make speechd
```

Place `build/release/sd_clarus` and `build/release/libeci.so.1` together in your Speech Dispatcher modules directory (for example `~/.local/libexec/speech-dispatcher-modules/`), create an `clarus.conf` in your Speech Dispatcher `modules/` directory, and enable it in `speechd.conf`:

```text
AddModule "clarus" "sd_clarus" "clarus.conf"
DefaultModule clarus
```

See [docs/speech-dispatcher.md](docs/speech-dispatcher.md) for configuration settings (`SampleRate`, `SpeedMax`, `Wideband`), voice mapping, and protocol testing.

## Repository Layout

- **`include/`:** Published ECI-compatible C header (`eci.h`).
- **`src/`:** Engine core modules (`base`, `seam`, `synth`, `resample`, `pack`, `units`, `utt`, `lang`, `text`, `model`, `ssml`, `engine`, `levels`, `eci`).
- **`lang/`:** Per-language text analysis (`lang/<tag>/src/`, shared family code such as `lang/en/src/`), data tables and `.clm` models (`lang/<tag>/data/`), test cases (`lang/<tag>/cases/`), and build metadata (`lang/<tag>/module.mk`).
- **`cli/`:** Command-line tools (`clarus.c`, `clarus-events.c`, `claruscommon.h`) using only `include/eci.h`.
- **`speechd/`:** Speech Dispatcher output module (`sd_clarus.c`, `build.sh`).
- **`port/`:** Platform backends: Windows support (`port/win32/`) and the macOS library's load-time hook (`port/darwin/`).
- **`packaging/`:** Binary distribution helpers (`win-dist.sh`, `WINDOWS.md`, `README`).
- **`tools/`:** Host data compiler (`tools/datac/`, `clarus-datac`), build-time table generators (`tools/gen/`), and developer/check utilities (`tools/dev/`).
- **`tests/`:** Unit tests (`tests/unit/`), ECI API tests (`tests/api/`), CLI tests (`tests/cli/`), Speech Dispatcher tests (`tests/speechd/`), session corpus and self-hash regression checks (`tests/corpus/`, `tests/selfhash/`), and format/invariant test vectors (`tests/vectors/`).
- **`mk/`:** Architecture layer rules (`layers.txt`), cross-compilation target definitions (`target-mingw*.mk`), and the macOS host's link rules (`host-darwin.mk`).
- **`docs/`:** Technical documentation (`DESIGN.md`, `FORMATS.md`, `LEVELS.md`, `NOTATION.md`, `using.md`, `speech-dispatcher.md`, `examples/hello.c`).
- **`notices/`:** Open-data license notices (`notices/*.txt`), accepted license list (`notices/LICENCES`), and bibliographic citations (`notices/cite/*.txt`).
- **`LICENSE`, `NOTICE`, `Makefile`, `flake.nix`:** Project license, third-party notice summary, top-level build definition, and Nix flake.

## Documentation

- [docs/using.md](docs/using.md) — Building, `clarus` CLI options, linking against `libeci`, and annotations.
- [docs/speech-dispatcher.md](docs/speech-dispatcher.md) — Building, installing, and configuring `sd_clarus`.
- [docs/DESIGN.md](docs/DESIGN.md) — Engine architecture, 8-level pipeline, DAG layering, fixed-point DSP, and threading model.
- [docs/FORMATS.md](docs/FORMATS.md) — Data headers, binary pack container, `.clm` model format, and `clarus-datac`.
- [docs/LEVELS.md](docs/LEVELS.md) — Internal representation levels (`L0`–`L7`, `LE`) and text serialization formats.
- [docs/NOTATION.md](docs/NOTATION.md) — Pronunciation annotation and report syntax.
- [packaging/WINDOWS.md](packaging/WINDOWS.md) — Windows cross-compilation (`eci.dll` and `clarus.exe`).

## Licence and Trademarks

Clarus is licensed under the MIT licence; see [LICENSE](LICENSE). Third-party open data notices and published literature citations are documented in [NOTICE](NOTICE) and under [notices/](notices/README).

IBM, ViaVoice and Embedded ViaVoice are trademarks of International Business Machines Corporation. Eloquence is a trademark of its respective owner. This project is not affiliated with, endorsed by or supported by any of them.
