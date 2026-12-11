# Using the engine

This file explains how to build Clarus, run the `clarus` and `clarus-events` command-line tools, and link a C program against `libeci.so.1`.

## Building

Clarus builds with a standard C11 toolchain (`gcc` / `cc`, GNU `make`) or inside the Nix development shell (`flake.nix`). From the top of a checkout:

```sh
make                                          # build libeci.so.1, clarus, clarus-events, and tools into build/release/
make WERROR=1 check                           # build and run all test suites and structural checks
make CONFIG=asan TEST_TIMEOUT=600 WERROR=1 check
make speechd                                  # build the Speech Dispatcher module (build/release/sd_clarus)
```

Or prefix commands with `nix develop -c` (for example `nix develop -c make WERROR=1 check`).

`CONFIG` selects `release` (default, `-O2`), `debug` (`-O0 -g`), `asan` (AddressSanitizer and UndefinedBehaviorSanitizer), `tsan` (ThreadSanitizer), or `cov` (`--coverage`). Each configuration has its own directory under `build/`. The build discovers source files, language modules, tests, and data files automatically; run `make help` to list all targets and build variables (`LANGS`, `STRICT`, `VARIANT`, `TARGET`, `WERROR`).

The library artifacts are `build/<config>/libeci.so.1` (with `libeci.so` and `eci.so` symlinks) and `build/<config>/libclarus.a`. The CLI binaries `clarus` and `clarus-events` live in `build/<config>/` and locate `libeci.so.1` next to themselves via `$ORIGIN` rpath.

## The clarus command

```sh
clarus [options] [text ...]
```

Text is taken from positional arguments, otherwise from `-f FILE`, otherwise from standard input. Options may stand anywhere among the words, and `--` ends option parsing. The output is written as a standard 16-bit mono PCM WAV file to `-o FILE`, or to standard output when standard output is not a terminal.

| Option | Meaning |
|---|---|
| `-o FILE` | Write the WAV file to `FILE` (`-` for standard output) |
| `-f FILE` | Read input text from `FILE` (`-` for standard input) |
| `-v N` | Select preset voice, `1` to `8` |
| `-s N` | Speed (`0..250`, or words per minute with `-r`) |
| `-p N` | Pitch baseline (`0..100`, or Hz with `-r`) |
| `-P N` | Pitch fluctuation (`0..100`) |
| `-V N` | Volume (`0..100`, or `1..65535` with `-r`) |
| `-R N` | Sample rate: code `0` to `6`, or rate in Hz |
| `-C N` | Consonant clarity (`eciClarity`): `0` normal (default), `1` crisp consonants (no `?N` glottalization, cross-word flapping, or weak `/h/`-drop), `2` full clarity (also disables word-internal flapping for fast speech) |
| `-A` | Obey backquote annotations in the text |
| `-r` | Interpret speed, pitch, and volume in real-world units |
| `-L ID` | Language by tag (e.g. `enus`, `engb`) or dialect ID; `-L list` lists available languages |
| `-l` | Print the 8 preset voices of the selected language |
| `-h` | Print usage help |

Sample-rate codes `0` through `6` correspond to `8000`, `11025`, `22050`, `16000`, `32000`, `44100`, and `48000` Hz; an explicit rate of `8000` or `11025`..`48000` Hz is also accepted. Native synthesis runs at `8000` or `11025` Hz, and higher output rates are produced by narrowband rate conversion (`src/resample/`). Note that `eciWideband` (parameter `32`) is currently unimplemented and returns `CLARUS_E_NOSYS` at raised rates.

Examples:

```sh
build/release/clarus -o cat.wav 'The cat sat on the mat.'
echo 'Dr. Smith paid $5.50 on Jan. 3.' | build/release/clarus -v 2 -s 60 -o smith.wav
build/release/clarus -L engb -R 44100 -o brit.wav 'Good morning.'
build/release/clarus -A -o word.wav '`[.1hE.0lo] there.'
```

A second CLI utility, `clarus-events`, prints callback events (phoneme mouth records, index marks, string/audio marks, optional `-G` phoneme reports, and optional `--waveform` buffer counts) one per line, and can replay session scripts (`--session FILE`). Run `build/release/clarus-events -h` for its options.

Both `clarus` and `clarus-events` accept UTF-8 input on the command line and convert well-formed UTF-8 to Windows-1252 on the caller side for languages that read single-byte Western European encodings (`enus`, `engb`, `dede`, `eses`, `esus`, `frfr`, `frca`, `itit`, `fifi`, `ptbr`); Polish (`plpl`) reads UTF-8 directly, and CJK languages (`jajp`, `kokr`, `zhcn`, `zhtw`) pass caller bytes directly to their language module.

## The library

`libeci.so.1` exports the 72 symbols of the ECI interface (`src/eci/exports.txt`), declared in [include/eci.h](../include/eci.h). Link callers with `-leci` and provide `-L` plus an rpath or `LD_LIBRARY_PATH`.

A minimal program, [docs/examples/hello.c](examples/hello.c), speaks a sentence and writes raw 16-bit signed PCM samples to standard output:

```c
/* hello.c: speak a sentence through the ECI library and write raw samples. */
#include <stdio.h>
#include "eci.h"

static ECICallbackReturn on_message(ECIHand engine, ECIMessage message, long param, void *data)
{
    (void)engine;
    if (message == eciWaveformBuffer && param > 0) {
        /* the buffer given to eciSetOutputBuffer holds `param` 16-bit samples */
        fwrite(((short **)data)[0], sizeof(short), (size_t)param, stdout);
    }
    return eciDataProcessed;
}

int main(void)
{
    static short buffer[2048];
    short *bufp = buffer;
    ECIHand h = eciNew();
    if (h == NULL_ECI_HAND) { fputs("the engine cannot be created\n", stderr); return 1; }
    eciRegisterCallback(h, on_message, &bufp);
    eciSetOutputBuffer(h, 2048, buffer);
    eciAddText(h, "The cat sat on the mat.");
    eciSynthesize(h);
    eciSynchronize(h);
    eciDelete(h);
    return 0;
}
```

Build and run it from the top of the checkout after `make`:

```sh
gcc -Iinclude docs/examples/hello.c -o hello -Lbuild/release -leci -Wl,-rpath,$PWD/build/release
./hello | play -t raw -r 11025 -e signed -b 16 -c 1 -
```

The default sample rate is `11025` Hz. The standard call sequence is `eciNew` (or `eciNewEx`), `eciRegisterCallback`, `eciSetOutputBuffer`, `eciAddText` / `eciInsertIndex`, `eciSynthesize`, `eciSynchronize`, and `eciDelete`. The callback receives `eciWaveformBuffer` whenever samples are ready, as well as `eciIndexReply`, `eciPhonemeIndexReply`, `eciStringIndexReply`, and `eciAudioIndexReply` events as enabled.

## Annotations

Text may carry backquote annotations that control pronunciation (`` `[.1hE.0lo] ``), pauses (`` `p300 ``), and changes of voice, pitch, speed, volume, or language. They are honoured when `eciInputType` is set to `1` (or with `-A` on `clarus` / `clarus-events`). See [include/eci.h](../include/eci.h) for ECI parameter constants, [docs/NOTATION.md](NOTATION.md) for pronunciation bracket syntax, and [docs/DESIGN.md](DESIGN.md) (`src/text/annot` and `src/units`) for internal handling.
