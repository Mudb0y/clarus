# Clarus

Clarus is a self-contained, MIT-licensed C11 formant text-to-speech engine. It has a small, modern C API (`include/clarus.h`, `libclarus.so.1`), supports 15 languages, and comes with a command-line tool (`clarus`), a Speech Dispatcher output module (`sd_clarus`), and an NVDA add-on for 32-bit, 64-bit and ARM64 Windows.

## Overview

- **Self-contained C11 runtime.** Written in C11 (`libc`, `libm`, and POSIX threads on Linux; Win32 threads/synchronization in `port/win32/` for Windows cross-builds: x86, x64 and ARM64). Language lexicons, rules, inventories, and acoustic models are compiled into embedded C data packs at build time by the host compiler `clarus-datac`, so the library opens no external data files at run time and requires no Python runtime.
- **A modern C API (`include/clarus.h`).** UTF-8 in and out for every language, BCP 47 language tags, synchronous push-based synthesis with audio, marks (sample-exact), phonemes and mouth shapes delivered to a handler on the caller's thread, streaming input, SSML, user dictionaries, a thread-safe cancel, explicit status codes, and versioned symbols. `libclarus.so.1` exports 39 functions. See [docs/api.md](docs/api.md).
- **Legacy ECI interface (deprecated, opt-in).** `make ECI=1` also builds `libeci.so.1` (`include/eci.h`, the 72 ECI entry points) for programs written against ECI. It produces bit-identical audio to the new API and will be removed in a future release.
- **Deterministic fixed-point synthesis.** All acoustic track generation (`src/seam/`), frame generation, and cascade/parallel formant synthesis (`src/synth/`) run in integer arithmetic with bounded per-utterance arena memory. Native synthesis runs at 8,000 Hz or 11,025 Hz; higher output rates (`11026`–`48000` Hz) are produced by a deterministic fixed-point Kaiser-windowed sinc resampler (`src/resample/`), optionally with a wideband companion synthesiser for the band the 11,025 Hz synthesiser does not make.
- **15 supported languages.** Registered in `Makefile` (`LANG_ORDER`) and compiled into the library by default (API tag, then the build's compact tag):
  - **US English** (`en-US`, `enus`)
  - **British English** (`en-GB`, `engb`)
  - **German** (`de-DE`, `dede`)
  - **Castilian Spanish** (`es-ES`, `eses`)
  - **Mexican Spanish** (`es-MX`, `esus`)
  - **French** (`fr-FR`, `frfr`)
  - **Canadian French** (`fr-CA`, `frca`)
  - **Italian** (`it-IT`, `itit`)
  - **Polish** (`pl-PL`, `plpl`)
  - **Japanese** (`ja-JP`, `jajp`)
  - **Finnish** (`fi-FI`, `fifi`)
  - **Brazilian Portuguese** (`pt-BR`, `ptbr`)
  - **Korean** (`ko-KR`, `kokr`)
  - **Mandarin Chinese** (`zh-CN`, `zhcn`)
  - **Taiwanese Mandarin** (`zh-TW`, `zhtw`)

## Nightly Builds

Every night that `main` has changed, [the nightly workflow](.github/workflows/nightly.yml) builds every package, runs every test, and publishes the packages as the [`nightly` prerelease](https://github.com/Mudb0y/clarus/releases/tag/nightly). The files keep their names from one night to the next, so these links always give the newest:

- **NVDA add-on:** [clarus-nightly.nvda-addon](https://github.com/Mudb0y/clarus/releases/download/nightly/clarus-nightly.nvda-addon), for 32-bit, 64-bit and ARM64 Windows.
- **Windows:** [x64](https://github.com/Mudb0y/clarus/releases/download/nightly/clarus-nightly-windows-x64.zip), [x86](https://github.com/Mudb0y/clarus/releases/download/nightly/clarus-nightly-windows-x86.zip), [ARM64](https://github.com/Mudb0y/clarus/releases/download/nightly/clarus-nightly-windows-arm64.zip). Each holds `clarus.dll` with its header and import library, and `clarus.exe`.
- **Linux:** [x86-64](https://github.com/Mudb0y/clarus/releases/download/nightly/clarus-nightly-linux-x86_64.tar.gz), [ARM64](https://github.com/Mudb0y/clarus/releases/download/nightly/clarus-nightly-linux-aarch64.tar.gz), for glibc 2.28 or later. Each holds `libclarus.so.1` with its header and a pkg-config file, `clarus`, and the Speech Dispatcher module `sd_clarus` (Speech Dispatcher 0.12 or later). `sudo clarus/install.sh` installs it all; see [packaging/LINUX.md](packaging/LINUX.md).
- **Checksums:** [SHA256SUMS](https://github.com/Mudb0y/clarus/releases/download/nightly/SHA256SUMS).

A nightly's version is the library's with the date of its commit as a fourth number, such as `1.0.0.20261212`, so NVDA counts it as newer than release 1.0.0 and older than 1.0.1. A nightly is published only when every test passes, but nobody has tried it by hand. [packaging/README](packaging/README) says how to build the same packages yourself.

## Building and Testing

You can build with a standard Linux C11 toolchain (`gcc` / `cc`, GNU Make) or inside the reproducible Nix development shell provided by `flake.nix`.

```sh
# Using the Nix development shell (recommended if Nix is installed):
nix develop -c make
nix develop -c make WERROR=1 check
nix develop -c make CONFIG=asan TEST_TIMEOUT=600 WERROR=1 check

# Or directly on Linux with gcc and GNU Make:
make
make WERROR=1 check
make CONFIG=asan TEST_TIMEOUT=600 WERROR=1 check
```

### Build Targets and Options

Run `make help` to list targets and variables. Key targets:

- **`all` (default):** Builds `libclarus.so.1` (with a `libclarus.so` symlink), the engine core archive `libclarus-core.a`, the CLI (`build/<config>/clarus`), developer tools (`build/<config>/tools/*`), and host tools (`build/<config>/host/clarus-datac`, `gen_pitch`, `gen_synth`, `gen_units`). With `ECI=1` it also builds `libeci.so.1` (with `libeci.so` and `eci.so` symlinks) and the ECI program `build/<config>/clarus-events`.
- **`lib`, `cli`, `tools`:** Build only the shared libraries, CLI programs, or host/developer tools.
- **`speechd`:** Builds the Speech Dispatcher module (`build/<config>/sd_clarus`) via `speechd/build.sh` when `speech-dispatcher` development files are available via `pkg-config`.
- **`check`:** Builds and runs all unit tests (`tests/unit/`), public API tests (`tests/api/`), CLI tests (`tests/cli/`), self-hash session checks (`tests/selfhash/`), vector tests (`tests/vectors/`), Speech Dispatcher protocol tests (`tests/speechd/`, skipped if `speech-dispatcher` dev headers/libs are absent), the NVDA driver test (`tests/nvda/`, against the Linux library), and static architecture checks (`tools/dev/check-api-exports.sh`, `check-layers.sh`, `check-lexline.sh`). With `ECI=1` it also runs the ECI tests (`tests/eci/`) and their checks.
- **`clean`:** Removes `build/`.

Key `make` variables:

- **`CONFIG`:** `release` (default, `-O2`), `debug` (`-O0 -g`), `asan` (AddressSanitizer + UndefinedBehaviorSanitizer with `-fno-sanitize-recover=undefined`), `tsan` (ThreadSanitizer), or `cov` (`--coverage`). Output goes to `build/<CONFIG>/`.
- **`WERROR=1`:** Turns all compiler warnings into errors (`-Werror`).
- **`ECI=1`:** Also builds the deprecated ECI library (`libeci.so.1`), its programs and its tests.
- **`LANGS="..."`:** Space-separated subset of language tags (first is the default language). Defaults to every language in `LANG_ORDER` that has `lang/<tag>/module.mk`.
- **`STRICT=1`:** Fails `make check` if any test exits with skip status `77`.
- **`TEST_TIMEOUT=N`:** Per-test timeout in seconds for `tests/run.sh` (default `120`; `600` is recommended under `CONFIG=asan`).
- **`TARGET=mingw64` / `TARGET=mingw32` / `TARGET=mingwarm64`:** Cross-builds Windows `clarus.dll`, `libclarus.dll.a` and `clarus.exe` for x64, x86 or ARM64 (and with `ECI=1`, on x86 and x64, `eci.dll`, `libeci.dll.a` and `eci.ini`) inside `nix develop .#windows`; see [packaging/WINDOWS.md](packaging/WINDOWS.md).
- **`nvda-addon`, `check-nvda`, `check-arm64`:** In `nix develop .#windows`: the NVDA add-on with all three Windows libraries, its driver run under Wine in Windows Python, and the ARM64 code checked under qemu; see [docs/nvda.md](docs/nvda.md).
- **`dist-linux`, `check-linux-dist`:** In `nix develop .#windows`: Linux packages for x86-64 and ARM64 that run on any distribution with glibc 2.28 or later (the library, `clarus`, the Speech Dispatcher module and an installer), built by `zig cc`, and their programs and module run through a standard glibc loader (ARM64 under qemu); see [packaging/LINUX.md](packaging/LINUX.md).

## Command-Line Tools and C API

Speak text to a WAV file with `clarus`:

```sh
build/release/clarus -o hello.wav 'The cat sat on the mat.'
build/release/clarus -L list
build/release/clarus -L en-GB -v adult-female-1 -s 60 -o british.wav 'Good morning.'
build/release/clarus -A -o pron.wav '`[.1hE.0lo] there.'
build/release/clarus -S -e - -o /dev/null '<speak>Hello <mark name="here"/>world.</speak>'
build/release/clarus -t 'The cat sat on the mat.'
```

`-e FILE` writes the events (marks, phonemes with mouth shapes, sound cues, the end) one a line, and `-t` prints the phonetic transcription instead of speaking.

A minimal C program:

```c
#include "clarus.h"

clarus_engine *e;
clarus_engine_new("en-US", &e);
clarus_engine_set_handler(e, on_event, user);   /* audio, marks, phonemes, the end */
clarus_engine_speak(e, "Hello, world.", CLARUS_NUL_TERMINATED, 0);
clarus_engine_free(e);
```

See [docs/api.md](docs/api.md) for the API, [docs/using.md](docs/using.md) for the CLI, and [docs/examples/hello.c](docs/examples/hello.c) for a complete program.

## Speech Dispatcher Setup

`sd_clarus` connects Clarus to Speech Dispatcher (`speech-dispatcher`) so Linux screen readers such as Orca, Emacspeak, BRLTTY, or speakup can use it:

```sh
make
make speechd
```

Place `build/release/sd_clarus` and `build/release/libclarus.so.1` together in your Speech Dispatcher modules directory (for example `~/.local/libexec/speech-dispatcher-modules/`), create an `clarus.conf` in your Speech Dispatcher `modules/` directory, and enable it in `speechd.conf`:

```text
AddModule "clarus" "sd_clarus" "clarus.conf"
DefaultModule clarus
```

See [docs/speech-dispatcher.md](docs/speech-dispatcher.md) for configuration settings (`SampleRate`, `SpeedMax`, `Wideband`, `Clarity`), voice mapping, and protocol testing.

## NVDA Add-on

The NVDA add-on makes Clarus a speech synthesizer for the NVDA screen reader on Windows. It carries `clarus.dll` for 32-bit, 64-bit and ARM64 Windows and loads the one that matches the NVDA running it:

```sh
nix develop .#windows -c make nvda-addon     # build/release-nvda/clarus-1.0.0.nvda-addon
nix develop .#windows -c make check-nvda     # its driver under Wine, in 32-bit and 64-bit Windows Python
```

Open the `.nvda-addon` file on Windows to install it, then choose Clarus in NVDA's speech settings. See [docs/nvda.md](docs/nvda.md).

## Repository Layout

- **`include/`:** The public C header (`clarus.h`) and the deprecated ECI header (`eci.h`).
- **`src/`:** Engine core modules (`base`, `seam`, `synth`, `resample`, `pack`, `units`, `utt`, `lang`, `text`, `model`, `ssml`, `engine`, `levels`), the public API (`api`) and the legacy ECI layer (`eci`).
- **`lang/`:** Per-language text analysis (`lang/<tag>/src/`, shared family code such as `lang/en/src/`), data tables and `.clm` models (`lang/<tag>/data/`), test cases (`lang/<tag>/cases/`), and build metadata (`lang/<tag>/module.mk`).
- **`cli/`:** The command-line tool (`clarus.c`), using only `include/clarus.h`; `cli/eci/` holds the ECI programs (`clarus-events.c`, `claruscommon.h`) built with `ECI=1`.
- **`speechd/`:** Speech Dispatcher output module (`sd_clarus.c`, `build.sh`) and a commented sample of its settings (`clarus.conf`).
- **`nvda/`:** The NVDA add-on: its synthesizer driver (`addon/synthDrivers/clarus/`), manifest, `build.sh` and `check-wine.sh`.
- **`port/`:** Platform backends and Windows support (`port/win32/`).
- **`packaging/`:** Binary packages (`win-dist.sh`, `linux-dist.sh`, `notices.sh`), the nightly release's script (`nightly.sh`), and their documentation (`README`, `WINDOWS.md`, `LINUX.md`).
- **`.github/workflows/`:** The nightly build and release (`nightly.yml`).
- **`tools/`:** Host data compiler (`tools/datac/`, `clarus-datac`), build-time table generators (`tools/gen/`), and developer/check utilities (`tools/dev/`).
- **`tests/`:** Unit tests (`tests/unit/`), public API tests (`tests/api/`), ECI tests (`tests/eci/`, `ECI=1`), CLI tests (`tests/cli/`), Speech Dispatcher tests (`tests/speechd/`), NVDA driver tests (`tests/nvda/`), session corpus and self-hash regression checks (`tests/corpus/`, `tests/selfhash/`), and format/invariant test vectors (`tests/vectors/`).
- **`mk/`:** Architecture layer rules (`layers.txt`) and cross-compilation target definitions (`target-mingw*.mk`: x86, x64, ARM64).
- **`docs/`:** Technical documentation (`api.md`, `DESIGN.md`, `FORMATS.md`, `LEVELS.md`, `NOTATION.md`, `using.md`, `speech-dispatcher.md`, `nvda.md`, `examples/hello.c`).
- **`notices/`:** Open-data license notices (`notices/*.txt`), accepted license list (`notices/LICENCES`), and bibliographic citations (`notices/cite/*.txt`).
- **`LICENSE`, `NOTICE`, `Makefile`, `flake.nix`:** Project license, third-party notice summary, top-level build definition, and Nix flake.

## Documentation

- [docs/api.md](docs/api.md) — The C API: engines, languages and voices, parameters, speaking and streaming, events, cancelling, dictionaries, and moving from ECI.
- [docs/using.md](docs/using.md) — Building, `clarus` CLI options, and annotations.
- [docs/speech-dispatcher.md](docs/speech-dispatcher.md) — Building, installing, and configuring `sd_clarus`.
- [docs/nvda.md](docs/nvda.md) — The NVDA add-on: building, installing, settings, and how it is tested.
- [docs/DESIGN.md](docs/DESIGN.md) — Engine architecture, 8-level pipeline, DAG layering, fixed-point DSP, and threading model.
- [docs/FORMATS.md](docs/FORMATS.md) — Data headers, binary pack container, `.clm` model format, and `clarus-datac`.
- [docs/LEVELS.md](docs/LEVELS.md) — Internal representation levels (`L0`–`L7`, `LE`) and text serialization formats.
- [docs/NOTATION.md](docs/NOTATION.md) — Pronunciation annotation and report syntax.
- [packaging/WINDOWS.md](packaging/WINDOWS.md) — Windows cross-compilation (`clarus.dll` and `clarus.exe`, x86, x64 and ARM64).
- [packaging/LINUX.md](packaging/LINUX.md) — The Linux packages (x86-64 and ARM64, glibc 2.28 or later), their installer and the Speech Dispatcher module.
- [packaging/README](packaging/README) — The packages, the notices they carry, and the nightly release.

## Licence and Trademarks

Clarus is licensed under the MIT licence; see [LICENSE](LICENSE). Third-party open data notices and published literature citations are documented in [NOTICE](NOTICE) and under [notices/](notices/README).

IBM, ViaVoice and Embedded ViaVoice are trademarks of International Business Machines Corporation. Eloquence is a trademark of its respective owner. This project is not affiliated with, endorsed by or supported by any of them.
