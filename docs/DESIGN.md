# Clarus Architecture and Design

This document describes the internal architecture of Clarus: its module boundaries, representation levels, runtime pipeline, build system, binary pack format, and threading contract.

Where this document and a header disagree on an exact C signature, the header (`include/clarus.h` for the public API, or `src/<module>/*.h` for internal contracts) is authoritative.

---

## 1. Goals and non-goals

### Goals

1. **A small, modern C library.** `libclarus.so.1` (`clarus.dll` on Windows) exports the 39 functions declared in `include/clarus.h`: UTF-8 everywhere, explicit status codes, synchronous push-based synthesis with events delivered on the caller's thread, sample-exact mark offsets, one thread-safe cancel, and versioned symbols. The CLI (`clarus`) and the Speech Dispatcher module (`sd_clarus`) use only this interface. The legacy ECI interface (`include/eci.h`, `libeci.so.1`, 72 entry points) remains as a deprecated opt-in build (`zig build -Deci`) for existing ECI callers; it shares the engine core and produces bit-identical audio.
2. **Modular multi-stage pipeline.** Every representation boundary between input filtering and PCM output is explicitly typed, observable, and injectable through taps and force hooks (`src/engine/trace.h`), allowing stage-by-stage inspection and isolation with developer tools (`clarus-stage`, `clarus-synth`, `clarus-resample`, `clarus-feat`, `clarus-targets`).
3. **Deterministic fixed-point synthesis.** Downstream of parameter target generation, the track store, frame generator, and formant synthesiser run entirely in exact integer arithmetic with no floating-point operations per frame or sample.
4. **Data-driven multilingual support.** One runtime engine serves all 15 supported languages (`enus`, `engb`, `dede`, `eses`, `esus`, `frfr`, `frca`, `itit`, `plpl`, `jajp`, `fifi`, `ptbr`, `kokr`, `zhcn`, `zhtw`). Language-specific code and compiled data live inside `lang/<tag>/` and `lang/<family>/src/`. The optional `lang/plpl/model/` sources compile in the model layer, separately from the reader.
5. **Small, portable C11 runtime.** Pure C11 with standard C/math/threading libraries (`libc`, `libm`, POSIX threads on Unix or Win32 primitives under `port/win32/`). No Python or external scripting runtime is required to build or run the engine.
6. **Library robustness.** Bounded execution on hostile or malformed byte streams (`CLARUS_E_LIMIT` and per-unit error isolation), zero per-frame or per-sample heap allocation, safe concurrent independent instances, and safe host exit or `dlclose` while instances exist.

### Non-goals

- **Audio device playback.** The library delivers PCM sample buffers and callbacks to the caller; audio hardware I/O belongs in callers (`clarus`, Speech Dispatcher, etc.).
- **General runtime rule interpreter.** Language text-analysis logic lives in compiled C functions reading compiled binary data sections (`src/pack/`).
- **Stable private C ABI.** The engine core library (`clarus-core`, never installed) and headers under `src/` are internal to the tree; only the symbols of `include/clarus.h` (and, in a `-Deci` build, `include/eci.h`) form the public ABI.
- **Unimplemented extensions.** External custom voice callbacks are not offered.

---

## 2. The spine: levels and stages

Clarus separates synthesis into an ordered sequence of representation levels (**L0**–**L7** and **LE**), connected by distinct stages (**A**–**I**) plus the synchronous driver schedule. Detailed serialization formats for every level are specified in [LEVELS.md](LEVELS.md).

### 2.1 Levels

| Level | Description | Inspection path | In-memory representation |
|---|---|---|---|
| **L0** (session) | Sequence of API/CLI session steps: language, parameter defaults, voice settings, texts, index marks, and commit boundaries | Session scripts (`tests/corpus/*.cls`), `clarus-stage` options | ECI calls / `clarus_core_put_*` |
| **L1** (items) | Filtered input stream: text runs interleaved with typed control items | SSML output / input trace | `clarus_item` (`src/utt/ctl.h`) |
| **L2** (report) | Utterance pronunciation report: words as phonemes grouped into syllables with stress, word level, and punctuation; also constructible as a pre-realisation unit via `clarus_lv_unit_next` (`src/levels/unit.h`) | `clarus-stage --emit report` / `clarus-events -p` | `clarus_stretch` (`phrase`, `word`, `syl`, `phone`) |
| **L3** (plan) | Realised segment plan per stretch: segments with sound IDs, onset/split provenance (`of`, `onset`), stress, owning syllable/word/phrase metadata, pauses (`pause`, `pause_text`, `pause_ms`), input character offset (`chars`), and resolved working voice numbers | `clarus-stage --emit plan` (symbolic columns) | `clarus_stretch` (`seg`, `brk`, `voice`, `[o]` fields) |
| **L4** (timing) | Realised segment plan augmented with timing: segment `start`, `dur`, `lead`, `fold`, `tail`, `pieces`, boundary nominal pause lengths, and `flush`/`final` request flags | `clarus-stage --emit timing` | `clarus_seg.{start,dur,lead,fold,tail}`, `clarus_break.ms` |
| **L5** (points) | Chronological append log of breakpoint `(time, value, rule)` pairs written to the 28 synthesiser tracks, plus `hold` rows | `clarus-stage --emit points` | `clarus_stretch.log`, `clarus_tracks` |
| **L6** (frames) | Sequence of commands and 62-column integer frames sent to the synthesiser: `# create`, `# configure`, `# open`, `# volume`, frame vectors, `# close` | `clarus-stage --emit frames` | `clarus_fg_event`, `clarus_setup` |
| **L7** (samples) | 32-bit synthesiser PCM stream and final 16-bit PCM output at the configured sample rate | `clarus-synth`, `clarus-resample`, `clarus-stage --emit raw32\|wav` | `clarus_core_event` (samples) |
| **LE** (events) | Delivered callbacks: sample buffers, index/phoneme/string/audio marks at sample offsets, phoneme report strings, completion | `clarus-events`, `clarus-stage --emit events` | `clarus_core_event` (marks / waveform) |

### 2.2 Stages

Each stage maps cleanly from its input level to its output level without reading downstream state:

| Stage | Transition | Responsibility | Implementation | Language data |
|---|---|---|---|---|
| **A** (`input`) | L0 → L1 | Recoding, byte tidying, inline annotation parsing, chunking, stopping on language changes | `src/text/input.c` | Charset tables, script decoding |
| **B** (`text`) | L1 → L2 + L3 words/phrases | Sentence/stretch boundary detection, normalisation, lexicon/LTS/dict lookup, phrasing, accent/code assignment, `chars` accounting | `lang/<tag>/src` on `src/text/front.c` (11 langs) or custom `clarus_lang_ops` (CJK) | Lexicons, LTS, dicts, text tables, `codes*.tsv` |
| **C** (`realise`) | L2 → L3 segments | Phoneme-to-segment expansion (multi-segment affricates/diphthongs, context allophones, `of`, `onset`, `link`) | `src/model/realise.c` | [`realise.rules`](SEGMENTS.md) |
| **D** (`timing`) | L3 → L4 | Lead durations and two-piece lead splits (`fold`), stop release tails (`tail`), boundary nominal pause durations, speed scaling, floors | `src/model/dur.c` | `timing.rules` and [rhythm programs](RHYTHM.md) |
| **E** (`pitch`) | L4 → L5 (F0) | Sparse pitch event selection, time anchors, and F0 target values (including baseline and fluctuation voice effects) | `src/model/pitch.c`, `pitch_law.c` | `pitch.rules` and [pitch programs](ACCENTS.md) |
| **F** (`targets`) | L4 → L5 (27 tracks) + set-up | Time-anchored track trajectories across the remaining 27 formant/amplitude/nasal/tracheal tracks; voice-to-setup and target adaptation | `src/model/targets.c`, `voice.c` | [acoustic programs](ADJUSTMENTS.md), [voice settings](VOICE.md) |
| **G** (`frames`) | L5 + schedule + set-up → L6 | Track interpolation over segments, set-up flush handling, frame grid emission | `src/seam/{track,framegen}.c` | — |
| **H** (`synth`) | L6 → L7 | Fixed-point parallel/cascade formant synthesiser and narrowband Kaiser-sinc sample-rate conversion (> 11,025 Hz) | `src/synth/synth.c`, `src/resample/resample.c` | Generated tables (`tools/gen/`) |
| **I** (`delivery`) | Schedule + L7 → LE | Mark sample offset scheduling (`clarus_marks`), 16-bit packing, callback/report emission | `src/seam/marks.c`, `src/engine/out.c`, `src/eci/` | `mouth.tsv` |
| **Driver** | L3 → execution schedule | Enforces word/syllable traversal order, two-word realisation lookahead, closing pause creation, set-up flushes, voice resolution, carry updates, and mark emission | `src/engine/drive.c` | — |

### 2.3 Design principles

1. **Levels act as stage contracts.** Each stage reads only fields settled in its input level under the driver's schedule at that instant. One exception is Stage E (`pitch`), which maintains a sequence state over previously written F0 events within the stretch (`clarus_pitch_observe`).
2. **Real pipeline instrumentation.** Printing (`clarus_tap`) and stage substitution (`clarus_force`) execute inside the real driver (`src/engine/trace.h`) rather than a parallel code path, preserving identical schedule timing and feature state.
3. **Single feature extractor.** `src/model/feat.c` is the sole place feature vectors (`clarus_feat_vec`) and time anchors (`clarus_feat_anchors`) are computed. Stages query models through named feature schemas (`src/model/feat_schema.c`).
4. **Compiled speech rules.** The host compiler binds sound names and features to each language's inventory. The runtime reads the resulting programs from the pack. [Diagnostic layouts](LAYOUTS.md) preserve entry numbers across the migration.
5. **Exact schedule preservation.** The driver resolves words and segments in fixed incremental order (realising two words ahead, settling durations per syllable including the following lead) so mark offsets and frame horizons remain identical regardless of caller text chunking.
6. **Session-scoped behavior.** Utterance boundaries interact only through explicit carried state: the synthesiser's noise generators (until reconfigure) and the 4-state prosodic `carry` (`clarus_word.carry`), both reset deterministically by defined control calls (`src/engine/engine.h`).

---

## 3. Directory layout

```text
build.zig                   The build (Zig 0.17.1): libraries, programs, tools, languages, tests, packages
build.zig.zon               The package's manifest
LICENSE  NOTICE             MIT license and third-party dataset/literature notices
notices/
  LICENCES                  Closed list of allowed third-party data licenses
  README                    Maintenance rules for third-party notices and citations
  <dataset>.txt             11 carried open-data license notices
  cite/<key>.txt            86 bibliography & standard entries validated by clarus-datac
include/
  clarus.h                  Public C API header (39 exports, libclarus.so.1)
  eci.h                     Legacy ECI header (72 exports, libeci.so.1; `zig build -Deci` only, deprecated)
src/
  base/                     Errors, overflow-safe arithmetic, arena, buffer, threads, low32 allocator
  seam/                     62-column frame layout, 28 tracks, frame generator, mark scheduler
  synth/                    Fixed-point Klatt-style formant synthesiser
  resample/                 Kaiser-sinc rate converter (11026..48000 Hz) and wideband companion
  pack/                     Compiled `.pack` container, section schemas, speech rule interpreters
  units/                    Numeric mappings (Hz, WPM, speed %, sample rate codes)
  utt/                      `clarus_stretch`, typed control items (`clarus_ctl`), structural checker
  lang/                     `clarus_lang` / `clarus_lang_ops`, opened pack view (`clarus_langdata`), registry
  text/                     Stage A input recoding/tidying, annotations, phonetics/reports, dicts,
                            lexicon/LTS runtime, shared alphabetic front end (`front.c`)
  model/                    Feature schema & extractor, stages C–F (`realise`, `dur`, `pitch`,
                            `targets`), voice state (`vstate`), voice adaptation (`voice`)
  ssml/                     Stateless SSML parser (`ssml.c`) calling language IPA hooks
  engine/                   Synchronous engine core, driver schedule, PCM/event output, taps/forces
  levels/                   Plaintext L2–LE serializers/parsers (used by tools and tests)
  api/                      Public API layer (libclarus): engines, events, languages, dictionaries
  eci/                      Legacy ECI layer (`-Deci`): instance threads, queues, parameters, mirrors, dicts
lang/
  <family>/src/             Shared language-family modules (de, en, es, fi, fr, it, ja, ko, pl, pt, zh)
  <tag>/                    Per-dialect module (`module.zon`, `src/`, `data/`, `cases/`) for 15 languages
cli/
  clarus.c                  Command-line tool linked strictly against `include/clarus.h`
  eci/                      ECI programs (`-Deci`): `clarus-events.c`, `claruscommon.h` (session parser,
                            UTF-8 / CP1252 helpers), linked strictly against `include/eci.h`
speechd/
  sd_clarus.c               Speech Dispatcher output module (`sd_clarus`); `clarus.conf`, its settings
nvda/
  addon/                    NVDA add-on: synthesizer driver (`synthDrivers/clarus/`, ctypes over `clarus.h`), docs
  manifest.ini.in           The add-on's manifest (`zig build nvda-addon`: x86, x64, arm64 `clarus.dll`)
tools/
  datac/                    Host data compiler `clarus-datac` (`kind_*.c` modular back ends)
  gen/                      Host build-time table generators (`gen_pitch.c`, `gen_synth.c`, `gen_units.c`)
  dev/                      Developer drivers (`clarus-stage`, `clarus-synth`, `clarus-resample`, `clarus-feat`,
                            `clarus-targets`), structural checks (`check-*.zig`), the include DAG
                            (`layers.txt`), diagnostic entry checks (`layout.py`)
  dist/                     Packaging tool (`dist.zig`): archives, the Linux package's checks, the nightly release
tests/
  unit/                     C unit tests per module (`t_<module>_*.c`)
  api/                      Public API tests linking only `include/clarus.h` and `libclarus.so.1`
  eci/                      Legacy ECI tests linking only `include/eci.h` and `libeci.so.1` (`-Deci`)
  run.zig  harness.zig      The test runner, and what the tests written in Zig share
  cli/  speechd/            CLI and Speech Dispatcher protocol tests
  nvda/                     NVDA driver test (`t_driver.py`) against stand-ins for NVDA's modules (`stub/`)
  corpus/  selfhash/        Session fixtures (`*.cls`) and regression hash suites
  vectors/<module>/         Specification and regression vector files and their tests
port/
  win32/                    Win32 threads, `<4 GiB` allocator, DLL resources, the port's tests
  uefi/                     UEFI firmware: `base/thread.h` with a spin lock, and no threads
packaging/                  The Linux package's installer (`install.zig`) and tests; the packages' docs
.github/workflows/          `nightly.yml`: the nightly build, tests and `nightly` prerelease
docs/                       Architecture, formats, levels, notation, Speech Dispatcher, CLI/API docs
```

Active languages in `lang_order` (`build.zig`, 15 total): `enus`, `engb`, `dede`, `eses`, `esus`, `frfr`, `frca`, `itit`, `plpl`, `jajp`, `fifi`, `ptbr`, `kokr`, `zhcn`, `zhtw`.

---

## 4. Implementation conventions

**Symbol naming.** Internal symbols use `clarus_<module>_<verb>`, types use `clarus_<noun>`, and constants use `CLARUS_<MODULE>_<NAME>`. File-local glue uses `api_` (`src/api`) and `eci_` (`src/eci`). `libclarus.so.1` exports exactly the functions declared `CLARUS_API` in `include/clarus.h` and listed in `src/api/exports.txt`, under the symbol version `CLARUS_1`; everything else is hidden (`-fvisibility=hidden`). `libeci.so.1` exports the 72 symbols of `include/eci.h` listed in `src/eci/exports.txt`. Declarations private to a module live in `<name>_int.h` and are never included across module directories.

**Error handling.** Fallible core functions return `int`: `0` or a non-negative count on success, or a negative `clarus_err` code on failure (`src/base/base.h`). The core never reads or writes `errno`, never uses `setjmp`/`longjmp` or `abort`, and avoids runtime `assert` failures in release builds. A core `CLARUS_E_INTERNAL` abandons the current unit cleanly so the instance can continue speaking subsequent units. Unimplemented features return `CLARUS_E_NOSYS`.

**Bounded execution.** Text processing loops, LTS rule evaluation, SSML element nesting, and dictionary re-expansion enforce explicit step and nesting budgets, returning `CLARUS_E_LIMIT` on exhaustion so untrusted byte strings always terminate.

**Three memory lifetimes.** No heap allocation happens per frame or per sample:

| Lifetime | Objects | Management |
|---|---|---|
| Process | Compiled language packs, generated lookup tables | `const` static arrays (offset-based, zero pointers) |
| Instance | `clarus_engine` (or `ECIHand`) record, `clarus_core`, synthesiser state, tracks, queues, dictionary sets | Allocated on creation / API actions; freed on destroy |
| Unit | Active `clarus_stretch` and working arrays (`phrases`, `words`, `segs`, etc.) | Single `clarus_arena` per engine reset between stretches; bounded by `CLARUS_E_LIMIT` |

**Temporary storage.** Each engine owns a 256 KiB [scratch stack](../src/base/scratch.h)
for large local arrays. Entry points install it for the duration of a call
and restore the previous stack on return. `clarus_core_renew` preserves
the allocation across language changes and resets. The engine frees it
on destruction.

Pitch prediction allocates an accent candidate array only for syllables
in languages with accent rules. It checks which targets fit before
compacting that array in place. If optional accents need the predicted
count, the first attempt leaves the candidates intact. A single ending
template expands from the last rank backwards so it survives until
all ranks have their own copy.

**Point history.** During ordinary playback the driver sends points
directly to the tracks and skips diagnostic entry lookup for pitch heights
and acoustic targets. Installing any tap or force enables the complete
L5 log, including rule numbers, holds and refused points. A segment
observer can read that log even without a point callback.

Strings inside the core are passed as explicit `(pointer, length)` slices; functions below `src/engine/engine.h` never require NUL termination.

**Stack budget.** Everything below `engine.h` fits in a 256 KiB stack: in `libclarus` it runs on the caller's thread (the header asks callers for that much), in the ECI layer on an instance worker thread with a 256 KiB stack (`src/base/thread.h`, scaled up under sanitisers). Functions are enforced to `< 8 KiB` stack frame size via `-Wframe-larger-than=8192` (in `ReleaseFast` and `ReleaseSmall` builds), with `-Wvla` disallowing VLAs and `alloca`, and bounded recursion (`<= 32` depth).

**Exact arithmetic.** Downstream of Stage F and throughout level generation, arithmetic is strictly integer:
- Deliberate 32-bit wrap-around and 16-bit wrapping use `clarus_add32w`, `clarus_mul32w`, and `clarus_wrap16` (`src/base/base.h`) rather than compiler `-fwrapv`, keeping signed overflows observable under UndefinedBehaviorSanitizer (Zig's `Debug` and `ReleaseSafe` builds, or `-Dsanitize=undefined`).
- Truncating signed ratios use 64-bit intermediates via `clarus_muldiv_trunc`.
- Host build-time tools (`tools/gen/`) generate the synthesiser and unit-map tables (`gen_synth.c`, `gen_units.c`, `gen_pitch.c`).
- Runtime Kaiser-sinc resampling (`src/resample/resample.c`) computes window/sinc kernels without `libm`, evaluating fixed-order IEEE-754 double series with `-ffp-contract=off` so kernel integers remain identical across platforms.

**Global state.** `libclarus` has one mutable process-wide object: the table of languages (`src/api/library.c`), filled on first use under a statically initialised lock; a language's pack is opened the first time that language is wanted and stays open. The ECI layer adds two: the atomic default-parameter table (`eciSetDefaultParam`) and the `< 4 GiB` address-slot pool (`src/base/low32.c`). All are statically initialised, so loading either library spawns no threads and takes no dynamic locks. Multi-language engine instances operate independently without cross-instance interference.

**Locale and clock isolation.** The core never calls `setlocale()` or locale-sensitive `ctype.h` functions (using ASCII/table helpers in `src/base/base.h`). Nothing in the engine or in `src/api/` queries wall-clock time; only ECI's delivery pacing (`ECI_REOFFER_MS`) and wait timeouts touch clocks.

**Encoding boundary.** Internally, text bytes use each language's native alphabet (Windows-1252 for Western European languages, custom internal 8-bit encoding for Polish, and raw/native input streams for CJK script modules). All external text entering via `clarus_core_put_text` and strings leaving via reports/marks pass through `src/text/input.c` (`clarus_recode_in`, `clarus_recode_out`). The public API is UTF-8 for every language: it passes `CLARUS_TX_UTF8 | CLARUS_TX_UNICODE`, and the script-converter languages (Japanese, Chinese, Korean) decode UTF-8 directly under the code set `CLARUS_CS_UTF8` (`src/utt/ctl.h`). The ECI layer passes the caller's own bytes and code sets. Caller dictionaries store entries in the caller's encoding (UTF-8 for `clarus_dict`) and recode keys/replacements during lookup.

**Portability.** `#ifdef _WIN32` is confined to `src/base/`, `port/win32/`, `include/clarus.h`, `include/eci.h`, and the CLI's binary-mode standard output. Target platforms are little-endian with 32-bit `int` (enforced by static assertions).

---

## 5. Modules and their contracts

### 5.1 Include layering (`tools/dev/layers.txt`)

`tools/dev/check-layers.zig` verifies at test time that no file includes a module above or outside its allowed dependency set or accesses another module's private `*_int.h` header:

| Layer | Directory | Allowed includes (plus self & C stdlib) |
|---|---|---|
| 0 | `src/base` | `port/win32/clarus_thread_win32.h` |
| 1 | `src/seam`, `src/pack`, `src/units` | `base` |
| 1 | `src/synth` | `base`, `seam` |
| 1 | `src/resample` | `base`, `seam`, `synth` |
| 2 | `src/utt` | `base`, `pack`, `seam` |
| 3 | `src/lang` | `base`, `pack`, `utt` |
| 4 | `src/text` | `base`, `pack`, `units`, `utt`, `lang` |
| 4 | `src/model` | `base`, `pack`, `seam`, `units`, `utt`, `lang` (`feat_schema` uses only `base` and `pack/clm.h` for `clarus-datac`) |
| 4 | `src/ssml` | `base` |
| 5 | `lang/<tag>/src`, `lang/<family>/src` | `base`, `pack`, `units`, `utt`, `lang`, `text`, own dir, and the directories its `module.zon` shares |
| 6 | `src/engine` | `base`, `pack`, `seam`, `synth`, `resample`, `units`, `utt`, `lang`, `text`, `model` |
| 7 | `src/levels` | `base`, `pack`, `seam`, `utt`, `lang`, `text`, `engine` |
| 8 | `src/api` | `include/clarus.h`, `base`, `pack`, `units`, `utt`, `lang`, `text`, `ssml`, `engine` (never `engine/trace.h`) |
| 8 | `src/eci` | `include/eci.h`, `base`, `units`, `utt`, `lang`, `text`, `ssml`, `engine` (never `engine/trace.h`) |
| 9 | `cli`, `tests/api` | `include/clarus.h` and own directory |
| 9 | `cli/eci`, `tests/eci` | `include/eci.h` and own directory |
| — | `tools/dev`, `tests/unit` | All `src/` public headers (module unit tests may include their own `*_int.h`) |

Consequently, `src/synth` and `src/seam` have zero knowledge of phonemes, languages, or API handles; language modules cannot touch synthesis, voice resolution, or engine state; and all threading/API policy stays above `src/engine/engine.h`.

### 5.2 Module responsibilities

| Module | Responsibility | Primary public headers |
|---|---|---|
| `base` | Error codes, overflow-safe arithmetic, arenas, byte buffers, threads/locks, `< 4 GiB` slots, shared reader names and date field order | `base.h`, `arena.h`, `thread.h`, `low32.h`, `sayas.h` |
| `seam` | 62-column frames, 28 track stores, frame generator with flush/rider hold, mark timing | `frame.h`, `track.h`, `framegen.h`, `marks.h` |
| `synth` | Fixed-point cascade/parallel formant synthesiser | `synth.h` |
| `resample` | Kaiser-sinc rate converter (> 11,025 Hz) and 22,050 Hz wideband companion + mixer | `resample.h`, `wide.h` |
| `pack` | `.pack` container parser, standard section layouts, speech rule interpreters | `pack.h`, `schema.h`, `rule_vm.h`, `clm.h` |
| `units` | Unit conversions: Hz, WPM, speed percentage, sample-rate codes | `units.h` |
| `utt` | Stretch data structures, invariant checker (`clarus_stretch_check`), typed control items | `utt.h`, `ctl.h` |
| `lang` | `clarus_lang` / `clarus_lang_ops`, opened pack view (`clarus_langdata`), language registry | `lang.h`, `langdata.h` |
| `text` | Stage A recoding/tidying, inline annotation lexer/resender, pronunciations/reports, carried & user dictionaries, lexicon/LTS engines, shared alphabetic front end | `input.h`, `annot.h`, `pron.h`, `dict.h`, `lex.h`, `front.h` |
| `model` | Shared feature extractor (`feat.c`), schemas (`feat_schema.c`), stages C–F (`realise`, `dur`, `pitch`, `targets`), voice state (`vstate`), voice parameter adaptation (`voice`) | `feat.h`, `feat_schema.h`, `realise.h`, `dur.h`, `pitch.h`, `targets.h`, `vstate.h`, `voice.h` |
| `ssml` | Pure SSML-to-annotated-text converter using caller IPA lookup hooks | `ssml.h` |
| `engine` | Synchronous pipeline driver, readiness probing, carry updates, sink delivery, trace/force hooks | `engine.h`, `trace.h` |
| `levels` | Plaintext L2–LE parsers/writers and `clarus_lv_unit_next` builder (tools/tests only) | `levels.h`, `unit.h` |
| `api` | The public interface (`libclarus`): engines, settings and their resend, annotation mirrors, event conversion, cancellation, languages and voices, dictionaries | `include/clarus.h` |
| `eci` | Legacy ECI 72-export surface (`-Deci`), worker management, callback delivery, parameter/voice mirrors | `include/eci.h` |
| `lang/<tag>` | Language text-analysis hooks (`lang/<family>/src` + `lang/<tag>/src`) and compiled data | `lang/lang.h`, `text/front.h` |
| `cli` | `clarus` CLI synthesis tool | `include/clarus.h` |
| `cli/eci` | `clarus-events` ECI diagnostic and session runner (`-Deci`) | `include/eci.h` |
| `tools/dev` | `clarus-stage`, `clarus-synth`, `clarus-resample`, `clarus-feat`, `clarus-targets`, build checks | `src/*`, `levels/*` |

### 5.3 The engine core (`src/engine`)

`clarus_core` (`src/engine/engine.h`) is synchronous and single-threaded. Calling `clarus_core_begin`, `clarus_core_put_ctl`, `clarus_core_put_text`, and `clarus_core_commit` processes completed stretches incrementally and emits events to the configured sink before returning:

- **Output mode upfront.** Because stretches begin synthesising as soon as sentence boundaries complete inside `put_text`, `clarus_core_begin` declares whether an utterance yields audio samples or a phoneme report before input arrives (so `eciGeneratePhonemes` replays queued items under report mode without generating audio).
- **Driver execution loop** (`src/engine/drive.c`):

```text
for each stretch returned by lang->next_unit:
    number segments from first_seg; resolve per-word voice state (vstate)
    void any head-size break that repeats the current head size; compute word.carry
    if output_kind == REPORT: write L2 report, emit marks, advance stretch
    for each word k in stretch:
        realise words k, k+1, k+2 if not yet realised (including pauses after last word + closing pause)
        assign clarus_setup per realised segment (pauses keep prior setup; French linking consonants take next word's)
        for each pause preceding word k:
            emit marks before the pause; settle dur, pitch, points; emit pause mark; request [start, end)
        emit marks preceding word k at its first sound
        for each segment run in word k (handles cross-word French syllables via clarus_seg.link):
            for each syllable met in run:
                settle syllable piece durations + lead of first following segment  (Stage D; tap L4)
                append syllable pitch events                                      (Stage E; tap L5)
                for each segment in syllable:
                    append points to 27 tracks                                    (Stage F; tap L5)
                    emit phoneme mark if enabled
                    request [start, end) under seg.setup                          (Stage G -> H -> I)
    emit trailing pauses and final closing pause (final=1), then trailing marks at stretch end
    update engine.carry from the stretch's last syllable
```

Six critical invariants govern this loop:
1. **Closing pause lookahead.** Realising two words ahead ensures the closing pause exists before the stretch's final word finishes writing its aspiration/voicing points anchored on the closing pause's lead.
2. **Syllable duration order.** Durations resolve syllable-by-syllable in order: all leads of the syllable plus the following segment's lead (`CLARUS_SEG_LEAD_SET`), then consonant spans, then the nucleus span (`CLARUS_SEG_DUR_SET`). Word-initial leads with folded `/h/` resolve in two phases and are only marked `CLARUS_SEG_LEAD_FINAL` on the second phase.
3. **End-of-stretch marks.** Marks trailing the last word emit after the final frame generator request so the mark position equals the end of the stretch; `clarus_framegen` retains its cursor across stretches while `clarus_marks` resets cleanly at the next stretch's first request.
4. **Pause-preceding marks (`chars`).** Punctuation pauses inherit the preceding word's `chars` count, whereas annotation/voice pauses carry `chars` as of the end of the annotation; thus a mark placed before `` `p300 `` fires at the start of the annotation pause, not after it.
5. **Set-up flush placement.** Mid-sentence voice changes flush at the first sound of the following word rather than at a preceding pause (or one segment earlier on French/Canadian French `clarus_seg.link` consonants). Opening pauses inherit the first word's set-up.
6. **Separate adjacent pauses.** Sequential boundaries and pause annotations remain distinct pause segments rather than being merged.

### 5.4 The frame (`src/seam/frame.h`)

Level **L6** uses fixed 62-element `int32_t` frames (`CLARUS_FRAME_N = 62`):

| Indices | Fields | Unit | Source |
|---|---|---|---|
| `0` | `UI` | ms | Frame generator period (`q`, or shortened final/flush frame) |
| `1..8` | `F0, AV, OQ, TL, FL, DI, AH, AF` | 0.1 Hz, dB, %, dB, $2^{-15}$, %, dB, dB | Track-driven |
| `9..20` | `F1 B1 DF1 DB1 F2 B2 F3 B3 F4 B4 F5 B5` | Hz | Tracks (`DF1`, `DB1` per request) |
| `21..26` | `F6 B6 F7 B7 F8 B8` | Hz | Per-request `clarus_setup` |
| `27..34` | `FNP BNP FNZ BNZ FTP BTP FTZ BTZ` | Hz | Frequencies: tracks; Bandwidths: per request |
| `35..43` | `A1F..A8F, AB` | dB | `A1F..A5F, AB`: tracks; `A6F..A8F`: per request |
| `44..51` | `B1F..B8F` | Hz | Per request |
| `52..61` | `ANV, A1V..A8V, ATV` | — | Per request |

Of the 62 positions, 28 are driven by interpolated track breakpoints (`CLARUS_TRACK_N`), 33 come verbatim from the request's `clarus_setup`, and index `0` is `UI`.

### 5.5 The synthesiser (`src/synth/synth.h`)

`clarus_synth` implements an integer cascade/parallel formant synthesiser operating in internal blocks of at most 200 samples:

- **Operations:**
  - `clarus_synth_create`: zeroes state (`not configured`, `not open`, volume 0).
  - `clarus_synth_configure`: validates 9 configuration values (`SR` 8,000 or 11,025 Hz, `NF` 1..8, `RS`, `GV`, `GH`, `GF`, `G0`, `OS`, `time_scale`), computes rate tables, resets both noise generators to `RS` and phase error to 0, closes any open run, leaves filter memories untouched.
  - `clarus_synth_set_volume`: updates multiplier without touching filter/noise state.
  - `clarus_synth_open`: clears filter ramps/memories/timers/glottal period accumulators across all 21 filter sections; **preserves both noise generators** so consecutive stretches/utterances naturally differ in noise sequence until the next `configure`.
  - `clarus_synth_frame`: synthesises $\lfloor \text{UI} \cdot \text{time\_scale} \cdot \text{SR} / 100000 \rfloor$ 32-bit samples while clamping out-of-range frame inputs safely so no frame sequence can fault or overflow.
  - `clarus_synth_close`: marks synthesiser closed until next `open`.
- `tools/gen/gen_synth.c` generates `POW2_20`, the 8,000 Hz decay and cosine curves, tilt filter coefficients `(A, B, C)` for `TL = 1..35` at 8,000 and 11,025 Hz, plus `FLUTTER_SINE` and `FLUTTER_RATE`. The 11,025 Hz curves use the even frequencies emitted by `tools/gen/gen_wide.c`. Both generators use [exact integer ramps](../tools/gen/README).

### 5.6 Synthesiser call driver

`src/engine/out.c` translates `clarus_framegen` events (`CLARUS_FG_*`) into synthesiser operations:

| Engine / `framegen` event | Synthesiser action |
|---|---|
| Engine init, `clarus_core_renew`, language change | `clarus_synth_create` (discards prior noise state) |
| `CLARUS_FG_OPEN` | `configure` if unconfigured or any of the 9 settings (or wideband active state) changed; then `open` |
| `CLARUS_FG_FRAME` | `clarus_synth_frame` |
| `CLARUS_FG_HOLD` | No-op (frame generator hold point) |
| `CLARUS_FG_SETUP` | If any of the 9 settings changed, `configure` followed directly by `open` (flushed frames under old config preceded this) |
| `CLARUS_FG_REQUEST` | `clarus_synth_set_volume` |
| `CLARUS_FG_FINISHED` / cancel while open | `clarus_synth_close` |
| `CLARUS_FG_DROPPED` | No-op (degenerate empty stretch leaves synth unchanged) |

Only changes that modify `configure`'s 9 parameters (`SR`, `NF`, `RS`, gains, `OS`, `time_scale`) restart the noise generators; volume multiplier or per-request frame constant changes flush and take effect via `set_volume` and subsequent frames.

### 5.7 Rate conversion and wideband status (`src/resample`)

- **Native rates (`8,000 Hz`, `11,025 Hz`):** Output samples are 16-bit wraps (`clarus_wrap16`) of the synthesiser's 32-bit output.
- **Raised narrowband rates (`11,026..48,000 Hz`):** The synthesiser continues running at `11,025 Hz` while `clarus_resample` (`src/resample/resample.c`) converts its output:
  - 192-tap Kaiser-windowed sinc ($\beta = 8$, cutoff at 98% of input Nyquist), delayed by 96 input samples, rounding and clipping output samples to signed 16-bit integers.
  - Supports up to 2,048 distinct phase rows (covering exact ratios like `22050`, `16000`, `32000`, `44100`, `48000` Hz; non-multiple rates map to nearest of 2,048 steps), computed when the converter is made (so that setting a rate, not the first utterance, pays for them) in fixed-order IEEE-754 double arithmetic with no `libm` dependency.
  - Emits $\lceil n \cdot R / 11025 \rceil$ output samples after $n$ input samples, mapping marks placed after sample $n$ to that output count. At utterance end (unless `CLARUS_CM_MORE` holds continuation), flushes 192 zero samples to drain $\lceil (M + 192) \cdot R / 11025 \rceil$ total samples and clears state.
- **Wideband (`CLARUS_PARAM_WIDEBAND`; `eciWideband`, parameter 32, in the ECI layer):** When enabled above `11,025 Hz`, `clarus_wide` (`src/resample/wide.c`) runs a synchronised `22,050 Hz` 8-formant companion synthesiser (doubled `B6..B8`, `F6..F8` up to `10 kHz`, 4th-order `8 kHz` low-pass filtered noise, `+6 dB` cascade boost, single-rounding resonators, `22,050 Hz` tilt filter, `1/16`-count output), and `clarus_resample` mixes `raised(first) + 14 dB * (delayed(companion) - lowpass(companion))` at `22,050 Hz` (holding `384` samples) before resampling to any target `out_rate != 22,050` with a second Kaiser-sinc pass (`tail = 192` above `22,050 Hz`, `2 * ceil(96 * 22050 / out_rate)` below).

---

## 6. The utterance representation (`src/utt`)

`src/utt/utt.h` and `src/utt/ctl.h` define the core utterance containers:

- **Typed control items (`clarus_ctl`).** Interface parameter changes (`CLARUS_RT_API`) and inline backtick annotations (`CLARUS_RT_TEXT`) produce the same `clarus_ctl` records, carrying `src_len` (annotation byte length) and route metadata. Stretching/closing parameters (`language`, `voice preset`, `head size` in some modes, etc.) terminate the active stretch cleanly (`clarus_ctl_closes`), whereas in-stream voice settings (`gender`, `head size`, `roughness`, `breathiness`) take effect at the next word.
- **Dual unit counts (`text/front.c`).** Front-end stretch closing monitors `N + U` (where `N` counts expanded/read token lengths and `U` counts queued input tokens as written, breaking above the unit cap at word boundaries) independently of `chars` (cumulative byte offset including interface spaces and control-item `src_len`, used for mark placement). When all active parameters are resent (`eciReset`, `eciCopyVoice`, stop, or language switch on standard-lineage languages), `clarus_annot_resend` (`src/text/annot.h`) emits control items in canonical order.
- **One `clarus_stretch` per analysis unit.** Contains contiguous index-linked arrays for `phrases`, `words`, `syllables`, `phones`, `breaks`, `ctls`, `segs`, `log` points, and `vstate`/`setup` slots. Cross-word syllables (French/Canadian French liaison/enchaînement) keep syllables attached to the word in which they terminate, marking earlier-word phones via `clarus_seg.link`.
- **Field scoping:**
  - `[o]` observable plan/timing/point fields exposed in L3–L5 (`seg`, `brk`, `voice`, `pieces`, `chars`, `pause`, `pause_text`, `pause_ms`).
  - `[r]` report fields visible at L2 (`phone`, `syll`, stress, punctuation).
  - `[d]` deterministically derived fields (e.g. `clarus_word.carry`, `clarus_seg.link`).
  - `[p]` internal bookkeeping (`timed` flags, internal `clarus_break_kind`).
- **Category codes via data (`codes.tsv`, `codes-core.tsv`).** Accent levels, phrase types/tones, and break strengths are stored as language-specific integers looked up by symbolic names through `clarus_front_code` (`codes.tsv`) and reserved schema keys (`codes-core.tsv` for nuclear accent threshold used by `clarus_feat_carry`).
- **Four timing pieces per segment (`pieces`).** Each segment stores `lead` (with optional first sub-piece `fold` for two-part vowel/liquid transitions), `dur`, and release `tail` (`dur - lead` splits at `tail`). Boundary pause nominal durations (`pause_ms`) are computed in Stage D (`pause.nominal`) rather than hardcoded in text analysis.
- **Prosodic carry (`clarus_word.carry`).** A 4-value positional index capturing how close the immediately preceding syllable stood to its phrase's nuclear syllable (before nucleus, nuclear, +1 after nucleus, or $\ge 2$ after), carried across phrase, stretch, and utterance boundaries and consumed by Stage D (`timing`) and Stage F (`targets` voicing amplitude). Cleared by stop, reset, or active language switch.
- **Structural validation.** `clarus_stretch_check` verifies index bounds, monotonic segment times, syllable/word containment rules, and piece invariants on every stretch produced by text analysis or loaded via `src/levels/`.

---

## 7. The language-module interface (`src/lang`, `src/text`)

### 7.1 Components of a language

| Role | Format / Location | Contents |
|---|---|---|
| Text analysis hooks | `lang/<family>/src/*.c`, `lang/<tag>/src/lang_<tag>.c` | Sentence breaking, token expansion, fallback, phrasing, word pronunciation, sandhi, `char_name`, `say_as`, `ready` |
| Lexical & orthographic data | `lang/<tag>/data/*.{tsv,dict}` | `language.tsv`, `charset.tsv`, `charset-tidy.tsv`, `phones.tsv`, `phones-features.tsv`, `presets.tsv`, `mouth.tsv`, `codes-core.tsv`, `codes.tsv`, `lexicon.tsv`, `lts.tsv`, `ssml-ipa.tsv`, `*.dict`, `text-*.tsv` |
| Stage programs | `lang/<tag>/data/*.rules` and `*.layout` | [Speech rules](RULES.md) and diagnostic layouts |
| Regression data | [`tests/expected/<tag>/`](../tests/expected/README.md) | Segment cases, flat answers for timing, pitch and targets, and voice formulas |
| Regression cases | `lang/<tag>/cases/*.tsv` | Word-level (`words:`) and phoneme-report test cases |

Language C modules never compute durations, F0 curves, or formant values; phrasing hooks pass symbolic category names resolved from `codes.tsv`.

### 7.2 Level one: `src/lang/lang.h`

The engine interacts with every language via `clarus_lang`: its numeric ID (`ECILanguageDialect`), short tag (`enus`, etc.), embedded `.pack` byte slice, and `clarus_lang_ops`:
- `open`, `close`, `forget`: manage per-engine language scratch state.
- `next_unit`: consumes available L1 items (`clarus_item`) and outputs one complete analysed `clarus_stretch` (returning 0 if sentence completion requires more input, or skipping a failing byte span cleanly on error).
- `report`: optional custom L2 formatter (`NULL` uses `src/text/pron.c`; French/Canadian French supply a wrapper handling cross-word syllables).

### 7.3 Level two: shared front end (`src/text/front.h`)

Eleven languages share `src/text/front.c` (`clarus_front_lang_ops` directly, or wrapped via `fl_lang_ops` in `frfr`/`frca`) and provide callbacks via `clarus_front_ops`:
- `sentence_end`, `expand`, `main_fallback`, `phrase`, `pronounce`, `sandhi`, `char_name`, `say_as`, and `ready`.
- `src/text/front` owns token scanning, dictionary cascade (caller main → carried main → fallback → abbrev → root), spelling modes, annotation payload preservation, dual `N+U` / `chars` accounting, `codes` lookup, and `clarus_stretch` construction/validation.

Four CJK languages supply custom `clarus_lang_ops` directly (`lang/ja/src/` `ops_jajp`, `lang/ko/src/` `clarus_ko_lang_ops`, `lang/zh/src/` `clarus_zh_lang_ops`) with dedicated multi-byte encoding decoders, lattice/lexicon segmenters, and accent-phrase builders.

### 7.4 The two lineages

Languages differ structurally across two frame lineages (`CLARUS_LF_LATER_LINEAGE` in `language.tsv`):

- **Standard lineage (5 ms period, 10 languages):** `enus`, `engb`, `dede`, `eses`, `esus`, `frfr`, `frca`, `itit`, `plpl`, `jajp`. Receive full canonical parameter resends via `clarus_annot_resend`.
- **Later lineage (1 ms period, 5 languages):** `fifi`, `ptbr`, `kokr`, `zhcn`, `zhtw`. Operate at 1 ms frame cadence (`period_ms 1`), start in an independent fresh default voice state (`presets.tsv` `fresh`), receive only differential parameter changes from ECI, and utilise decimal-fraction scaling (`dscale` in `src/pack/clm.h`) within acoustic `.clm` models for decimal-valued timing/pitch/voice calculations.

### 7.5 Language registration and readiness

Adding `lang/<tag>/module.zon` (naming any shared directory in `.shared = .{"<family>"}`) automatically registers `<tag>` in the build's language registry (generated by `build.zig`) according to `lang_order` in `build.zig`.

The [engine probe](../src/engine/engine.c) checks the embedded pack against the feature schema, asks each active stage whether it can run and opens and closes the language reader. During the build, [the catalog generator](../tools/catalog.c) runs this probe on the host with the selected readers, registry and embedded packs. It records the eight reported voice settings for each usable language, sharing identical presets across languages. It leaves out incomplete registrations. Changing the readers or packs rebuilds the catalog.

On the target, the public API and ECI's `eciGetAvailableLanguages` list languages from this catalog. The first engine or dictionary that needs a language still opens and validates its pack on the target. For example, an allocation failure can prevent opening a listed language. The public API keeps the checked view from `clarus_core_probe_data`. ECI asks for the embedded view with `clarus_core_embedded` to check the code set against the language facts, then calls `clarus_core_probe` for readiness. Subsequent opens can reuse the validated models until `clarus_core_release`. A caller-supplied pack override is checked every time.

---

## 8. Data files and binary packs (`src/pack`, `tools/datac`)

Every file in `lang/<tag>/data/` begins with a `#: clarus-data 1` header parsed and validated by `clarus-datac` (`tools/datac/dc_header.c`). Language data is compiled into static C byte arrays at build time so the libraries never perform filesystem I/O for built-in languages.

### 8.1 Data headers and origins

Each file carries metadata fields (`kind`, `lang`, `origin`, `source`, plus optional `corpus`, `tool`, `rule`, `output`, `result`) drawn from a closed set of origins:

| `origin` | Required provenance | Allowed `kind` values |
|---|---|---|
| `literature` | `cite <key>` matching `notices/cite/<key>.txt` | `features`, `dict`, `lexicon`, `table` |
| `open-data` | Dataset name matching `notices/<name>.txt` whose license is listed in `notices/LICENCES` | `dict`, `lexicon`, `lts`, `table`, `text`, `session` |
| `spec` | Specification or schema section reference | `language`, `charset`, `inventory`, `presets`, `table`, `cases`, `vector` |
| `authored` | Handwritten description or `cite <key>` (`dict`/`lexicon` entries carry per-line `cite:<key>` and `#: rule`) | `language`, `charset`, `inventory`, `features`, `dict`, `lexicon`, `lts`, `table`, `cases`, `vector`, `session`, `text`, `mask`, `segments` (other acoustic kinds only inside test fixtures) |
| `measured` | Measurement `source` and `corpus`, optional `tool` and `result`, plus `output` statistics for models | `model`, `baseline`, [speech programs, groups and layouts](FORMATS.md) |
| `readback` | Capture `source` command, strictly bounded to finite rows (sound replies for `mouth`, native presets for `setup`, discrete code columns for `codes`) | `mouth`, `setup`, `codes` |
| `own-output` | `clarus*` generator command | `selfhash`, `cases`, `vector` |

An authored segment program can describe a decision inferred from an existing Clarus model. Read the file's `#: source` and `#: corpus` to distinguish these recoveries from new linguistic observations. The model comparisons establish behavioral agreement. They cannot establish how earlier training data was collected.

Pronunciation-bearing lines (`authored` `dict` or `lexicon`) must carry `cite:<key>` pointing to a non-copyrighted source (`public-domain` or `open-licence` with notice) in `notices/cite/`. Detailed file grammar rules live in [FORMATS.md](FORMATS.md).

### 8.2 Files of a language

| File pattern | `kind` | Contents |
|---|---|---|
| `language.tsv` | `language` | Language ID, frame period (`5` or `1` ms), encoding, notation flags, dictionary volumes, SSML flags |
| `charset.tsv`, `charset-tidy.tsv` | `charset` | Byte classes, lowercase/base-letter mappings, valid dictionary bytes, input tidying map |
| `phones.tsv` | `inventory` | Annotation phone symbols (nucleus/typable flags) and realised segment sound names + reply flag |
| `phones-features.tsv` | `features` | Categorical feature values per phone/sound symbol |
| `presets.tsv` | `presets` | Voice parameter presets (8 presets plus `fresh` state for `later-lineage`) |
| `mouth.tsv` | `mouth` | 22-byte `ECIMouthData` shape records keyed by reply sound name |
| `codes-core.tsv`, `codes.tsv` | `codes` | Symbolic-to-integer plan code maps (`codes-core.tsv` holds shared runtime keys like `w_accent.nuclear`) |
| `*.rules`, `*.layout` | [program and layout kinds](FORMATS.md) | Segments, duration, pitch, acoustic targets and diagnostic entries |
| `voice.rules` | [`voice`](VOICE.md) | Shared and local voice setup and transfer |
| `*.dict` | `dict` | Carried word/abbreviation dictionaries compiled per source/volume |
| `lexicon.tsv`, `lts.tsv` | `lexicon`, `lts` | Pronouncing lexicon and [spelling fallback](LAYOUTS.md#text-analysis), a trained network and CRF in both English packs |
| `ssml-ipa.tsv`, `text-*.tsv` | `table` | IPA-to-phone mapping and language-specific number/symbol/function tables |

US and British English share [spelling families](VERBS.md) in
`lang/en/verbs.rules`. The compiler expands the listed inflections
into the usual `table/verbs` for word classification. Both dialects
also share [word groups](RULES.md#english-word-groups)
in `lang/en/data/cues.rules`. The build runs `gen_cues` separately from
the pack compiler. Each group starts with its longest spelling length
in one byte, followed by little-endian 16-bit offsets for lengths 1
through that maximum and one end offset. Offsets count from the start
of the group. Equal consecutive offsets indicate an empty bucket.

Within a bucket, each letter uses five bits, most significant bit first.
The apostrophe has value zero and a through z have values 1 through 26.
Each word ends with enough zero bits to reach a byte boundary. The
bucket length distinguishes final apostrophes from padding. The reader
packs a query into at most 40 stack bytes and binary-searches the
sorted fixed-width keys. It reads the generated data in place.

The shared [affix rules](RULES.md#english-prefixes-and-suffixes)
use a separate ordered table. `gen_affixes` emits eight bytes per
rule. A 16-bit offset points into a shared pool. The six remaining
bytes give the spelling length, relative offset of a British override
(zero for none), minimum stem length, stress mode, inflection and
part boundary. The spelling has an explicit length. One or two
NUL-terminated sounds follow it. The initial clitic count tells the
spelling fallback which suffixes to try.

### 8.3 Model container (`src/pack/clm.h`)

By default `clarus-datac` compiles `realise.rules` to `rules/seg`. The ordered guards in `src/pack/rule_vm.c` use small categorical masks. The timing, pitch and acoustic programs share the model evaluator in `src/pack/clm.c`. The compiler checks their declarations and assembles their program sections from the rules and layouts. This separates speech edits from stable diagnostic numbering. See [Editing speech rules](RULES.md) for a worked edit and comparison commands.

The compiler reads [voice settings](VOICE.md) alongside the other speech rules. In ReleaseSmall it emits [ordered rows](LAYOUTS.md#where-trees-still-run) wherever each diagnostic entry has one answer and the conditions can share prefixes. A separate program supplies diagnostic entries for edits that split an entry. The container also holds pooled trajectories (`shape` and `pool`), integer arithmetic (`form`), lookup tables (`table`) and self-tests (`check`).

`zig build check-rules` checks the segment cases, the timing, pitch and target answer sheets, and the voice formulas in [tests/expected](../tests/expected/README.md). Neither the build nor the checks require the old trees. Host tools retain a reader for historical packs. Synthesis rejects their tree outputs.

- **Named feature binding.** Each layout lists required feature inputs in `uses` blocks (`src/model/feat_schema.c`). `clarus-datac` binds names to indices and stores a schema hash over names, kinds, and vocabularies so `clarus_langdata_open` detects schema drift immediately—even when `--pack` overrides are loaded at runtime via `clarus_core_cfg.pack_override`.
- **Time forms.** Trajectory breakpoints use `anchor + trunc(num * (anchor2 - anchor) / den) + offset` over schedule-safe segment/syllable boundaries computed in one place (`clarus_feat_anchors`). Unsettled lookahead anchors evaluate to `CLARUS_ANCHOR_UNSET`, causing invalid out-of-horizon shapes to fail deterministically.

### 8.4 The data compiler (`tools/datac`, `clarus-datac`)

`clarus-datac` links `src/base/`, `src/seam/frame.c`, `src/pack/{pack,clm,rule_vm}.c`, and `src/model/feat_schema.c` on the build host so validation uses the exact same schemas and evaluator as the libraries. Modular back ends (`tools/datac/kind_*.c`, listed for the compiler's dispatch table by `build.zig`) validate headers, citation licenses, symbol totality, feature bindings, parameter ranges, embedded `check` rows, and pack a `manifest` section listing source headers and referenced `notices/<name>.txt` files. Flags include `--embed NAME` (emit C byte arrays), `-o FILE` (emit binary `.pack` for test fixtures or runtime override), `--check` (validate without generating output), and `--explain` (trace model rule selection).

---

## 9. The build (`build.zig`)

The build is `build.zig`, for Zig 0.17.1 (`zig build`), which compiles the C itself: nothing else is needed, on any host Zig runs on and for any target it builds, UEFI firmware included. Sources, tests, languages, data files, fixture packs, `tools/gen/` table generators, and `tools/datac/kind_*.c` back ends are discovered automatically by path rather than manually enumerated; what is read of the tree to find them is declared to Zig's cache, so a file added or removed is seen on the next build.

**Steps:**

| Step | Outputs / Behavior |
|---|---|
| `install` (default) | Into `zig-out/`: `lib/libclarus.so.1` (+ `libclarus.so` link) and the static library `lib/libclarus-static.a`, `include/clarus.h`, `bin/clarus`, the `tools/dev/` programs in `tools/`, `clarus-datac` and the table generators in `host/`; with `-Deci` also `libeci.so.1` (+ `libeci.so` link), `eci.h` and `bin/clarus-events` |
| `host` | The host tools alone: the data compiler and the table generators |
| `speechd` | The Speech Dispatcher module (`libexec/speech-dispatcher-modules/sd_clarus`), against the installation `-Dspeechd` names |
| `test` | Build and run, through `tests/run.zig`, unit tests (`tests/unit`), public API tests (`tests/api`), the tests written in Zig (`tests/*/t_*.zig`, `tests/vectors/*/t_*.zig`, `packaging/t_*.zig`: CLI, vectors, selfhash, Speech Dispatcher, the NVDA driver, the Linux package), the Windows port's tests (`port/win32/t_*.c`) in a Windows build, and structural checks (`tools/dev/check-exports.zig`, `check-layers.zig`, `check-lexline.zig`); with `-Deci` also the ECI tests (`tests/eci`) and the ECI programs' tests |
| `test-selfhash` | Every session of `tests/corpus` against its hashes in `tests/selfhash` |
| `dist` | The package of the target, made by `tools/dist`: `dist/clarus-ARCH.zip` for Windows; for Linux `dist/clarus-linux-ARCH.tar.gz` with its installer (`packaging/install.zig`), its library, program and module first checked (`tools/dist/linux.zig`) |
| `nvda-addon`, `test-nvda` | Build `clarus.dll` for x86, x64 and ARM64 and package the NVDA add-on (`nvda/clarus-<version>.nvda-addon`); run its driver from the add-on in the Windows Pythons that `CLARUS_WINPYTHON32`, `CLARUS_WINPYTHON64` and `CLARUS_WINPYTHONARM64` name |

**Options:**

- `-Doptimize`: `Debug` (default), `ReleaseSafe`, `ReleaseFast`, or `ReleaseSmall` (the release build). Zig compiles C in `Debug` and `ReleaseSafe` with UndefinedBehaviorSanitizer's checks. There is no AddressSanitizer or coverage build: Zig has neither.
- `-Dsanitize`: `thread` (ThreadSanitizer) or `undefined` (UndefinedBehaviorSanitizer in full, whatever the mode).
- `-Dlangs`: Subset and order of languages from `lang_order` (default: every one with a `module.zon`, all 15; first entry is the default dialect).
- `-Dwerror`: Enables `-Werror` across target and host builds.
- `-Deci`: Also build the deprecated ECI library, its programs and its tests.
- `-Dtarget`: Any target Zig builds: `x86-windows-gnu`, `x86_64-windows-gnu` and `aarch64-windows-gnu` for Windows, `<arch>-linux-gnu.2.28` for Linux packages that ask for nothing newer than glibc 2.28, `x86_64-uefi` for the static library alone.
- `-Dlibc-include`: The directory of the C library's headers, for a target with no C library (UEFI).
- `-Dspeechd`: The prefix of the Speech Dispatcher installation the module is built against.
- `-Dnvda-addon-version`: The NVDA add-on's version (default: the library's, from `include/clarus.h`).
- `CLARUS_NO_SKIP` and `CLARUS_TEST_TIMEOUT`, in the environment: `tests/run.zig` fails any skipped (`77`) test (`1`: every test; else the tests whose paths hold one of its fragments), and bounds each test process (default `120` seconds).

Every C file of the target is compiled with `-std=c11 -D_POSIX_C_SOURCE=200809L -ffp-contract=off -fvisibility=hidden -Wall -Wextra -Wpedantic -Wshadow -Wstrict-prototypes -Wmissing-prototypes -Wvla`, and in `ReleaseFast` and `ReleaseSmall` builds without a sanitizer `-Wframe-larger-than=8192`; the core is position-independent code. The host tools are compiled with the same standard, `-ffp-contract=off` and warnings. `libclarus.so.1` links with a version script generated from `src/api/exports.txt` (every name under the node `CLARUS_1`) and `-z defs`. `libeci.so.1` links with a version script generated from `src/eci/exports.txt` (unversioned) and `-z defs`. Both drop `-z defs` under a sanitizer, whose runtime is resolved when the program starts, and both link the same core library (`clarus-core`). In a build other than `Debug` they are linked without unused sections and stripped.

---

## 10. Runtime model design (Stages B–F & voice)

### 10.1 Stage B: text analysis

Alphabetic front ends (`src/text/front.c`) and CJK script converters (`lang/{ja,ko,zh}/src/`) convert filtered L1 items into complete analysed `clarus_stretch` units: tokenizing words, executing the dictionary cascade (caller main → carried main → fallback → abbreviation → root), checking `N + U` unit-size limits alongside `chars` offsets, mapping orthographic tokens to lexicon/LTS phoneme sequences and stress/tone patterns, applying intra-unit sandhi, and assigning phrase/accent categories from `codes.tsv`.

### 10.2 Stage C: realisation (`realise.c`)

Segment rules (`realise.rules`) over local phoneme, syllable, and word context emit segment sound IDs, `of` and `onset` provenance, and word-final linking marks (`clarus_seg.link`) for French/Canadian French liaison and enchaînement.

### 10.3 Stage D: timing and prosodic carry (`dur.c`)

Computes syllable timings in strict order: transitions (`lead`, including optional two-piece `fold` splits), consonant interiors, nucleus interiors, stop release `tail`, and boundary nominal pause lengths (`pause_ms`). Durations incorporate the 4-state cross-phrase `clarus_word.carry`, caller speech speed percentage $P$, and minimum floors per sound class and piece (`timing.clm`).

### 10.4 Stage E: intonation (`pitch.c`, `pitch_law.c`)

Selects sparse F0 events per syllable using pitch count, placement and height programs. Anchored time forms set the event positions. Integer calculations use the working pitch baseline and pitch fluctuation. Maintains sequence state over prior events within the stretch via `clarus_pitch_observe`.

### 10.5 Stage F: parameter targets and lookahead anchors (`targets.c`)

Acoustic rules for each non-F0 track map segment context, piece spans (including `CLARUS_TARGETS_SHORT_INTERIOR` collapsing and stop release transitions), voice regime flags, and `clarus_word.carry` (for `AV`) to pooled shape records (capped at `CLARUS_TARGETS_MAX = 216` points per segment).

Target point timestamps use `clarus_feat_anchors` (`src/model/feat.c`), reaching at most across settled pieces of the current syllable and the lead of the first segment immediately after it (including the closing pause lead for the stretch's final syllable), while treating unfinalised `/h/`-folded word-initial leads as `CLARUS_ANCHOR_UNSET` until settled.

### 10.6 Voice state and adaptation (`vstate.c`, `voice.c`)

`vstate.c` tracks the 8 ECI voice parameters across presets (`reported`, `intext`, and `later-lineage` `fresh`), API parameter setters, inline backtick annotations, and dialect switches (`clarus_vstate_relang`). `voice.c` evaluates the `model/voice` closed forms to compute per-request 62-column synthesiser `clarus_setup` blocks and voice-dependent track adjustments.

The [Polish default voice](polish.md) has a stretch-level model pass before normal delivery. It predicts durations and source controls using the Polish and US English models, fits intonation and articulation in double precision and rounds to integer frame controls. L5 remains the underlying Polish point stream. L6 records the prepared frames actually sent to Stage H. The integer frame generator, mark scheduler and synthesisers are shared with the other voices.

---

## 11. Testing and verification

`zig build test` (`zig build test -Dwerror`) executes the full standalone test suite via `tests/run.zig`, in a build directory it lays out:

- **Unit tests (`tests/unit/t_*.c`):** Core arithmetic, arenas, threads, `< 4 GiB` slots, seam track/frame/mark vectors, synthesiser primitives/hostile inputs/generated tables, Kaiser-sinc counts and cross-host weight hashes, utterance/carry invariants, `.pack`/`.clm` evaluation, feature extraction and pack schema binding, input recoding, dictionaries, lexicon/LTS budgets, SSML, and per-language text/phonetic cases (`lang/*/cases/*.tsv`).
- **Public API tests (`tests/api/t_*.c`):** Compile against `include/clarus.h` and `libclarus.so.1` only: the library's version, statuses, languages, tag fallbacks and voices (`t_library`); parameters, events, sample rates and formats, marks, inline-change scope, transcription, handler re-entry and `CLARUS_STOP`, cancellation (`t_engine`); dictionaries (`t_dict`); concurrent engines and cross-thread cancel races (`t_threads`); and `t_parity`, which plays the session corpus (`tests/corpus/*.cls`) through the API and requires every session the API can express to produce the samples ECI recorded for it (`tests/selfhash/*.tsv`), bit for bit.
- **Legacy ECI tests (`tests/eci/t_*.c`, `-Deci`):** Compile against `include/eci.h` and `libeci.so.1` only, verifying handle creation, parameter tables, voice copies, callback re-entrancy guards, async stop latency, pause/reset, multi-sentence `eciGeneratePhonemes`, dialect switching, dictionary sets, concurrent stress cycles, and live-instance exit.
- **Regression hashes and dual-path consistency (`tests/selfhash/`):** `t_selfhash.zig` compares engine output hashes across all 15 languages against committed `.tsv` manifests (through `clarus-events` when it is built, else the internal driver `clarus-stage`); `t_twopaths.zig` (`-Deci`) asserts sample- and event-identical behavior between the ECI program (`clarus-events`) and `clarus-stage` over `tests/corpus/*.cls`.
- **Vector, CLI, Speech Dispatcher, and structural checks:**
  - `tests/vectors/*/t_*.zig`: Exercise `clarus-datac` header/bound validation, `clarus-synth`, `clarus-resample`, and front-end word limits (`tests/vectors/front/forced-close.tsv`).
  - `tests/cli/` & `tests/speechd/t_module.zig`: Validate `clarus` flags and `sd_clarus` module IPC commands.
  - `tools/dev/check-exports.zig`: Ensures `src/api/exports.txt` matches the `CLARUS_API` functions of `include/clarus.h`, and that `libclarus.so.1` exports exactly those names at `CLARUS_1` under the soname `libclarus.so.1`; with `-Deci`, that `libeci.so.1` exports strictly match `src/eci/exports.txt`; on Windows, the DLLs' machine, exports, imports and version resource.
  - `tools/dev/check-layers.zig`: Enforces `tools/dev/layers.txt` and private header isolation.
  - `tools/dev/check-lexline.zig`: Validates language lexicon/table hygiene rules.

---

## 12. The public API (`src/api`)

`src/api` is the whole of `libclarus` above the engine core: `library.c` (version, status strings, the language table), `engine.c` (engines, settings, events, cancellation), `dict.c` (dictionaries), and `text.c` (UTF-8 input, SSML, names out). It calls only `src/engine/engine.h` and the modules beneath it, never `engine/trace.h`.

### 12.1 The model

- **Synchronous, push-based, no threads.** An engine owns one `clarus_core`. `clarus_engine_speak` and `clarus_engine_push_text` put text into the core, which speaks every complete stretch during the call; the core's sink is converted to `clarus_event`s (audio as `int16_t` or `float`, marks with a sample offset, phonemes with mouth shapes, sound cues, the end) and handed to the caller's handler on the caller's thread. The library starts no thread and never blocks on a lock during synthesis; a slow handler paces synthesis.
- **Offsets.** Each event carries the count of samples of the utterance delivered before it, so marks align to audio sample-exactly.
- **Utterances.** An utterance opens with the first push (or speak) and closes with `clarus_engine_finish` (or at the end of speak). Output parameters (sample rate and format, wideband) and phonemization are refused with `CLARUS_ERR_BUSY` while one is open.

### 12.2 Settings

Parameters set through the API are what each utterance starts from. They travel to the core as `clarus_ctl` items in the core's order when an utterance opens or when one changes mid-utterance: a full resend (`clarus_annot_resend`) for standard-lineage languages after a voice load, reset, cancel or new engine, otherwise only the differences from what the core was last sent (later-lineage languages always receive differences, starting from their fresh preset-1 state, and never a preset). Annotations and SSML can change settings inside an utterance; the API mirrors what they do through `clarus_annot_observe` so that it knows what the core holds and the next utterance starts from the API's values again, exactly as the ECI layer does. This is what makes the two interfaces produce bit-identical audio for the same requests (`tests/api/t_parity.c`).

### 12.3 Cancellation and re-entry

- `clarus_engine_cancel` is the one call allowed from any thread at any time. It sets a request flag and, when a call is in progress, a hit flag plus `clarus_core_cancel`, which stops the core within one frame or one analysis word. The call in progress returns `CLARUS_ERR_CANCELLED`; a cancel that lands between calls with an utterance open is reported by the next push or finish. The core is forgotten (`clarus_core_forget`) and settings are resent in full before the next utterance.
- Calls made from inside the engine's own handler that would change it return `CLARUS_ERR_BUSY`; getters and cancel are allowed. A handler returning `CLARUS_STOP` abandons the utterance as a cancel does.

### 12.4 Languages

The table of languages (`library.c`) lists each language in the catalog with its BCP 47 tag, English and native names, and eight built-in voices. The first lookup fills and publishes these immutable records. Counting languages, looking up tags and listing voices require no pack decompression. The [dialect test](../tests/unit/t_engine_dialect.c) compares the list and every reported voice setting with the target engine's own probe.

Tags are matched case-insensitively with `_` for `-`, locale suffixes ignored, regional fallbacks (`en-AU` to `en-GB`, `es-AR` to `es-MX`, `zh-HK` to `zh-TW` ...) and then the primary subtag.

### 12.5 Dictionaries

A `clarus_dict` wraps a reference-counted `clarus_dictset` in UTF-8 (`CLARUS_ENC_UTF8_MAPPED`). The tables a language offers come from its `dict_volumes` fact (Japanese has none; Korean and Chinese add the extended table). Engines take their own reference through `clarus_core_set_dict`, so a dictionary can be freed or changed at any time.

---

## 13. The legacy ECI layer (`src/eci`, `-Deci`)

The ECI interface is deprecated and built only with `zig build -Deci`. It is kept for existing ECI callers and as the reference the public API is held to (`t_parity`), and will be removed in a future release.

### 13.1 Threading guarantees

1. Loading `libeci` allocates no global threads and acquires no locks.
2. User `ECICallback` invocations run strictly on the caller's thread inside `eciSpeaking`, `eciSynchronize`, or `eciGeneratePhonemes` (at most one message delivered per `eciSpeaking` call).
3. Only one thread/call owns a message buffer at a time; mutating API calls on an active instance from inside its callback or from a second thread fail immediately (`false` / `-1` / error return) via a non-blocking atomic `in_call` flag. Four non-blocking getters (`eciGetParam`, etc.) read synchronized fields under a lightweight mutex (`get_lock`).
4. `eciStop` wakes and cancels active synthesis within one frame or one analysis word and leaves the instance clean.
5. Callback return `ECI_DATA_NOT_PROCESSED` (`0`) retains the current message intact and re-offers it after `ECI_REOFFER_MS` (`30 ms`); `ECI_DATA_ABORT` (`2`) aborts playback.
6. Callback pointers (`ECIMouthData`, audio/phoneme pointers) passed alongside `lParam` reside in process-wide `clarus_low32` allocations below 4 GiB so 32-bit `long`/truncated callback parameters remain safe even on 64-bit targets. On macOS, the pool examines the executable’s `__PAGEZERO` segment once. If it covers the available slots, ECI omits the three pointer-based replies described in [Using the engine](using.md#macos).

### 13.2 Ownership split

An `ECIHand` instance separates into two objects (`src/eci/eci_int.h`):
- **ECI record (caller-owned):** Holds `ECI_PARAMS` (`35`) parameter slots, `ECI_VOICES` (`17`) voice structs (`0..16`), callback pointer, output buffer registration, last index mark, Mode-1 item queue, active dictionary set references, `ECI_FILTER_IDS` (`20`) filter slots, and last-sent engine state cache.
- **`clarus_core` (worker-owned):** Created eagerly during `eciNew` / `eciNewEx` on the caller's thread (ensuring readiness errors surface as `NULL_ECI_HAND` immediately). Once the lazy worker thread spawns on the first synthesis request, only the worker calls into `clarus_core` until `stop`/`reset`/`delete` signals cancellation and awaits worker acknowledgement across `q_lock`. No mutex is held across callbacks or engine calls.

### 13.3 Input modes and mirrors

- **Mode 0 (`eciAddText`, `eciInsertIndex`, `eciSynthesize`):** Diffs current parameters/voice 0 against sent state (or emits the canonical full sequence via `clarus_annot_resend` on new instances, `eciReset`, `eciCopyVoice(..., 0)`, `eciStop`, or dialect switches on standard-lineage languages), queueing typed `clarus_ctl` items and text blocks onto an unbounded input queue. Text blocks capture per-call `param 1` (annotations enabled), `param 8` (real-world voice units, `CLARUS_TX_REAL`), and SSML UTF-8 flag.
- **Mode 1 (`eciGeneratePhonemes`):** Snapshots parameter/voice state with each Mode-1 entry and replays items after signalling report output mode via `clarus_core_begin`.
- **Annotation mirrors & language switches:** With annotations enabled, `eciAddText` scans inline annotations (`clarus_annot_observe`) to keep API parameter/voice getters aligned, consulting `clarus_core_probe` before switching parameter 9 (`eciLanguageDialect`) on inline language changes. Inline annotations keep user voice numbers (`clarus_vstate_relang`) relative to the new dialect's presets while interrupting input recoding cleanly at the switch byte.
- **Dictionaries (`eciSetDict`):** Engine takes reference-counted ownership of dictionary handles via the ordered item queue, allowing `eciDeleteDict` safely at any time while lookups reflect the active set when each unit is analysed.

### 13.4 Delivery (`eciSpeaking`, `eciSynchronize`)

- **Eager engine creation (`eciNew`, `eciNewEx`).** Engine creation runs synchronously on the caller's thread so any missing stage/data (`CLARUS_E_NOSYS` or `CLARUS_E_DATA`) causes `eciNew` to return `NULL_ECI_HAND` immediately.
- **Worker & back-pressure.** The synthesis worker thread spawns lazily on the first input work item. The engine sink packs samples and control/mark events into a bounded ready queue (`ECI_READY_CAP = 4`), stalling the worker when full so slow callers naturally pace synthesis.
- **Event pump:** `eciSpeaking` delivers at most one queued message per call (`1` consumed, `0` re-offer after `ECI_REOFFER_MS = 30 ms`, `2` abort); `eciSynchronize` runs delivery until the instance becomes idle. `eciGeneratePhonemes` delivers L2 report chunks unit-by-unit with inline marks.

### 13.5 Stop, pause, reset, and delete

- **Stop (`eciStop`):** Increments generation, signals `clarus_core_cancel`, awaits worker idle acknowledgement, runs `clarus_core_forget` (clearing prosodic carry while leaving synthesiser noise state intact), clears pending queues, lifts pause, and schedules a resend on standard-lineage languages.
- **Pause (`eciPause`):** Toggles a delivery flag inside the ECI layer; the worker naturally blocks when the ready queue fills without informing layers below `engine.h`.
- **Reset (`eciReset`):** Stops playback, restores defaults from the atomic defaults table (except parameters 4 and 6), resets voices, drops active output buffers, and calls `clarus_core_renew` (which resets the synthesiser so the next utterance acts like a fresh instance). Callbacks, last index mark, and active dictionaries persist across resets.
- **Delete (`eciDelete`):** Refuses execution inside active calls (`in_call`), otherwise stops playback, joins the worker thread, destroys the engine, returns `< 4 GiB` slots, and frees the ECI record.

### 13.6 Process lifecycle

- **Defaults table:** Statically initialised atomic parameter defaults table (with atomic tracking for initial default dialect changes) sharing setter validation with active instances.
- **Unloading & signals:** The ELF shared library has no destructors or `atexit` handlers; worker threads mask all signals (`pthread_sigmask`) so host handlers run only on application threads; active instances do not survive across `fork()` in child processes.
