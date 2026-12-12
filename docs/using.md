# Using the engine

This file explains how to build Clarus, run the `clarus` command-line program, and link a C program against `libclarus.so.1`. The C interface itself is described in [docs/api.md](api.md).

## Building

Clarus builds with a standard C11 toolchain (`gcc` / `cc`, GNU `make`) or inside the Nix development shell (`flake.nix`). From the top of a checkout:

```sh
make                                          # build libclarus.so.1, clarus, and tools into build/release/
make WERROR=1 check                           # build and run all test suites and structural checks
make CONFIG=asan TEST_TIMEOUT=600 WERROR=1 check
make speechd                                  # build the Speech Dispatcher module (build/release/sd_clarus)
make ECI=1                                    # also build the deprecated ECI library (below)
```

Or prefix commands with `nix develop -c` (for example `nix develop -c make WERROR=1 check`).

`CONFIG` selects `release` (default, `-O2`), `debug` (`-O0 -g`), `asan` (AddressSanitizer and UndefinedBehaviorSanitizer), `tsan` (ThreadSanitizer), or `cov` (`--coverage`). Each configuration has its own directory under `build/`. The build discovers source files, language modules, tests, and data files automatically; run `make help` to list all targets and build variables (`LANGS`, `STRICT`, `VARIANT`, `TARGET`, `WERROR`, `ECI`).

The library is `build/<config>/libclarus.so.1` (with a `libclarus.so` symlink for linking). The `clarus` program lives in `build/<config>/` and finds `libclarus.so.1` next to itself through an `$ORIGIN` rpath.

## The clarus command

```sh
clarus [options] [text ...]
```

Text is taken from positional arguments, otherwise from `-f FILE`, otherwise from standard input. It is UTF-8 in every language. Options may stand anywhere among the words, and `--` ends option parsing. The output is written as a standard 16-bit mono PCM WAV file to `-o FILE`, or to standard output when standard output is not a terminal.

| Option | Meaning |
|---|---|
| `-o FILE` | Write the WAV file to `FILE` (`-` for standard output) |
| `-f FILE` | Read input text from `FILE` (`-` for standard input) |
| `-L TAG` | Language, a BCP 47 tag such as `en-US`, `en-GB` or `pt-BR`; `-L list` lists the available languages |
| `-v VOICE` | Voice: a preset `1` to `8`, or a voice's id or name (`-l` lists them) |
| `-s N` | Rate, `0..250` |
| `-p N` | Pitch, `0..100` |
| `-P N` | Pitch range, `0..100` (`0` is a monotone) |
| `-V N` | Volume, `0..100` |
| `-R HZ` | Sample rate in hertz: `8000`, or `11025` to `48000` (default `11025`) |
| `-W` | Wideband: add the high band at sample rates above `11025` |
| `-C N` | Consonant clarity: `0` normal (default), `1` crisp consonants (no `?N` glottalization, cross-word flapping, or weak `/h/`-drop), `2` full clarity (also disables word-internal flapping for fast speech) |
| `-A` | Obey backquote annotations in the text |
| `-S` | The text is an SSML 1.1 document |
| `-e FILE` | Also write the events (marks, phonemes, sounds, the end), one a line |
| `-t` | Print the phonetic transcription instead of speaking |
| `-l` | Print the voices of the selected language |
| `-h`, `--help` | Print usage help |
| `--version` | Print the library's version |

Native synthesis runs at `8000` or `11025` Hz. Higher output rates are produced by rate conversion (`src/resample/`); with `-W` a 22,050 Hz companion synthesiser also makes the band the 11,025 Hz synthesiser does not, up to 10 kHz.

Each line `-e` writes is tab-separated: the sample offset, the kind, then its fields. A `mark` carries its name (or its number), a `phoneme` its symbol and the eight mouth-shape values, a `sound` its name, and the `end` the sample rate.

Examples:

```sh
build/release/clarus -o cat.wav 'The cat sat on the mat.'
echo 'Dr. Smith paid $5.50 on Jan. 3.' | build/release/clarus -v 2 -s 60 -o smith.wav
build/release/clarus -L en-GB -R 44100 -W -o brit.wav 'Good morning.'
build/release/clarus -A -o word.wav '`[.1hE.0lo] there.'
build/release/clarus -S -e marks.txt -o ssml.wav '<speak>Hello <mark name="m1"/>world.</speak>'
build/release/clarus -t 'Read the record.'
```

## The library

`libclarus.so.1` exports the 39 functions of [include/clarus.h](../include/clarus.h) (`src/api/exports.txt`), with versioned symbols (`CLARUS_1`). Link callers with `-lclarus` and provide `-L` plus an rpath or `LD_LIBRARY_PATH`.

A minimal program, [docs/examples/hello.c](examples/hello.c), speaks an SSML sentence with a mark, reports the mark on standard error, and writes raw 16-bit signed PCM samples to standard output. Build and run it from the top of the checkout after `make`:

```sh
cc -Iinclude docs/examples/hello.c -o hello -Lbuild/release -lclarus -Wl,-rpath,"$PWD/build/release"
./hello | play -t raw -r 11025 -e signed -b 16 -c 1 -
```

The usual sequence is `clarus_engine_new` (with a language tag, or `NULL` for the default), `clarus_engine_set_handler`, any `clarus_engine_set_param` / `clarus_engine_set_voice`, then `clarus_engine_speak` for a whole text, or `clarus_engine_push_text` / `clarus_engine_push_mark` and `clarus_engine_finish` for a stream, and finally `clarus_engine_free`. Synthesis runs on the calling thread; the handler receives `CLARUS_EVENT_AUDIO` as samples are ready, and marks, phonemes, sounds and the end as they are reached. See [docs/api.md](api.md) for the whole interface and a table for moving from ECI.

## Annotations

Text may carry backquote annotations that control pronunciation (`` `[.1hE.0lo] ``), pauses (`` `p300 ``), and changes of voice, pitch, speed, volume, or language. They are honoured when the text is given with `CLARUS_INPUT_ANNOTATIONS` (or with `-A` on `clarus`). See [docs/NOTATION.md](NOTATION.md) for pronunciation bracket syntax, and [docs/DESIGN.md](DESIGN.md) (`src/text/annot` and `src/units`) for internal handling.

## The ECI library (deprecated)

`make ECI=1` also builds `libeci.so.1` (with `libeci.so` and `eci.so` symlinks), which exports the 72 symbols of the ECI interface (`src/eci/exports.txt`) declared in [include/eci.h](../include/eci.h), and `clarus-events`, a program that prints ECI callback events and replays session scripts (`clarus-events -h`). It exists so that programs written against ECI keep working while they move to `libclarus`. It is off by default, gets no new features, and will be removed in a future release. Link it with `-leci`; it reads Windows-1252 (Western European languages), UTF-8 (Polish) or the native code set (Chinese, Japanese, Korean), as ECI callers expect.
