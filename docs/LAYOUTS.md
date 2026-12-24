# Building speech rules without reference trees

To change a sound, edit the [speech rules](RULES.md) and rebuild with
`zig build install`. This works without any `.clm` files. Leave the
inventories, vocabulary, dictionaries and other language data in place.
The segment program declares its own interface. Timing, pitch and targets
each have a `.layout` file alongside their rules. [Voice setup](VOICE.md)
compiles directly from shared and local settings.

A layout tells the compiler which features an output reads, how to
interpret its result and which diagnostic entry to report. For example,
the [Korean transition edit](RHYTHM.md#lengthening-a-korean-transition)
changes a length from 36 to 38 ms while keeping entry 192 of 620.
An entry identifies an input context. Several entries can use one
shared length. Edit the length in `transition.rules`. Changing a number
in a map could break traces for other users of that length.

## Where trees still run

All 15 languages build and verify with **zero CLM decision trees**.
Synthesis rejects binary tree outputs. The host tool can inspect old
packs and import old text as ordered rows for compatibility. The release
audit rejects both imported rows and outputs supplied by test answers.

In ReleaseSmall, 1,212 programs still use **1,629,285 measured guards**.
The [ordered bytecode](FORMATS.md#59-compiled-clm-layout) runs first-match
rows with shared prefixes. It preserves the input partitions of the
diagnostic maps. You can reconstruct their original binary splits from
the order of guards and answers. Neither the compiler nor the evaluator
needs branch links. The family compressor uses nesting to predict the
next instruction during packing and unpacking.

The remaining 273 model outputs use fixed values, tables or separate rule
programs. The [phone VM](SEGMENTS.md#packed-program) supplies another
16 decisions. That covers all 1,501 original speech decisions. See
[text analysis](#text-analysis) for the learned components outside CLM.

### Tracking release size

Use the same x86-64 Linux target, Zig 0.17.1 and ReleaseSmall options
as the size check. A native build may select different machine code.

```sh
zig build size-inputs -Dtarget=x86_64-linux-gnu.2.28 -Doptimize=ReleaseSmall -Dwerror
python3 -B tools/dev/check_size.py zig-out/size
```

`size-inputs` runs `check-rules` and copies the shared library, packs
and bundle report from the same build. Normal installation and release
packages omit these extra copies. The [Python check](../tools/dev/check_size.py)
reads the files without executing the target. It requires all 15 packs,
accounts for each ordered instruction and rejects decision trees. It
checks the family sums against the report, counting shared data once.

The [reviewed sizes](../tools/dev/size-baseline.json) cover four limits.
The library includes code and padding. Stored family bytes include the
separate streams. Expanded bytes cover the 45 timing, pitch and target
sections. Instruction bytes are the subset occupied by their programs.
Growth in any of these totals fails the check. Individual family changes
and stream sizes are reported separately so a saving in one encoding can
pay for an increase in another.

After verifying a smaller release, use
`python3 -B tools/dev/check_size.py zig-out/size --record tools/dev/size-baseline.json`
and review the diff. For an intentional increase, include the reason
with the change. The comparison never updates the limits itself.

### Reproducing the column weights

The [column probe](../tools/dev/probes/tune_columns.c) uses a native
static build and the actual decoder. Run it from the checkout on Linux.

```sh
zig build install -Doptimize=ReleaseSmall
cc -O2 -std=c11 -DCLARUS_RULE_VM -DCLARUS_STATIC -Isrc -Iinclude \
    tools/dev/probes/tune_columns.c zig-out/lib/libclarus-static.a \
    -lm -pthread -o zig-out/tune-columns
zig-out/tune-columns
```

Each [answer rank](FORMATS.md#counting-by-enclosing-guard) row
starts with `rank`, the three preceding shape bits as a number and
the boundary group. Each [outer guard](FORMATS.md#outer-guard) row
starts with `guard` and the opcode prefix, including the leading one.
Each English `letter` row starts with the position group and the
unary bit position capped at five. The five `word` rows cover the
drop count, first letter, further letters, continuation and extra
readings in the [shared spelling column](#shared-english-spellings).
Each Mandarin `tag` row starts with the zero-based word length group
and the code position capped at seven.
The number of bits observed and the signed coefficients follow in format order.

Starting at `(4, 4, 4, 4, 0)` for ranks, words and tags, `(4, 4, 4, 4, −4, 12, 0)`
for guards and `(4, 4, 4, 4, 4, 0)` for letters, the probe tries changes of
four, two and one. It minimizes the sum of code lengths using the
decoder's integer frequencies and replays the guard offsets in
stream order. A star and a nonzero exit status flag differences
or a row with no observations.

The 15-language build uses 4,224,598 rank bits, 9,129,904 guard
bits, 1,308,550 letter bits, 2,127,900 word bits and 1,241,419 tag bits
in this search.
A subset or a change to the language data can give a different fit.
The coefficients belong to the compressed format. Keep those for
existing streams and compare the size and speed of any new encoding
before assigning it a separate flag. The probe never edits a pack or
a source file.

### Comparing speech on the language cases

Run [compare_cases.py](../tools/dev/compare_cases.py) from the
checkout that supplies the test inputs. Give it two Linux installation
prefixes or two native shared libraries. It checks the language tag
after opening each engine so a missing locale cannot silently fall
back to a related one.

```sh
python3 -B tools/dev/compare_cases.py work/baseline zig-out
python3 -B tools/dev/compare_cases.py work/baseline zig-out --mode varied
python3 -B tools/dev/compare_cases.py work/baseline zig-out --mode marked --language ja-JP
```

Each row supplies text from the first field of a language's
`cases/*.tsv`. The reader decodes the language's bytes, applies the
file's `!set` directives and keeps the original filename and line
number for reporting differences. The unit tests check the expected
readings in the remaining fields.

The normal run uses the default voice. The longer `varied` run
cycles through eight voices and five sample rates, changes the
speaking rate and switches wideband synthesis on and off. The
`marked` run uses the same settings and streams each input in two
parts with a numbered mark between them. The split moves back to a
character boundary when it falls inside a UTF-8 character.

The two engines must produce the same events in the same order,
including sample block boundaries, every signed 16-bit sample, event
offsets, mark IDs, names, phonemes and the eight mouth parameters.
Each inserted mark must arrive exactly once. These are the totals
for all 15 languages between `79d38a6` and `242cf87`. Omit
`--language` from the last command to run every marked case.

| Mode | Matched inputs | Sample bytes | Events including audio blocks |
|---|---:|---:|---:|
| Normal | 4,836 | 126,729,284 | 1,871,327 |
| Varied | 4,836 | 176,488,506 | 1,107,454 |
| Marked | 4,836 | 192,956,758 | 1,182,253 |

### Measuring several engines in one process

The [Linux benchmark](../tools/dev/bench_speech.py) normally starts
a fresh process for each language. Use `--together` to keep all the
selected engines open while measuring speech and memory. This counts
resident pages shared between related locales once. Use an available
CPU on the test machine.

```sh
taskset -c 10 python3 -B tools/dev/bench_speech.py work/baseline zig-out --together --rounds 12 --repeats 20
python3 -B tools/dev/bench_speech.py work/baseline zig-out --together --language en-US --language en-GB
python3 -B tools/dev/bench_speech.py work/baseline zig-out --after ja-JP --language ja-JP
```

In the first two commands, `init_ms` covers opening every engine in
order. After one warm-up pass, `pass_ms` measures speaking one
sentence per engine, averaged over the requested repeats. The last
command opens a Japanese engine, frees it and measures a second one
while the language data is still loaded. Each round rotates the build
order. The report gives medians across fresh processes.

Both timings use CPU time and exclude loading the shared library.
The anonymous memory columns measure growth from just before opening
the requested engines to just after opening and after speaking.
File-backed pages and temporary peaks are outside these measurements.
Every engine must report the requested locale, including the engine
opened with `--after`.

To time the first use of a voice, run both of these commands.

```sh
python3 -B tools/dev/bench_speech.py work/baseline zig-out --language en-US --startup
python3 -B tools/dev/bench_speech.py work/baseline zig-out --language en-US --list-voices
```

`first_ms` measures the first complete sentence, or the first pass
through all requested engines with `--together`. The second command
also visits every built-in voice before opening the engines. It reports
the number of voices, the CPU cost of that visit and the growth in
anonymous memory after listing. The list includes every locale in the
build, including those outside `--language`. The memory columns all
use the same starting point, just before listing.

`startup_ms` adds listing (if requested), opening and first speech in
each process, excluding the memory measurements and any prior engine
opened with `--after`. The median of these sums can differ from the
sum of the individual medians. A library that opens packs while listing
voices can spend very little time inside `clarus_engine_new` afterwards.

### Release measurements

The 15-language Linux package at `242cf87` contains a **7,993,352-byte
shared library**. The [size check](#tracking-release-size) uses that
x86-64 GNU 2.28 target. The native x86-64 Linux comparison uses the
same Zig 0.17.1 and `-Doptimize=ReleaseSmall -Dwerror`, with no C
compiler on the search path. Both comparisons start at `79d38a6`.

| Bytes | Before | After | Saved |
|---|---:|---:|---:|
| Packaged shared library | 8,977,736 | 7,993,352 | 984,384 |
| Native shared library | 8,988,296 | 7,997,528 | 990,768 |
| Native static archive | 10,085,232 | 8,904,712 | 1,180,520 |
| Stored family data | 8,014,700 | 7,051,886 | 962,814 |
| Compressed instruction streams within family data | 3,099,014 | 2,892,104 | 206,910 |
| Expanded family data including dictionaries | 45,200,536 | 25,785,632 | 19,414,904 |
| Expanded timing, pitch and targets | 8,066,956 | 5,847,420 | 2,219,536 |
| Instructions within the 45 expanded sections | 4,269,107 | 2,988,683 | 1,280,424 |
| Lookup indexes within those sections | 840,680 | 459,572 | 381,108 |
| Embedded checks within those sections | 459,162 | 168,607 | 290,555 |
| Editable `.rules` and `.layout` files | 120,642,674 | 120,564,890 | 77,784 |

Stored and expanded sizes describe different representations of
the same data. The family saving includes 369,697 bytes in English,
308,675 in Japanese and 137,340 in Mandarin. It excludes the
2,453-byte [shared directory](#sharing-embedded-section-directories).
The native library also has 316 relative relocations, down from 1,192.

The compiler chooses [tables, deltas, sparse exceptions or arithmetic](#choosing-between-answer-tables-and-arithmetic)
for groups of answers and [short codes](#shorter-codes-for-frequent-comparisons)
for frequent comparisons. Timing now uses 1,018,609 instruction
bytes, pitch 448,125 and acoustic targets 1,521,949. The 1,212 programs
retain all 1,629,285 measured guards. A smaller encoding alone does
not make those conditions easier to edit.

In the editable source, 183 duration answers use [shared adjustments](RHYTHM.md#sharing-a-timing-adjustment)
and 8,217 glides use [shared endpoints and midpoints](BANDS.md#full-and-half-glides-for-one-vowel).
For example, one edit can now change 30 Japanese vowel lengths under
the same stress condition, six Brazilian Portuguese fricative
transitions or both Finnish `o` glides. The changes preserve
the numbered contexts used for diagnosis. On the [measured paths](#how-often-synthesis-needs-the-distinctions)
only 0.19% of comparisons lay in regions returning a single value.
Skipping whole unnecessary lookups saved more comparisons there.

The [English spelling experiment](#text-analysis) stays in the developer
tools. On 58,842 reserved spellings the explicit rules matched a listed
reading in full for 34.14% of US and 35.42% of British words. The
network reached 72.60% and 80.37%. Both English locales retain the
network for words that need it.

#### Startup and resident memory

These are medians of 12 rounds on one CPU per comparison, with 20
warm repeats per round. Each build ran in a fresh process. With
[all 15 engines open](#measuring-several-engines-in-one-process),
anonymous memory after speech fell by **20,004 KiB (38.4%)**.
Opening the engines required **706.49 ms more CPU time (46.3%)**.

| One process | Before | After |
|---|---:|---:|
| Open all 15 engines | 1,526.64 ms | 2,233.13 ms |
| Warm pass through 15 sentences | 74.21 ms | 72.77 ms |
| After opening | 52,068 KiB | 32,064 KiB |
| After speaking | 52,076 KiB | 32,072 KiB |

Without `--together`, each row below comes from processes opening
just one locale. The library shares data in a process, so adding
these rows would double-count some allocations. Small time and
resident page differences vary with machine load and allocator state.

| Locale | First open, ms | Warm sentence, ms | After speech, KiB |
|---|---:|---:|---:|
| ja-JP | 359.60 → 385.98 | 5.83 → 5.13 | 22,768 → 10,244 |
| fi-FI | 208.63 → 339.88 | 7.64 → 7.04 | 2,316 → 2,136 |
| pt-BR | 124.66 → 198.95 | 5.98 → 5.91 | 1,172 → 932 |
| en-US | 165.76 → 312.43 | 4.25 → 4.43 | 5,048 → 3,204 |
| en-GB | 158.51 → 322.24 | 3.02 → 3.07 | 4,724 → 3,128 |
| zh-CN | 166.28 → 214.25 | 7.43 → 7.25 | 6,268 → 3,668 |
| zh-TW | 166.74 → 214.21 | 7.52 → 7.25 | 6,256 → 3,656 |

First use pays for decoding. With the same locale already loaded,
opening a second engine took 0.027 to 0.049 ms at `242cf87` across
Japanese, Finnish, Brazilian Portuguese, US English and mainland
Mandarin (ten rounds each). In a separate ten-round test alternating
the two packaged Speech Dispatcher modules on one CPU, the median
time to the first line of `LIST VOICES` rose from 1.402 to 1.986
seconds. Asking again took 0.042 ms in both builds. Every reply
listed the same 120 voices.

#### Checks for this release

* The [release comparison](#provenance-and-reproducibility) matched
  all 45 ordered sections after resolving their encodings. The other
  257 sections matched byte for byte, excluding manifests. All 15
  diagnostic dumps matched. The layouts retain 1,630,417 reachable
  entries and 378 reserved numbers. The host audited 195 archived
  packs from formats 5 through 15.
* The native build and unpacked Linux distribution each matched
  576 voice cases against the corresponding baseline, including
  47,459,046 WAV bytes and 853,527 event bytes. The native build
  also matched [14,508 language case comparisons](#comparing-speech-on-the-language-cases).
  The undefined-behavior checks covered the normal 4,836 cases,
  the voice sweep and 150 stage traces.
* The default, `-Dprocedural` (7,998,680 bytes) and
  `-Dfuse-rules=false` (10,647,400 bytes) builds each matched all
  150 stage traces, 15 recordings and 576 voice cases. Four smaller
  installations matched another 192 voice cases and 60 traces.
* The x86-64 Linux distribution passed all 208 tests with ECI and
  Speech Dispatcher. All 91 Python tests passed with a native install.
  A clean source build without `.clm` files or `tests/expected`
  reproduced the native library and `rules.txt` byte for byte.
  The static archive embeds Zig cache paths for the object names.
  Across three installation prefixes the archives matched after
  normalizing those paths in the archive name table.
  The public headers and all 39 exports are unchanged. Recompile
  tools using the [private name arrays](#names-and-phrase-codes).
* Under QEMU, Linux x86 (8,024,212 bytes) and AArch64 (7,987,920)
  matched all 150 stage traces and 15 recordings. The Linux 7.3.9
  kernel self-test matched all five speech hashes. A separate
  [Speakup run](../port/linux-kernel/tests/scenarios/features.script)
  through the last synthesizer switch returned index 5, closed the
  audio device on handover and resumed playback after takeback.
  The run ended before the panic test.
* The Windows DLL (8,172,544 bytes) and UEFI archive (8,923,176)
  were cross-compiled only. The NVDA driver test ran on the host.

### Earlier release measurements

The all-language shared library fell by **509,232 bytes (5.36%)**
from `7b99f18` to `1cb3ff5`. These are x86-64 Linux builds with Zig
0.17.1, `-Doptimize=ReleaseSmall -Dwerror` and no system C compiler
on the search path. Both have zero CLM trees.
The [commands below](#how-much-is-still-measured) reproduce the
builds, pack audit and speech comparisons.

| Bytes | `7b99f18` | `1cb3ff5` | Saved |
|---|---:|---:|---:|
| `libclarus.so.1.0.0` | 9,497,528 | 8,988,296 | 509,232 |
| Family data in that file | 8,456,765 | 8,014,700 | 442,065 |
| Code, tables, ELF metadata and padding | 1,040,763 | 973,596 | 67,167 |
| 45 expanded timing, pitch and target sections | 11,203,284 | 8,066,956 | 3,136,328 |
| Instructions in those sections | 6,119,021 | 4,269,107 | 1,849,914 |
| Lookup indexes | 1,222,692 | 840,680 | 382,012 |
| Categorical sets and their maps | 2,063,056 | 857,046 | 1,206,010 |
| Editable `.rules` and `.layout` files under `lang/` | 122,935,851 | 120,642,674 | 2,293,177 |

Expanded bytes describe what an engine can read after decompression.
Do not add them to the stored sizes. For example, 961,303
comparisons now fit in one byte. Reusing local answers saves space
in the instructions but adds 396,432 bytes of answer lists. The
separate compressed instruction streams grew from 2,661,303 to
3,099,014 bytes because they now also carry 142,293 masks. A further
378,324 bytes store the English spelling weights. The remaining
4,537,362 family bytes are in the shared LZMA streams.

Japanese (2,233,488 bytes), English (1,642,526) and Mandarin
(1,463,940) together account for two thirds of stored family data.
Finnish has the largest instruction stream, 654,332 of its 723,590
bytes. These totals include both locales where applicable. Trying
all 12 supported LZMA literal and position settings independently
on each family saved at most 5,318 more bytes in total. The compiler
keeps one setting for filtered data to avoid repeated compression.

The static archive fell from 10,612,380 to 10,085,232 bytes. The
shared library has 1,192 relative relocations, down from 3,781.
Use `stat -c %s` on the installed files and `readelf -rW` on the
shared library. To reproduce the source totals, sum the byte sizes
in `git ls-tree -rl REV -- lang` for the two suffixes.

#### Time and memory

The [Linux benchmark](../tools/dev/bench_speech.py) alternated builds
on one core, with six fresh processes per build and language. Each
opened one engine, warmed it up and spoke the same sentence 12 times.
The table sums the 15 per-language medians. Opening measures CPU
time after loading the library. Memory is the increase in anonymous
resident pages. The sums compare independent runs, so they cannot
predict the footprint of a process keeping 15 engines open.

| Measurement | `7b99f18` | `1cb3ff5` | Reduction |
|---|---:|---:|---:|
| Open one engine per language | 2,443.28 ms | 1,760.51 ms | 27.94% |
| Speak one warm utterance per language | 77.94 ms | 73.39 ms | 5.84% |
| After opening | 71,988 KiB | 62,024 KiB | 13.84% |
| After speaking | 80,604 KiB | 68,512 KiB | 15.00% |

Italian was the exception for memory after speech, rising from
612 to 1,100 KiB. Japanese still had the largest footprint at
22,768 KiB and the longest first use at 351 ms.

With related locales, some work now waits until a second locale
is requested. For example, the first US engine fell from 295.30
to 165.74 ms, while British English opened after US English rose
from 13.55 to 95.19 ms. Use `--after en-US --language en-GB` to
measure the second opening separately. In both orders for each of
English, Spanish, French and Mandarin, the sum of the two opening
medians fell. In a separate five-process test of the Linux Speech
Dispatcher package, the first `LIST VOICES` reply took a median
1.49 seconds. That build opened all locales. A second request in
the same process took 0.05 ms to start returning the same 120 voices.

Replaying all 45 instruction streams on a single core also helped
separate small timing differences from repeatable gains. Storing
the two count transitions together took 650 ms, keeping the decoder
state local to a symbol took 640 ms and skipping the move of an
already first answer took 642 ms. The existing decoder took 633 ms.
These are medians of seven interleaved rounds, three runs per round.
All four decoders reproduced the original columns.

#### Verification across builds

A clean build without `tests/expected` or any `.clm` files produced
the same library and `rules.txt` byte for byte. The public headers
and all 39 dynamic exports match `7b99f18`. The host compiler audited
120 archived packs covering formats 5 through 12. It can still
explain a decision in older packs with trees, which fail the release
audit as intended.

Keep the two build caches and the logs from `check-rules`. With
`7b99f18` built in a separate directory called `../prior`, run
these checks from the newer checkout.

```sh
python3 -B tools/dev/compare_packs.py --compare-release --reference-root ../prior ../prior/fused.log fused.log
python3 -B tools/dev/compare_stages.py ../prior/zig-out/fused zig-out/fused
python3 -B tools/dev/compare_speech.py ../prior/zig-out/fused zig-out/fused --voice-sweep
```

The [pack comparison](../tools/dev/compare_packs.py) matched all
1,629,285 guards and 1,630,497 ordered answers, 270 tables, 278
companion outputs and 7,983 embedded checks. The other 257 sections
outside the manifests matched byte for byte. A separate [layout
check](RULES.md#comparing-every-reachable-entry) preserved all
1,630,417 reachable diagnostic entries and the 378 reserved numbers
for unreachable cases.

The default, `-Dfuse-rules=false` and `-Dprocedural` builds each
matched 576 voice cases against the baseline, including 47,459,046
bytes of audio files and 853,527 bytes of events. All 150 stage
traces and the 15 corresponding recordings matched too. The shared
library took 11,413,416 bytes with fusion disabled and 8,986,264
bytes with `-Dprocedural`.

The x86-64 Linux distribution passed all 208 tests with ECI and
Speech Dispatcher enabled. All 43 Python tooling tests passed.
Linux x86 and AArch64 repeated the stage checks under QEMU.
The Linux 7.3.9 x86-64 kernel build matched all five [self-test
hashes](../port/linux-kernel/tests/expected-selftest.txt) under QEMU.
Windows and UEFI were cross-compiled only. The NVDA driver test ran
on the host. The NVDA CMake data generators reproduced all 302
program and data sections from the Zig build on Linux. Different
input file ordering changed the manifests.

#### Record directories

The largest of the 45 ordered sections has 64,356 signed 16-bit
values in its record pool. Format 12 uses 16-bit offsets in the
28 sections that have both six-byte masks and pooled records.
This covers 54,139 of 55,093 records. The remaining 954 are in
the two format 8 sections. Direct indexing still takes two loads
to find the start and length of a record. Larger custom pools
keep the earlier directory.

Compared with `d99fbf8`, the ordered sections fell from 8,175,252 to
8,066,956 expanded bytes including padding. The library went from
9,037,768 to 9,037,544 bytes. The stored deltas are the same in
both formats. The small change in file size includes the effects
of compressing different section headers. The independent
`tools/dev/compare_packs.py --expand-offsets` check restores all
302 sections byte for byte.

#### Code size in the language front ends

Full and thin link-time optimization increased the native x86-64 ELF
library by 84,272 and 89,856 bytes against `79a79c4`. Turning off
function inlining across the whole engine saved 32,320 bytes but
summed warm CPU rose from 79.35 to 176.93 ms in four paired rounds
with 15 repeats. The biggest costs were in synthesis. Most of the
space saving came from the language front ends.

For ELF ReleaseSmall without sanitizers the [build](../build.zig)
now limits inlining in those front ends to explicit hints and
disables automatic loop vectorization there. It also permits
omitting frame pointers in these size-optimized ELF builds, which
already omit unwind tables. Use a build with frame pointers for
stack sampling. The installed archive groups functions from each
language source file in one text section to reduce section metadata.
Linking that archive can keep unused helpers from the same file.
The shared build still discards them individually.

The shared library went from 8,358,360 to 8,319,576 bytes and the
static archive from 9,469,124 to 9,238,988. All family data stayed
identical. Seven paired rounds on one CPU with 16 repeats gave
2,219 to 2,153 ms summed first-use CPU and 77.25 to 74.30 ms warm.
All 576 voice cases, 150 stage traces and five kernel speech hashes
matched. All seven public API tests also passed when linked directly
against the installed archive. A Finnish-only archive and the two
all-language archives produced the same 39,468 samples for a Finnish
sentence containing a number.

#### Sharing embedded section directories

The 15 headers used to repeat the complete section directories,
including names like `model/pitch` and schemas shared across languages.
The compiler now compares the inline size with a separate
[directory chunk](FORMATS.md#31-embedded-language-families) using
zero, one or two literal context bits. It verifies the complete decoded
bytes before using it. Resolving this chunk before a family preserves
the option to delay sections used only by the other locale.

The 317 directory entries took 12,680 bytes inline and 2,453 bytes
compressed. The decoded directory occupies 12,680 bytes in the
process cache until release. Family totals still exclude directories.
Against `14b9871`, the native library went from 8,026,984 to
8,017,000 bytes. Six paired rounds on one CPU under concurrent
load gave 2,684 to 2,608 ms summed first-use CPU and 75.51 to 73.41 ms
warm. Opening all locales in forward and reverse order across a cache
release yielded 64,406,432 identical directory and section bytes.
All 302 expanded sections, 15 diagnostic dumps, 576 voice cases,
150 stage traces and five kernel hashes matched.

#### Japanese morae

The [kana table](../lang/ja/src/kana.c) groups each row by onset
and vowel. Hiragana uses the same rows after conversion to katakana.
A small kana carries a flag so the following glide or vowel can
combine with the preceding sound. The table stores phoneme slots.
Opening the language resolves each name once in the inventory.
This replaced searches for kana and consonants and removed 30
relative relocations. The shared library went from 8,319,576 to 8,317,624 bytes.

The previous and new converters agreed before and after resolving
doubled consonants on 1,005,136 probes, including every triple
in U+30A0 through U+30FF, and on all 425,189 dictionary analyses
using both UTF-8 and compact readings. The [Japanese tests](../tests/unit/t_ja_text.c)
cover glides, doubled affricates, long marks, independent and fused
small vowels, and a two-mora reading with just one slot left.

#### Korean numerals and counters

The [number reader](../lang/ko/src/num.c) uses one position rule
inside each group of four digits. A leading 만 omits 일, while
일만 after a higher group keeps it. The native numbers share the
noun forms, with short forms for one through four and twenty before
a counter. The reader and the unit splitter now share a single
particle list. A counter permits a particle followed by punctuation.
The splitter requires the particle to end the text it receives.

The shared library fell from 8,317,624 to 8,313,768 bytes with
108 fewer relative relocations. The old and new readers agreed on
460,000 number readings, 50,472 boundary probes and 172,480 spans,
including syllable flags and consumed lengths. The [Korean tests](../tests/unit/t_ko_text.c)
check the group boundaries, short forms and both particle contexts.

#### German prefixes and stress

The [word divider](../lang/de/src/morph.c) and the [stress rules](../lang/de/src/word.c)
share the seven inseparable prefixes. The stress rules still require
a vowel in the stem once the ending is removed. In *entgehen* the
first syllable is unstressed, while *gehen* keeps the stress on *ge*.
Short spellings of onsets, inflections, stems and word classes are
stored inline. The library fell from 8,313,768 to 8,308,840 bytes
with 169 fewer relative relocations.

The word reports and syllable traces matched for all 49,899 pieces
in the German morphology table, each in four contexts, and for
77,028 additional prefix and onset probes. The latter include all
65,536 pairs of bytes after *be* and all pairs of lowercase ASCII
letters after 17 other prefixes. The [word tests](../tests/unit/t_de_word.c)
include both genuine and apparent prefixes.

#### Finnish number endings

Seven [case endings](../lang/fi/src/num.c) now cover the text
following a number, a bare ending after a colon and the inflection
of *osa* in a fraction. The same row matches final *a* and *ä*.
An illative after a colon takes a doubled vowel or *h* followed
by a vowel before *n*. A following noun uses the doubled vowel
test. Bare endings always select the cardinal form.

The shared library fell from 8,308,840 to 8,306,840 bytes, including
inline word classes and letter names. With and without the Finnish
character table, the previous and new readers agreed on every byte
string through length three as a bare ending. The comparisons also
covered longer invalid inputs and 10,701,840 cases of a following
word, including ordinals and abbreviations. The [Finnish tests](../tests/unit/t_fi_word.c)
include both vowel harmonies and invalid endings.

#### Sharing spellings across readers

The [French clitic spellings](../lang/fr/src/word.c) now serve both
tokenization and pronunciation. The [Spanish number reader](../lang/es/src/num.c)
uses one list of arithmetic operators to continue a number and read
a sum. Short class names and endings in both readers, Italian and
Brazilian Portuguese now sit in their rows. The library fell from
8,306,840 to 8,302,216 bytes with 156 fewer relative relocations.

The old and new code agreed on 35,466 clitic probes and 7,296
pronunciations including liaison, across both French locales.
The Spanish comparison covered 524,288 tokens and 1,310,720
operator positions across both locales, including spaces around
an operator and mismatched case in time markers.

English heteronym spellings now name the reading they select.
The [binary search](../lang/en/src/homograph.c) uses these rows
directly. Phrase categories, endings and operator names also sit
inline. The library fell to 8,299,288 bytes with 118 fewer relative
relocations. All 15,106 English spelling comparisons matched,
as did 76,437 heteronym key probes and 16,908,288 checks of
operator lengths and spoken names.

#### Sharing date fields

The letters after `date` in the [reader names](../src/base/sayas.c)
give the positions of day, month and year. The annotation lexer,
SSML translator and English, German and French number readers now
use the same 11 spellings. SSML takes only the eight multi-field
forms. Each language keeps its own validation and reading order.
For example, French expands a two-digit year in a complete date
but reads it literally when only a month and year are present.

Against `bb53cf4`, the native library fell from 8,001,112 to
7,999,144 bytes and the pinned Linux build from 7,997,016 to
7,995,064. Across five locales, 85 additional annotation and SSML
comparisons matched all 26,921,334 WAV bytes and 750,104 event
bytes, including invalid fields and short years on both sides
of the 29/30 cutoff.

Storing the SSML element, entity, language and prosody names
inline removed another 53 relative relocations. Empty pitch and
rate fields indicate that a keyword does not apply to that setting.
Against `f81deb8`, the native library fell to 7,997,608 bytes and
the pinned Linux build to 7,993,528. The attribute parsers matched
under sanitizers, including 913,952 language tags formed from two
pairs of ASCII letters and either supported separator.

#### Mandarin reading cues

The [Mandarin reader](../lang/zh/src/lex.c) now groups actual characters
by their role in segmentation, compound pronunciation and accent.
The cue for 行 in 银行 can occur anywhere in the word. The cue for
重 in 重复 must immediately follow it at the start of the word.
The rows use the dictionary's numbered Pinyin. In 因为 the second
syllable is spoken with a neutral tone but keeps lexical tone 2.
In 行为 it keeps both. The existing original-script match for
U+9ACF (髏) is preserved. Its former comment named U+9AEE (髮),
a discrepancy for a separate pronunciation review.

In a comparison with `fcd8d81`, both locales agreed on 10,283,842
character readings, including every position of the 348,974 dictionary
words per locale and combinations of surrounding characters and word
classes. Segmentation, word accents and stress exceptions matched.
The two number groups agreed on all Unicode code points. Twenty
[mainland](../lang/zhcn/cases/report.tsv) and
[Taiwan](../lang/zhtw/cases/report.tsv) regression cases capture the
old output. The native library fell from 8,143,592 to 8,138,888 bytes.
In 13 paired rounds on one core, first use went from 212.1 to 212.4 ms
for zh-CN and 206.2 to 205.5 ms for zh-TW. Warm medians were 7.81 to
7.68 and 7.60 to 7.54 ms. Resident memory was unchanged.

#### Resolving timing names once

The [duration stage](../src/model/dur.c) looks up 21 names when
the engine opens a language. Twelve outputs are required. The rest
can be absent. Each byte stores the output number plus one, with zero
for an absent output. A new model, an unbound caller or an output
number above 254 uses the original search. Entry numbers and rule
evaluation are unchanged. The English model used by the first
Polish voice now gets the same bindings as a directly opened voice.

On x86-64 each language view grew by 32 bytes including alignment.
The first prototype added 352 bytes to the library. Keeping one
copy of the output lookup and speed accessor, reusing the constant
reader for the speed unit and storing the Polish weak words inline
brought the library from 8,299,288 down to 8,298,280 bytes.

Counting calls to `clarus_clm_find` for the active timing program
while speaking the 15 benchmark sentences gave 3,738 before and
zero after, across 211 calls to time a syllable or pause. In a
separate run without the search counter, process CPU time inside
those two functions fell from 2.321 to 2.160 ms. Total warm CPU
went from 64.38 to 63.47 ms. These are medians of 13 alternating
pairs with 16 repeats per sentence on the same core, using the
installed static archive and null audio handler.

#### Names and phrase codes

Storing feature names, locale metadata and voice labels inline
removed 469 relative relocations on x86-64 Linux. The shared library
went from 9,061,320 to 9,049,624 bytes. The feature lists check
the size of every spelling including its terminator at compile time.

Five readers now bind their phrase codes from fixed-width keys and
field offsets. French uses six one-byte offsets per phrase kind to
reuse categories that the reader already resolved. The library fell
to 9,037,768 bytes and the relative relocation count from 2,552 to
2,092. These changes leave the packs intact.

The 62 frame columns, 22 anchors and 26 English word classes also
fit in fixed-width slots. Tests check termination and lookup of every
name. Against `34929c4`, relative relocations fell from 492 to 405,
the native library from 8,003,656 to 8,001,112 bytes and the pinned
Linux build from 7,999,560 to 7,997,016. The host and the engine
still report the same names. Rebuild tools that use the private
frame and word-class headers alongside the library.

The compiler sorts category rows by column and then name. The loader
checks that the keys strictly increase before using binary search.
Unordered or repeated keys still use the first matching row. To time
the lookup, open each language and copy the column and name of each
row to terminated buffers. Call `clarus_langdata_code` in row order,
checking the result each time. With 2,500 passes over all 590 keys
per round on one CPU, the median of seven rounds fell from 257.7
to 87.5 ns per lookup. This measures the lookup alone.

Short spellings in the German, English, Finnish, French, Korean
and Mandarin readers now sit in their rows. Finnish compound stems
show the split between the two parts. Korean phrase cues compare
Hangul syllables directly with the reader's code points. Two more
English groups moved into `cues.rules`. Together these edits removed
829 relative relocations and cut the library from 9,017,464 bytes
at `db288cf` to 8,993,208. Family storage stayed at 8,014,700 bytes.

Six readers now share the three decimal places and thousands rule
for [Roman numerals](../src/text/roman.c). French retains its
different treatment of spellings such as `IVI`. Moving 57 English
labels into `cues.rules` and sharing the grammar cut another 4,912
bytes. The [grammar test](../tests/unit/t_roman.c) checks all 3,999
standard spellings against a separate writer. A comparison of 11,053
inputs in ten locales covered the labels, lowercase, malformed
numerals, possessives and the words around a numeral.

#### Six-byte sound sets

Each ordered section uses at most 16 of the 32 upper category bits.
[Format 11](FORMATS.md#59-compiled-clm-layout) gives these positions
local numbers and keeps the lower 32 bits direct. In the 43 sections
with a large guard dictionary, this reduces storage for sound sets
across the build from 1,140,800 to 857,046 bytes including the maps.
Expanded sections fell from 8,458,960 to 8,175,252 bytes. The shipping
library fell by 224 bytes to 9,107,832. Use
`tools/dev/compare_packs.py --expand-slim` with the build logs from
`4477b40` and the new build to reconstruct the former mask tables.

Five paired rounds with 15 warm repeats gave 1,774 to 1,761 ms summed
first-use CPU and 75.88 to 75.75 ms warm CPU. Warm anonymous memory
across independent locales fell from 68,860 to 68,580 KiB.

#### Packing active categories

[Format 15](FORMATS.md#59-compiled-clm-layout) chooses the mask width
once for each section with at least 256 sets. The compiler counts the
active categories and compares the packed bytes plus a 64-byte map
with six bytes per set plus a 32-byte map. In 28 sections, 125,959
sets took 25 to 47 bits each. Japanese timing and acoustic targets
both need only 25. Set IDs, instructions and diagnostics stay the same.

The [compiler](../tools/datac/kind_model.c) counts pairs of categories
in up to 65,535 sets. It tries each active category first, then adds
the category with the strongest association to its four most recent
neighbours. Squared correlation rewards both frequent agreement and
mutual exclusion. This helps the existing compressor predict a bit
from nearby bits. Synthesis needs only the finished map.

Compared with `75271a4`, the masks and maps fell from 857,046 to
716,837 bytes. With alignment, expanded sections fell by 140,200
bytes to 7,636,196. Keeping categories in numeric order raised stored
family size from 8,004,691 to 8,006,119 bytes. Reordering them brought
it down to 7,996,940 bytes. The release library fell from 8,979,944
to 8,972,824 bytes.

Four interleaved rounds with ten warm repeats gave 2,062 to 2,077 ms
summed first-use CPU and 85.97 to 83.80 ms warm CPU. Warm anonymous
memory across separate locale processes fell from 69,276 to 69,054 KiB.
In a separate pinned replay of 155,039 lookups from the sample sentences
in all voices, median CPU time went from 378 to 372 ns per call.
The small timing differences are within the variation between runs.

Use `tools/dev/compare_packs.py --expand-sounds OLD.log NEW.log` to
rebuild the previous masks and compare all 302 sections. All 15 model
dumps, 576 voice cases and 150 stage traces matched.

#### Decoding the instruction streams

The rANS decoder limits both bit frequencies to at least two. A
single unsigned range check keeps the corrections off the usual
path. Replaying all 45 sections with the size-optimized decoder
took 640 ms versus 703 ms before this change. A branchless refill
and extra inlining of the symbol loop were slower. In five
interleaved rounds with 15 warm repeats, first-use CPU summed over
the languages fell from 1,833 to 1,762 ms. Warm CPU went from
74.91 to 74.63 ms. The library grew by 64 bytes. All packed bytes
were unchanged.

After adding the guard and answer predictors, profiling all 45
sections showed that updating the rANS state and converting scores
to frequencies each took about a tenth of decode time. Each complete
block of 4,096 states contributes the same number of zero bits.
Computing that product before selecting the bit lets the decoder
use it for either rank. Scores outside the odds table still saturate.

In 12 interleaved rounds pinned to one CPU, replay and comparison of
the six columns and masks took 1,095.69 ms at `4c60577`, 1,071.15
with the common product and 1,054.29 with a branch hint on the
rare score clamp. The median paired saving was 38.71 ms. A two-sided
table reached 1,047.14 ms but needed another 704 bytes in the small
dictionary decoders. Keeping the original table brought the native
library from 7,997,608 to 7,997,528 bytes and the pinned Linux build
from 7,993,528 to 7,993,352. The 45 streams reproduced every byte
under sanitizers. The new calculation agreed with the original for
every slot and nonzero split at five block numbers, including both
ends of the decoder range.

#### Common comparisons and feature slots

The 104 common comparisons are numbered by feature, then operator,
then operand. Compared with ordering by operator first at `79b02d9`,
this cut the separate streams by 1,921 bytes to 3,099,014 and reduced
the library by 1,232 bytes to 9,036,312. The instruction counts and
expanded sizes were unchanged. Repeating the selection of comparison
and feature slots up to six times produced exactly the same sections
as one pass. The compiler keeps the single pass.

In 43 of 45 sections, [format 10](FORMATS.md#59-compiled-clm-layout)
raises the number of one-byte comparisons from 32 to 104 per section.
The other two use format 8. Across all sections, **961,303** guards
now occupy one byte each. Seven local feature slots per comparison
operator keep most other guards from needing a separate feature byte.

Compared with `fd67f9e`, instruction bytes fell from 4,842,941 to
4,269,107. With extra tables and padding, expanded sections fell from
9,019,372 to 8,458,960 bytes. The library fell from 9,117,960 to
9,108,040 bytes. Use `tools/dev/compare_packs.py --expand-dense`
with both build logs to select the old 32 guards independently,
rebuild the program offsets and compare every section byte for byte.

Five interleaved rounds with 15 warm repeats on the first implementation
gave 1,870 to 1,819 ms summed first-use CPU and 74.12 to 74.55 ms
summed warm CPU. Warm anonymous memory across independent locale
processes fell from 69,368 to 68,860 KiB.

#### Sharing diagnostic inputs

The 45 rule sections include 7,983 checks with 191,545 input values.
In 7,429 cases the list of positions matches the preceding check.
[Formats 13 and 14](FORMATS.md#59-compiled-clm-layout) reuse that list
and can also refer to earlier values. Each check keeps its own output,
answer and entry. The evaluator reads the shared inputs only during
validation and self-checks. Synthesizing a sentence requires no
expansion of the vectors.

Against `3fb164d`, unpadded check bytes fell from 459,162 to 168,607.
The sections went from 8,066,956 to 7,776,396 bytes. The eleven stored
families shrank by 10,018 bytes and the native shared library by
8,400 bytes to 8,979,944. Applying the change only to sections with
local answer lists yielded a 592-byte smaller library but cost 30,328
more expanded bytes. We kept the savings in memory for the two
smaller pitch sections as well. A trial omitting zero inputs with a
bitmap took more space than sharing repeated vectors. Encoding the
changes from the preceding input increased the compressed size.

Run `tools/dev/compare_packs.py --expand-checks OLD.log NEW.log` to
restore the literal inputs before comparing sections. All 302 data
sections and all 15 `--dump PACK --as model` listings matched. The
576 voice cases and 150 stage traces also matched the build at
`79d38a6` byte for byte.

#### Sharing repeated answers

[Format 9](FORMATS.md#59-compiled-clm-layout) gives repeated results
short local IDs in groups of 1,024 instructions. In 43 of 45 sections
the savings cover both the list of values and its directory. The other
two keep literal answers. Compared with `a1aa170`, instructions fell
from 6,119,023 to 4,843,195 bytes. The new lists cost 396,432 bytes.
Total expanded size fell by 879,392 bytes to 9,021,076. Run
`tools/dev/compare_packs.py --expand-answers` on both build logs to
recreate the original literals and positions in all 302 sections.

The loader rebuilds lists from the existing compressed literals with
about 4 KiB of temporary heap space. Encoding the IDs directly loses
repetitions at group boundaries. Trials of per-output ranks, sparse
dictionaries and biases also increased compressed size. The retained
encoding kept all 3,115,028 bytes of instruction streams at the same
size. The library grew by 1,504 bytes to 9,426,056.

In five interleaved rounds with 15 warm repeats, first-use CPU time
summed over the languages rose from 1,984.9 to 2,025.8 ms and warm
CPU time went from 75.35 to 75.52 ms. Summed anonymous memory across
15 independent loads fell from 73,932 to 72,956 KiB.

#### Page index and lookup

[Format 8](FORMATS.md#59-compiled-clm-layout) keeps the 32-instruction
blocks and shares one absolute offset across 16 blocks. The index
shrank from 1,222,692 to 840,680 bytes. All 45 ordered sections fit,
including the Brazilian Portuguese targets, which reach a prefix of
32 inside one block. The two depths stored for that block still fit
five bits. The sections together take 9,900,468 bytes. Run
`tools/dev/compare_packs.py --expand-pages` with the format 7 and 8
logs to check every offset, guard, answer and skip distance. The
index itself stays out of the compressed data. Compared with
`9ffc764`, the shared library grew by 912 bytes to 9,423,592 bytes.

The evaluator uses a 256-byte table to skip instructions after a
mismatch. Each entry gives the minimum width and indicates whether
the operand may continue. Validation still reads and checks every
operand before execution. On 16,842 captured calls the median time per
lookup fell from 445 to 339 ns in a pinned, size-optimized replay.
The whole-engine test used five interleaved rounds and 15 warm repeats
per sentence. The sum of median warm CPU times fell from 79.75 to
76.35 ms. The library grew by 960 bytes. All 576 voice comparisons
gave identical audio and events.

With local feature slots and answer lists, the common case for a
skipped instruction is just the tag. Bypassing the operand check
when its width is one reduced the median of four paired replays
from 360 to 288 ns per call. Six interleaved rounds with 15 warm
repeats gave 74.91 to 73.53 ms of summed warm CPU, with no change
in the 9,108,104-byte library size.

#### One skip bit per guard

An answer never needs a skip bit. The
[guard index](FORMATS.md#59-compiled-clm-layout) uses the instruction
position plus the number of active conditions to locate each block.
This gives a unique bit to every guard within a sixteen-bit mask.
It works when an output starts halfway through a block. All 45 sections
chose this option. The index fell from 840,680 to 636,936 bytes and
the sections from 7,636,196 to 7,432,452 bytes against `cca7e88`.
The library grew by 3,504 bytes to 8,976,328. This includes 1,338 bytes
of extra family data. The index itself is reconstructed on load.

The tradeoff is a longer scan inside some blocks. On 155,039 lookups
from the sample sentences in every voice, the evaluator scanned
6,536,159 instructions after mismatches, up from 5,934,333. Median
CPU time in a pinned replay went from 334 to 381 ns per lookup.
Omitting the masks entirely took at least 484 ns in a separate trial.
Larger blocks of 24 or 32 guards also slowed down the replay.

Five interleaved rounds with 15 warm repeats on the sample sentences
gave 1,847 to 1,869 ms summed first-use CPU and 74.57 to 75.43 ms
summed warm CPU. Warm anonymous memory across independent locale
processes fell from 69,100 to 68,880 KiB. Specialising the evaluator
for the common combination of guard index and local features took
75.05 ms warm and 1,886 ms on first use. We kept the smaller reader,
which saved 608 library bytes.

Use `tools/dev/compare_packs.py --expand-guard-index OLD.log NEW.log`
to check every packed block against its instructions and reconstruct
the previous eight-byte blocks. All 302 sections and 15 diagnostic
dumps matched, as did 576 voice cases and 150 stage traces.

#### Compressing groups of guards

The family writer tries two further encodings on guard-indexed
sections, with and without feature-specific continuations. Guards
at similar depths often read the same features. The compressor
shares opcode counts across groups of eight depths, uses the next
outer guard to estimate whether a condition ends here and counts
how many answers occurred since the last guard to predict reuse.
These counts take 480 extra scratch bytes during loading. The
synthesizer reads the same expanded instructions and indexes.

All 45 sections chose one of the new encodings. Against `8895368`,
instruction streams fell from 3,089,933 to 3,074,293 bytes. Family
data fell from 7,998,278 to 7,982,756 bytes and the native Linux
library from 8,976,328 to 8,960,984. Four interleaved rounds with
ten warm repeats gave 2,114 to 2,108 ms summed first-use CPU and
86.75 to 87.07 ms warm CPU under concurrent load. All 302 unpacked
sections matched byte for byte, as did 576 voices and 150 traces.

#### Discounting open guards

Among 1,629,285 guards we found 4,756 occurrences of a short
comparison already open in the same condition. Making those
comparisons impossible would lose information. The family writer
instead [discounts their recent frequency](FORMATS.md#59-compiled-clm-layout)
when estimating the next opcode. This affects storage and opening
only. A single opcode can still be open all 256 times allowed by
the format. Both the old and new decoder paths use the same amount
of temporary storage.

Against `6e0ba74`, 35 of 45 sections took the new encoding. The
compressed instruction streams fell from 3,074,293 to 3,039,741
bytes, family data from 7,506,113 to 7,470,915 and the Linux
library from 8,510,040 to 8,476,424. Six paired rounds pinned to
one CPU, with 16 repeats, gave 1,827 to 1,937 ms summed first-use
CPU and 74.54 to 75.05 ms warm. All 302 sections, 15 diagnostic
dumps, 576 voice cases, 150 stage traces and five kernel speech
hashes matched. The decoder tests include nested repeats, the
maximum depth and every truncated prefix of both new tags.

#### Sharing sound-group conditions

After a rule restricts a feature to vowels, a later test on the
same feature often lists just a few of those vowels. The compressor
[uses this restriction](FORMATS.md#59-compiled-clm-layout) to skip
categories outside the earlier group. The opposite branch uses its
complement. If the later group contains even one excluded category,
an exception bit brings back the full width. This preserves the
entire group, including members that cannot affect the current rule.

Among 142,293 masks in 30 compressed sections, the explicit guards
constrained 60,601 introductions. Only 32 needed the exception.
Of 987,845 excluded positions, 162 were set. Adding the short guards
would identify 82,783 more positions but would require decoding
their dictionary earlier. Four bits of membership history came
within 850 bytes of the best five-bit trial and left enough scratch
space for the open groups. The compiler compares complete sections,
including the original mask encoding, before choosing.

All 30 sections used the new encoding. Against `9935e05`, compressed
instruction streams including masks fell from 3,039,741 to
2,998,861 bytes and family data from 7,470,915 to 7,430,546.
The Linux library fell from 8,476,424 to 8,437,768. Across six
paired rounds pinned to one CPU with 16 repeats, summed first-use
CPU went from 1,967 to 1,989 ms and warm CPU from 76.28 to
74.76 ms. All expanded sections and diagnostic dumps matched,
as did all voice, trace and kernel speech comparisons.

#### Answer history

Of the 1,630,497 answers in instruction order, 424,399 matched
the most recent answer, 560,049 matched the one before it and
288,142 missed the 16-entry list. Changing the code lengths for
those ranks saved only about 1,300 bytes in a replay. Using two
ranks of history and [keeping the evictions](FORMATS.md#59-compiled-clm-layout)
proved more useful. A 64-entry second list came within 300 bytes
of a 128-entry list in the replay, with half the maximum copy on
a miss. It fits in the existing decoder workspace.

Of 45 sections, 19 chose the longer history and original step
table, 23 chose the longer history with just one step, and three
kept the original history. Against `cd7adb7`, the compressed
instructions fell from 2,998,861 to 2,984,293 bytes. Family data
fell from 7,430,546 to 7,415,445 and the Linux library from
8,437,768 to 8,425,608. Six paired rounds on one CPU with 16
repeats gave 2,012 to 2,003 ms summed first-use CPU and 74.80 to
74.48 ms warm CPU under concurrent load.
All 302 sections, 15 diagnostic dumps, 576 voice cases, 150 stage
traces and five kernel speech hashes matched.

#### Where conditions end

A short condition can end after the same test that leads to more
guards deeper inside another rule. The packer now tries counting
[endings by context](FORMATS.md#59-compiled-clm-layout). It uses
the nearest three guards, their sides, depth and the last eight
endings. This fits in the existing buffer for branch counts. A
16,384-entry table for pairs of enclosing guards saved another
2.2 KB in replay but would cost 32 KiB of temporary storage.

All 45 sections chose the new encoding. Against `df58206`, compressed
instruction streams went from 2,984,293 to 2,971,308 bytes, family
data from 7,385,453 to 7,373,252 and the Linux library from
8,396,568 to 8,385,432. Six paired rounds pinned to one CPU with 16
repeats under load gave 2,511 to 2,434 ms summed first-use CPU and
92.76 to 88.18 ms warm. The warm path is unchanged. The differences
are within the variation seen across runs. All 302 expanded sections,
15 diagnostic dumps, 576 voice cases, 150 stage traces and five kernel
speech hashes matched.

#### Relative comparisons

Of 162,230 explicit thresholds, 68,746 have an earlier threshold on
the same feature still in scope. Every one of those tests narrows
the available interval. For example, below 100 the threshold 90
needs a gap of ten. Coding that gap as a signed value shares counts
with literal thresholds and also covers redundant or reversed tests.
The encoder and decoder [reuse the space for open sound groups](FORMATS.md#59-compiled-clm-layout)
because the two operands cannot overlap at a single depth. Using
the earlier operand for equality tests made them larger in replay.

Of 289,621 explicit membership tests, 138,483 introduce a new sound
group. A single bit for this case and ordinary set IDs otherwise
beat the previous byte coding by about 2 KB. Predicting a repeated
ID from its distance to the latest introduction saved under 50 more
bytes in replay and was left out.

All 45 sections used the extension. Against `9f2cbcc`, compressed
instruction streams went from 2,971,308 to 2,961,287 bytes, family
data from 7,373,252 to 7,362,612 and the Linux library from
8,385,432 to 8,375,832. Six paired rounds on one CPU under load
with 16 repeats gave 2,339 to 2,321 ms summed first-use CPU and
88.37 to 85.86 ms warm. All 302 expanded sections, 15 diagnostic
dumps, 576 voice cases, 150 stage traces and five kernel speech
hashes matched.

#### Calibrating guard frequencies

Grouping short comparisons by feature already puts related codes
near each other. Trying 42 orders, including sorting by frequency,
argument or operator, saved at most 1,064 bytes in aggregate even
with a separate choice for each section. Instead, the packer can
[adjust its frequency estimates](FORMATS.md#59-compiled-clm-layout)
as it processes the section. Each prefix of the seven-bit guard
code has five integer weights. The initial weights are the same
in every language. No estimates survive after unpacking.

The total and available frequencies cannot exceed 254. Storing
each in one byte left enough space for the weights without growing
the 434,384-byte decoder workspace on x86-64. Retaining the
previous frequency calculation underneath the adjustments saved
592 more bytes in replay, but took about 20 ms more to decompress
all 45 sections on a pinned CPU.

All 43 eligible sections used this encoding. Against `141b866`,
compressed instruction streams went from 2,961,287 to 2,943,911
bytes, family data from 7,362,612 to 7,344,426 and the Linux
library from 8,375,832 to 8,358,360. There is a startup cost.
Seven paired rounds pinned to one CPU with 16 repeats gave
2,059 to 2,165 ms summed first-use CPU and 77.50 to 78.17 ms
warm. All expanded sections, diagnostic dumps, 576 voice cases,
150 stage traces and five kernel speech hashes matched.

#### Using earlier comparisons

If a condition already fixes the next sound, another test of that
sound is unlikely. If the duration must be below 50, a later test
against 60 adds no information. The compiler now tries
[discounting these tests](FORMATS.md#59-compiled-clm-layout)
when storing instruction codes. It compares equality, signed thresholds
and the first 127 sets of sounds. It keeps exceptions encodable. Two
discounted comparisons actually occurred in the 45 sections.

Caching the relationships once per section required at most 1,441
entries. The cache fits in the same decoder workspace as before.
Deferring each update until another comparison follows skips both
the update and its reversal for a direct answer. Applying the same
discount as for repeated tests saved 27,251 bytes in replay.
Giving an empty group less weight brought that to 29,162 bytes.

All 43 eligible sections chose the extension. Against `bf2b24d`,
stored instructions fell from 2,943,911 to 2,914,749 bytes,
family data from 7,103,296 to 7,074,832 and the native library
from 8,062,040 to 8,034,680. Seven paired rounds on one CPU under
load gave 2,465 to 2,566 ms summed first-use CPU and 73.86 to
73.51 ms warm. All 302 expanded sections, 15 diagnostic dumps,
576 voice cases, 150 stage traces and five kernel hashes matched.

#### Narrowing sound groups

Including short membership tests from the dictionary narrowed 11,312
new masks by 82,783 bits. Just 11 needed the existing exception path.
That saved 3,991 compressed bytes in replay. Extending the same idea
to short equalities increased the number of exceptions to 2,413.
Using short signed thresholds for relative operands added 352 bytes.
Neither change was retained.

A small group with few eligible sounds left is more likely to include
one of them. Sharing [counts for the remaining positions](FORMATS.md#59-compiled-clm-layout)
reuses 64 existing slots. All 30 sections with scoped masks chose
the new context. Against `9a33c0f`, compressed instruction streams
fell from 2,914,749 to 2,907,041 bytes, stored families from
7,074,832 to 7,066,620 and the native library from 8,034,680 to
8,026,984. Six paired rounds pinned to one CPU with 16 repeats gave
2,579 to 2,628 ms summed first-use CPU and 75.74 to 75.34 ms warm.
All 302 expanded sections, 15 diagnostic dumps, 576 voice cases,
150 stage traces and five kernel hashes matched.

#### Recent answers

Of 1,630,497 answers, 424,399 repeat the last distinct answer,
560,049 use the second most recent and 288,142 fall outside the
recent list. Giving these three cases two bits each and using
decaying counts to predict which one comes next saved 14,937
bytes across 40 streams. Tracking the time since each answer
last appeared gave little extra benefit in replay.

Against `ccb400e`, stored instruction streams fell from 2,907,041
to 2,892,104 bytes, family data from 7,066,620 to 7,051,886
and the native library from 8,017,000 to 8,003,656. The pinned
Linux build reached 7,999,560. Seven paired rounds on one CPU
with 16 repeats gave 2,599 to 2,712 ms summed first-use CPU and
74.68 to 73.77 ms warm. All 45 streams round-tripped under
sanitizers. All 302 expanded sections, 15 diagnostic dumps, 576
voice cases, 150 stage traces and five kernel hashes matched.

#### Time forms

The 15 pitch maps each place one point per shape. Across them
9,030 of 9,223 points are whole percentages between anchors. The
target maps place 36,124 points, mostly at an anchor or at a small
fraction of the interval with a shift of at most one millisecond.
These patterns fit the [two-byte time codes](FORMATS.md#59-compiled-clm-layout).
The compiler checks the decoded numerator and denominator separately
so even equivalent fractions keep the spelling shown by the tools.

All 30 maps fit. Single-point pitch shapes use the shape number
directly. Target shapes store their ends. The internal reader fills
up to eight forms in caller storage, keeping concurrent lookups
independent. The public header and exported symbols are unchanged.

| Linux ReleaseSmall build | Expanded ordered sections | Stored families | Library |
|---|---:|---:|---:|
| `b9580cc` | 7,432,452 | 7,982,756 | 8,960,984 |
| Two-byte forms and shape ends | 7,044,408 | 7,976,295 | 8,954,984 |
| Store point counts in the bundle and rebuild the ends | 7,044,408 | 7,965,873 | 8,944,680 |

Overlapping identical runs of full-width forms saved only 3,673
points in a separate trial. Splitting the two-byte codes into
columns also cost more in a compression trial. Four interleaved
rounds with ten warm repeats on the first compact build reduced
summed warm anonymous memory across independent locale processes
from 68,848 to 67,156 KiB. Summed first-use CPU went from 1,978 to
1,990 ms and warm CPU from 80.56 to 79.90 ms under concurrent load.

`tools/dev/compare_packs.py --expand-times OLD.log NEW.log` restores
every shape start, point count and full-width form. All 302 sections,
15 diagnostic dumps, 576 voice cases and 150 traces matched.

#### Packed instructions and local answer IDs

The [bit layout](FORMATS.md#59-compiled-clm-layout) keeps the source
order, comparison dictionary and local answer lists. Separating the
instruction kinds from the operands lets the evaluator skip a run of
answers with a single word load. It computes the position of the one
winning ID from its diagnostic entry and the output start. The block
index no longer needs to record which guards are active at each end.

| Linux ReleaseSmall build | Instructions | Index | Expanded ordered sections | Stored families | Library |
|---|---:|---:|---:|---:|---:|
| `b0e424d` | 4,269,107 | 636,936 | 7,044,408 | 7,965,873 | 8,944,680 |
| Bit streams | 3,783,868 | 459,572 | 6,381,808 | 7,968,475 | 8,953,928 |

43 of 45 sections use this layout. The other two retain literal
answers. The 662,600-byte reduction is in expanded memory. The family
filter already compresses the same logical fields. Its separate
instruction streams stay at 3,074,293 bytes. The new lengths and
offsets and the additional reader cost 9,248 bytes in the library.

A prototype that reconstructed the previous bytecode in temporary
storage before packing it added 191 ms to summed first use. Emitting
directly from the columns reduced the difference to 57 ms (2,192 to
2,249 ms). The latter comparison used four interleaved rounds per
locale with ten repeats. Summed warm CPU went from 88.37 to 87.14 ms
and warm anonymous memory from 66,496 to 65,852 KiB across independent
processes. Interleaving answer IDs with guards required additional
work when skipping comparisons and lost on a replay of 155,039 lookups.

`tools/dev/compare_packs.py --expand-bit-rows OLD.log NEW.log`
independently recovers the dense bytecode, original output offsets
and six-byte index. All 302 sections, 15 diagnostic dumps, 576 voice
cases, 150 stage traces and five kernel self-test hashes matched.

#### Choosing between answer tables and arithmetic

For each group of 1,024 instructions the compiler tries four ways to
store the answers. Each starts at the smallest signed value, so a group
spanning a narrow range can store small unsigned differences. The
compiler prices every eligible width for the common answers. A single
common value can take zero primary bits. Only exceptions need an
extra lookup, located by counting set bits earlier in a 64-answer mask.

| Selected layout | Groups | Answers |
|---|---:|---:|
| Add a delta to the minimum | 42 | 21,525 |
| Index a complete table of deltas | 299 | 152,283 |
| Use short indices for common answers and longer indices for exceptions | 1,769 | 901,554 |
| Look up common answers and store exceptions as literal deltas | 1,074 | 546,006 |

These counts cover the 43 sections with packed rows. Storing exceptions
in 32-answer blocks cost 39,404 more bytes in a prototype. Replaying
155,039 recorded calls gave the same answers with both block sizes.
The filtered streams still carry signed values. Each reader uses the
same frequency counts and first-use tie break as the compiler.

| Linux ReleaseSmall build | Instructions | Answer tables | Expanded ordered sections | Stored families | Library |
|---|---:|---:|---:|---:|---:|
| `57e69d3` | 3,783,868 | 396,432 | 6,381,808 | 7,968,475 | 8,953,928 |
| Adaptive answer tables | 3,227,479 | 657,252 | 6,086,232 | 7,968,962 | 8,956,488 |

The 556,389 fewer instruction bytes include work moved to the answer
tables. The new tables contain 257,904 bytes of high bits, 237,810
bytes of masks and counts, 122,921 bytes of deltas and 38,617 bytes
of headers, offsets and padding. Including table growth and section
alignment, expanded data shrank by 295,576 bytes.

Opening checks the value table spans and exception masks once,
then validates every ID. On five interleaved rounds per locale with
15 repeats, summed first use went from 2,212 to 2,218 ms and warm CPU
from 84.53 to 85.04 ms. Summed warm anonymous memory across independent
processes went from 65,840 to 65,428 KiB. Timings vary with CPU load.

`tools/dev/compare_packs.py --expand-values OLD.log NEW.log` rebuilds
the earlier IDs in first-use order independently of the C code.
`--expand-bit-rows` also recovers the dense bytecode and skip masks.
Both comparisons matched all 302 sections.

#### Shorter codes for frequent comparisons

The compiler counts whole comparisons and the remaining feature
slots separately for each [operand range](FORMATS.md#59-compiled-clm-layout).
A small threshold can share a short code with its feature. Larger
limits and negative values have their own encodings. Each section
gets an eight-bit lookup table only if the resulting streams and
the table together take less space than uniform seven-bit tags.
All 43 packed sections benefit. The two literal sections stay unchanged.

| Linux ReleaseSmall build | Instructions | Expanded ordered sections | Stored families | Library |
|---|---:|---:|---:|---:|
| `75b8246` | 3,227,479 | 6,086,232 | 7,968,962 | 8,956,488 |
| Per-section prefixes | 2,988,683 | 5,847,420 | 7,971,509 | 8,961,752 |

The new instruction count includes 22,016 bytes of lookup tables.
Only the lengths travel in the bundle, with the original 3,074,293
bytes of compressed instruction columns. A nine-bit table would save
about 24 KB in operands and cost another 22 KB in tables, nearly
cancelling the saving. Six evaluator variants matched all 155,039
recorded lookups. A direct path for complete comparisons took
441 ns per lookup against 466 ns for uniform tags in that replay.

Four interleaved rounds per locale with ten warm repeats took
1,901 ms summed first use and 71.35 ms warm, compared with 1,831 ms
and 72.34 ms. Warm anonymous memory summed across independent processes
went from 65,436 to 65,252 KiB. As with the preceding changes, smaller
expanded data costs additional code and a setup pass.

`tools/dev/compare_packs.py --expand-prefixes OLD.log NEW.log`
independently expands the tags, reconstructs all output and block
offsets and checks the index. All 302 sections matched the previous
layout.

#### Direct masks

[Format 7](FORMATS.md#59-compiled-clm-layout) stores the actual membership
bits in the eight bytes previously used to locate each mask. All 142,781
sets in the 45 ordered sections fit. Compared with `45a46fb`, expanded
size fell from 11,203,300 to 10,282,480 bytes. The Linux library went
from 9,497,480 to 9,468,456 bytes. To check every member and instruction
against format 6, run `tools/dev/compare_packs.py --expand-masks` with
the two build logs. It reconstructs the descriptors, signed exceptions
and table offsets before comparing bytes.

Packing the 142,460 masks in the 30 largest groups alongside their
instructions saved 46,700 stored bytes. Reusing the instruction
decoder's counters keeps the scratch size fixed. In four interleaved
rounds of `bench_speech.py --repeats 10`, the first version raised
the sum of first-engine medians from 2,361 to 2,511 ms. Storing totals
in the counters, specializing the bit loop and using the decoder's
reciprocal table brought it to 2,350 ms. The latter difference from
the starting time is within run-to-run variation. Warm utterances
totalled 78.3, 75.8 and 76.5 ms respectively. The final library in
this comparison took 9,421,944 bytes. The 3,115,028-byte instruction
suffix now includes masks. Compare total family bytes (8,380,686)
when measuring against builds that store all masks in the LZMA prefix.

#### Loading related locales

The [family cache](FORMATS.md#31-embedded-language-families) can leave
instructions compressed until a locale needs them. On the same Linux
build this added 736 library bytes. In four interleaved rounds with
`--repeats 10`, the sum of 15 first-engine medians fell from 2,340 to
1,938 ms. The table also shows the cost of opening a second locale in
the same process. For example, use `bench_speech.py BEFORE AFTER
--after en-US --language en-GB --rounds 5 --repeats 5`.

| First locale | First open, ms | First open, anonymous KiB | Next locale | Next open, ms |
|---|---:|---:|---|---:|
| en-US | 286.5 → 224.4 | 7,064 → 6,288 | en-GB | 12.1 → 68.8 |
| fr-FR | 149.4 → 76.1 | 5,084 → 4,268 | fr-CA | 12.0 → 79.4 |
| es-MX | 80.1 → 45.0 | 1,560 → 1,188 | es-ES | 6.6 → 37.9 |
| zh-CN | 204.5 → 172.5 | 6,748 → 6,352 | zh-TW | 6.5 → 41.7 |

These are CPU times. Most of the saved work moves to the second open
if both locales are used. The runtime still reserves the full pool
and temporarily keeps the copied prefixes. The memory figures measure
pages touched on Linux. An allocator that commits every page up front
can use more memory until both locales have loaded.

#### Earlier guard compression

These all-language x86-64 Linux builds used Zig 0.17.1 and
`-Doptimize=ReleaseSmall -Dwerror`. In [format 6](FORMATS.md#59-compiled-clm-layout)
the compiler assigns one-byte codes to 32 common conditions in each
of the 45 timing, pitch and target sections. This shortens **556,517
of 1,629,285 guards** without changing a condition or its position.
The dictionaries cost 5,760 bytes. After alignment, the expanded
sections together save 748,640 bytes. The shipping library saves
22,368 bytes because the previous instructions already compressed well.

| Measurement | Format 5 (`4a6163f`) | Format 6 (`af40b04`) |
|---|---:|---:|
| Timing instruction bytes | 2,443,972 | 2,133,027 |
| Pitch instruction bytes | 1,029,575 | 906,297 |
| Acoustic target instruction bytes | 3,399,866 | 3,079,697 |
| Total instruction bytes | 6,873,413 | 6,119,021 |
| Expanded bytes in 45 sections | 11,951,924 | 11,203,284 |
| Compressed instruction streams | 2,690,380 | 2,661,303 |
| Stored bytes across 11 families | 8,481,247 | 8,456,765 |
| Shared library bytes | 9,519,896 | 9,497,528 |
| Shared library bytes with `-Dfuse-rules=false` | 11,794,760 | 11,796,904 |
| Sum of first engine CPU times, ms | 2,313.27 | 2,398.92 |
| Sum of warm utterance CPU times, ms | 76.536 | 77.589 |
| Largest warm anonymous memory increase, KiB | 23,160 | 23,032 |

The [Linux benchmark](../tools/dev/bench_speech.py) alternated the
two builds on one CPU over six rounds, with twelve warm repeats per
language. The table sums the per-language median times. Opening the
first engine cost 3.7% more CPU time and speaking a warm sentence cost
1.4% more on these samples. The expanded sizes cover all languages.
The memory figure measures a single process with one language open.

With fusion disabled the separate programs have no ordered rows to
shorten. The library grew by 2,144 bytes with the new decoder. All 302
sections matched the previous separate build byte for byte. All 576
voice comparisons and the ten traces per language matched the fused build.

Expanding the short guards and restoring byte offsets reproduced all
302 previous sections exactly. All 15 manifests matched. The 39 exported
names and types, 576 WAV and event pairs and all ten traces for one
sentence per language also matched. The 32-bit x86 build reproduced
the WAV and traces under QEMU. The Linux kernel self-test matched its
five expected hashes. The release suite passed all 206 tests with
ECI and Speech Dispatcher enabled. Windows and UEFI x86-64 builds
were cross-compiled.

### Earlier migration to ordered rows

After removing the binary tree decoder from synthesis, the shared
library fell from 9,525,560 bytes
at `2043e47` to 9,519,896 bytes at `4a6163f`. The build with separate programs
(`-Dfuse-rules=false`) took 11,794,760 bytes. All 302 data and program
sections and all manifests matched `2043e47`. The library kept all 39
exported names and types. Each of the 576 voice comparisons produced
identical WAV and event bytes, and all ten traces matched on a sentence
in each language. An independent build with `tests/expected` empty
produced a byte-identical shared library.

The tables below show the earlier migration from format 4, after the
two Italian spelling trees were replaced, to the first format 5 build
at `2043e47`. The guard counts still apply.

| Stage | Outputs | Trees in 4 | Trees in 5 | Row programs in 5 | Guards | Instruction bytes 4 → 5 | Compressed stream 4 → 5 |
|---|---:|---:|---:|---:|---:|---:|---:|
| Timing | 231 | 126 | 0 | 126 | 580,854 | 3,055,216 → 2,443,972 | 1,022,146 → 957,500 |
| Pitch | 606 | 445 | 0 | 445 | 217,626 | 1,256,539 → 1,029,575 | 424,427 → 424,881 |
| Acoustic targets | 648 | 641 | 0 | 641 | 830,805 | 4,285,455 → 3,399,866 | 1,471,421 → 1,307,999 |
| Total | 1,485 | 1,212 | 0 | 1,212 | 1,629,285 | 8,597,210 → 6,873,413 | 2,917,994 → 2,690,380 |

| Measurement | Format 4 | Ordered rows |
|---|---:|---:|
| Shared library bytes | 9,601,944 | 9,525,560 |
| Stored bytes across 11 families | 8,561,088 | 8,481,247 |
| Expanded bytes in 45 timing, pitch and target sections | 13,512,344 | 11,951,924 |
| Index bytes included in those sections | 537,428 | 1,222,692 |
| Sound sets | 168,626 | 142,780 |
| Pooled records | 71,709 | 55,093 |
| Sum of first engine CPU times, ms | 2,267.80 | 2,315.72 |
| Sum of warm utterance CPU times, ms | 69.87 | 76.79 |
| Largest warm anonymous memory increase, KiB | 23,484 | 23,160 |

The compiler drops masks used only for verification and frequency/span
combinations that no output needs. The filter can signal the next new
mask with one byte. Keeping rarely used masks in first-use order reduces
the instruction stream but makes the mask table harder to compress.
The old compressor already omitted jumps. Measure the whole library
when assessing savings. With the same sources the explicit reference
build was 9,532,168 bytes. Splitting all answers from their diagnostics
with `-Dfuse-rules=false` took 11,800,424 bytes at that point.

The [Linux benchmark](../tools/dev/bench_speech.py) used one CPU,
six rounds and twelve repeats per language. The figures sum per-language
medians. Warm synthesis cost about 10% more CPU time on those sentences.
The evaluator can skip entire blocks when a guard fails but still scans
part of a block to find the next eligible row. The 32-bit mask in each
block lets it skip directly to the next block if a guard remains active.

The voice sweep matched all 576 WAV and event pairs against the previous
release format, the separate programs and the reference build. All 39
exported symbols retained their names and types. For one sentence
in each language, all ten traces and WAV matched the previous format and
the 32-bit x86 build under QEMU. The reference stage tool supports nine
of those traces and all nine matched. All 75 program sections passed
`check-rules`. An independent comparison decoded each old and new
instruction in order, expanded set and record IDs and treated a
single-member set as equality. The same 1,289,999 membership or
equality tests, 339,286 strict bounds and 1,630,497 answers appeared
in all 1,212 programs. This also covers unreachable diagnostic slots.
All 205 tests passed with ECI and Speech Dispatcher enabled. Windows
x86-64 and UEFI x86-64 were cross-compiled. The [kernel self-test](../port/linux-kernel/tests/expected-selftest.txt)
matched the five expected hashes under QEMU on Linux 7.3.9 x86-64.

### How much is still measured

Of 419 `.rules` files under the 15 locale `data/` directories, 414 declare
a measured origin. The five authored segment programs describe
decisions inferred from earlier models. This count excludes the shared
English [word groups](RULES.md#english-word-groups) and
[affixes](RULES.md#english-prefixes-and-suffixes).

All 45 layouts preserve measured input partitions. Revision
`2043e47` folded 9,283 single-result blocks
into direct conditions across 15 languages. For example, the Spanish
rule for entry 11092 now puts the following sound and the word-size
adjustment on [one line](RHYTHM.md#adjusting-a-vowel-in-a-short-word).
The British aspiration and Finnish frication programs also lost
redundant choices whose two alternatives had the same rules.

On the [sample sentences](../tools/dev/compare_speech.py), one per
language, 16,842 of 18,732 calls to `clarus_clm_int` and
`clarus_clm_record` went to the formerly fused trees. This counts
calls from outside the evaluator after opening the engine. A call
can involve one comparison or a long path, so the percentage does
not measure CPU time.

To compare pack sizes, instructions and speech, run the following
commands from the checkout. The compiler audit
names the largest fused output of each stage in each pack. The end
of `rules.txt` reports the size of each language family in bytes.
Locales sharing a dictionary or a program count that data once.
`raw` measures the expanded family, and `stored` counts its bytes in
the library before alignment. The `instructions` and `spelling` columns
are included in `stored`. Subtract both to see how much remains in
the shared stream. The totals exclude directory stubs and code.

```sh
zig build install check-rules rules -Doptimize=ReleaseSmall -Dwerror --prefix zig-out/fused >fused.log 2>&1
grep '^family ' zig-out/fused/rules.txt
python3 -B tools/dev/audit_branches.py fused.log
zig build install check-rules rules -Doptimize=ReleaseSmall -Dfuse-rules=false --prefix zig-out/separate
python3 -B tools/dev/compare_stages.py zig-out/fused zig-out/separate
python3 -B tools/dev/compare_speech.py zig-out/fused zig-out/separate --voice-sweep
```

To compare the format 5 and 6 builds, keep the pack files named in
both `check-rules` logs. The comparison is byte-for-byte by default.
Use `--expand-guards` to expand just the short codes, strip their
dictionaries and restore the corresponding offsets and sizes. It
checks the output and block offsets before replacing them.

```sh
python3 -B tools/dev/compare_packs.py --expand-guards prior.log fused.log
python3 -B tests/tools/test_short_guards.py
```

For the CPU and memory measurements on Linux, select an available
core and give the benchmark both installation prefixes.

```sh
taskset -c 10 python3 -B tools/dev/bench_speech.py zig-out/prior zig-out/fused --rounds 6 --repeats 12
```

### Reducing the data

The [branch audit](../tools/dev/audit_branches.py) reads formats 3–15.
It reconstructs the diagnostic splits from the row prefixes. The
`short` column counts the guards that occupy one byte. Its
`uniform` column counts a split if **every** answer on both sides
is the same integer or record index. Across 15 packs, 79,666 such
splits still distinguish diagnostic entries. The
[aspiration adjustment](ADJUSTMENTS.md#adjusting-aspiration) accounts
for 16,097 of these in 21,185 guards. Both the
[voice adjustment loop](../src/model/targets.c) and the
[duration lookup](../src/model/dur.c) can request an answer without
an entry number.

| Output | Entries | Uniform splits | Short guards | Instruction bytes before compression |
|---|---:|---:|---:|---:|
| [Nucleus duration](RHYTHM.md) | 326,612 | 28,658 | 226,931 | 795,637 |
| [Transition duration](RHYTHM.md) | 140,498 | 5,613 | 86,229 | 352,683 |
| [Consonant duration](RHYTHM.md) | 99,556 | 6,669 | 64,039 | 245,250 |
| [F2](BANDS.md) | 190,017 | 447 | 106,499 | 503,818 |
| [F3](BANDS.md) | 140,958 | 162 | 80,844 | 368,178 |
| [Voicing](EXCITATION.md) | 139,574 | 853 | 74,890 | 375,408 |

Only one entire program has a uniform answer across all its entries.
The `esus` pitch output `t-f2` occupies five instruction bytes.
A fast path could retain one answer for a uniform region and read
the remaining conditions only when an entry is requested. That
requires an offset or a second program for those regions. Deleting
the distinctions would change the trace. F2 and F3 have relatively
few uniform splits, so shared frequency and span data matter more
there. The [repeated decision experiment](#sharing-repeated-decisions)
on the earlier programs grew the family LZMA payload from 3,525,824
literal bytes to 3,626,997 bytes for exact sharing or 3,824,035 with
offsets. Those figures isolate the instructions from the rest of the
bundle and use a different compressor from the release.

### How often synthesis needs the distinctions

At `8a70afb`, playing one [sentence per language](../tools/dev/compare_speech.py)
in every installed voice made 155,802 ordered lookups. We captured
the output and feature values at the two CLM calls above and replayed
each lookup with the entry number enabled. Counting the comparisons
on the selected path gave 896,377 guards. Only 1,676 (0.19%) were
uniform, including 1,434 in timing, 178 in voice adjustments and 64
in pitch. The main acoustic targets had none on these inputs. Even a
free shortcut for every uniform region would save few comparisons
on this sample. We kept the shared program and its entry numbers.

The [timing code](../src/model/dur.c) can skip entire lookups instead.
When charging a vowel transition against its nucleus, it only needs
to ask about a pitch target if the transition is longer than its
unadjusted duration. The same sentences then needed 851 instead of
1,614 `lead.target` lookups. This eliminated 2,808 comparisons without
assuming that the feature values are unchanged since the initial
transition calculation. CPU savings depend on the input and platform.

### Text analysis

The pack audit covers the stages after pronunciation. The text readers
have their own rules and data.

* The [Italian reader](../lang/it/src/conv_tab.c) uses ordered rows for
  stressed, unmarked e and o. A written accent or an explicit word
  reading wins first. For example, the `nt` after the e of *mente*
  keeps it closed after m. The e of *dente* follows the four-letter
  tail rule and opens. These 65 rows and two defaults preserve the
  predictions of the two former trees. The reader stores spellings
  inline, avoiding a pointer and a relocation per pattern.
* Both English readers use [a fixed-point BiGRU and CRF](../src/text/g2p.c)
  as a [spelling fallback](../lang/en/src/word.c) for pronunciation and
  stress. The two version 3 `lts` sections occupy 291,814 bytes (US)
  and 299,378 bytes (British) before family compression. A
  [lossless filter](FORMATS.md#31-embedded-language-families) stores 550,784 signed
  weights in 378,324 bytes. It keeps the wider transition matrices
  and all other data in the shared stream. The compiler checks the
  reconstructed section byte for byte. Compared with `fdebf4a`, the
  family shrank by 8,351 bytes and the library by 7,584 to 9,418,472.
  Transposing the matrices saved only 473 bytes in a separate trial.
  Remapping values by sign and magnitude saved 540.

  In eight interleaved rounds, first use of US English fell from 226.7
  to 197.1 ms, and British English from 216.8 to 186.7 ms. The two
  processes used 288 and 280 KiB less anonymous memory respectively.
  The second locale now decodes its own weights. In ten rounds,
  `--after en-US --language en-GB` went from 79.3 to 81.4 ms and
  used an extra 288 KiB. Pronunciations and fallback invocation counts
  matched on the 1,502 cases below plus 1,600 generated spellings per
  locale.

  We counted calls to `clarus_g2p_exec` while
  phonemizing distinct lowercase single spellings from the `pron:`
  tests, allowing one internal apostrophe. The fallback ran for
  73 of 803 US and 64 of 699 British spellings. These tests include
  unusual words and cannot estimate everyday use. In a separate
  run a link wrapper returned `CLARUS_E_LIMIT` at that call so the
  normal spelling fallback ran. All 73 US and 64 British readings
  changed. For example, *anthrocon* became a sequence of letter names
  in both packs. A replacement needs pronunciation and stress for
  unseen spellings as well as the tested words. An exception list
  covering the tests alone cannot establish that equivalence.

  To repeat the audit with two native Linux installs, run
  `python3 -B tools/dev/compare_spellings.py before after`. It links
  a [probe](../tools/dev/probes/spellings.c) against each static library
  using GNU ld's `--wrap`. It compares all call counts and phoneme
  strings and disables the network for a separate pass over the cases.
  The tool also joins each of the 153 affixes to 34 stems. Of 5,202
  combinations per locale, 640 reached the network in each. Among
  1,600 generated strings per locale, 963 US and 912 British inputs
  reached it. Together these groups give 15,106 comparisons.

  To score pronunciation independently of dictionary lookup, run
  `python3 -B tools/dev/bench_spelling.py zig-out` on a native Linux
  install. The [benchmark](../tools/dev/bench_spelling.py) forces one
  spelling call per word, keeps syllabification and stress repair and
  skips later adjustments such as US flapping. It accepts any listed
  reading. The dictionaries and model share source material, so these
  scores measure compatibility. They cannot establish accuracy on new
  vocabulary.

  The sample includes lowercase ASCII words of 3 to 18 letters with
  at least one of `aeiouy`. The top four bits of the spelling's CRC32
  select development (0) or evaluation (1 to 4), keeping the same word
  on the same side in both dialects. The default development run on
  `594ede6` gave the following percentages.

  | Locale | Words | Exact | Phones | Phones and boundaries | Stress pattern | Phone error |
  | --- | ---: | ---: | ---: | ---: | ---: | ---: |
  | en-US | 7,390 | 72.81 | 84.02 | 75.02 | 90.30 | 3.74 |
  | en-GB | 7,408 | 79.85 | 83.48 | 82.19 | 90.11 | 3.86 |

  Exact matches include phones, boundaries and stress. Phone error
  divides total single-phone edits by total reference phones, using
  the closest variant for each word and dictionary order to break ties.
  Neither locale resorted to letter names on this sample. CPU time per
  word includes the shared word routine and excludes setup and file I/O.

  Run `python3 -B tools/dev/bench_spelling.py zig-out --method both --usage`
  to try the [English rules](../tools/dev/spelling/english.rules) in
  the same probe. A [small compiler](../tools/dev/compile_spelling.py)
  groups patterns by initial letter and interns their contexts and
  readings. For example, `[a]ss A/x a/x` reads an a before double s
  as A in the US or a in Britain, reducing either to x when unstressed.
  The first matching rule consumes just the bracketed letters. A leading
  exclamation mark gives a whole stem with explicit stress. Only the
  experimental executable links the [reader](../tools/dev/probes/spelling_rules.c).
  To run its native examples use
  `CLARUS_PREFIX=zig-out python3 -B tests/tools/test_bench_spelling.py`.

  With the first vowel stressed, 160 grapheme rules and 27 exceptions
  matched 22.46% of US and 24.41% of British development readings in
  full. In a separate pass with normal dictionary and morphology
  enabled, 49 of 73 US and 37 of 64 British case readings that reached
  the fallback changed. All 15,106 inputs retained their original call
  counts and all readings that bypassed the fallback matched.

  A second pass tries up to two [endings](../lang/en/data/affixes.rules)
  before reading an unknown stem. It restores dropped e and y, chooses
  the plural and past tense from the final sound, and locates vowels
  before applying the ending's stress instruction. Citation forms keep
  X in *-ing* so the normal word rules can raise it to I. The US exact
  match rate reached 28.53%, the British rate 30.58%. The normal case
  differences fell to 43 and 35 respectively. In this experiment a
  plausible ending is enough to try a split. The installed engine
  still requires a recognized stem for its dictionary derivations.

  Adding stress cues brought the list to 248 patterns and 30 exceptions.
  At the start of a stem, `weak` moves primary stress to the next vowel.
  `secondary` also preserves the first vowel at secondary stress. At the
  end, `tonic` attracts primary stress and `compound` gives the second
  element secondary stress. A single vowel keeps its primary stress,
  even when the word starts like a prefix, as in *rent*. The resulting
  development scores were 34.78% US and 36.24% British exact. The same
  normal case comparison found 41 and 34 differences. GCC 16.2 with
  `-Os` on x86-64 produced 3,392 bytes of code and 6,101 bytes of
  read-only data in the trial object alone. It uses existing affix data
  and word routines. This is a prototype size, before linking.

  On the reserved spellings (`--sample evaluation --method both --usage`)
  the two methods gave the following percentages and CPU microseconds
  per word in one native run. The trial uses GCC 16.2 with `-Os`, the
  network the installed Zig ReleaseSmall library. These timings cover
  a forced spelling call, so the ratio does not predict the speedup of
  reading a sentence.

  | Locale | Words | Method | Exact | Phones | Phones and boundaries | Stress pattern | Phone error | µs/word |
  | --- | ---: | --- | ---: | ---: | ---: | ---: | ---: | ---: |
  | en-US | 29,385 | Network | 72.60 | 84.05 | 74.64 | 90.56 | 3.70 | 1,135 |
  | en-US | 29,385 | Rules | 34.14 | 39.30 | 36.16 | 61.95 | 18.21 | 4.2 |
  | en-GB | 29,457 | Network | 80.37 | 84.01 | 82.60 | 90.70 | 3.73 | 1,136 |
  | en-GB | 29,457 | Rules | 35.42 | 38.09 | 37.32 | 61.91 | 18.39 | 4.1 |

  The rules spelled out seven words per locale. The network spelled
  out none. Both methods can find different valid variants, or agree
  on the same error. Direct comparisons found 11,079 identical US and
  10,868 identical British readings. Across both locales, only the
  rules matched a listed variant in 790 cases and only the network did
  in 25,334.

  Even a shortcut for simple closed syllables changes phones. Testing
  all 1,105 combinations of 17 initial consonants, five vowels and 13
  final consonants gave 77 US and 66 British differences. Appending
  e gave 187 and 244. These include invented strings and measure
  agreement alone. Keep the network for both locales. The experiment
  contributes no bytes to distributed binaries.

* English [part-of-speech scoring](../lang/en/src/pos.c),
  [German compound splitting](../lang/de/src/morph.c) and
  [Japanese segmentation](../lang/ja/src/lattice.c) also use scores
  to choose a sequence. None of these requires a binary decision tree.

### Time to check edits

The host compiler interns conditions by name while reading rules and
by feature position when binding the diagnostic maps. First use still
sets the number. For each categorical feature, the verifier starts
with all intervals in one group. Each distinct condition splits existing
groups into members and nonmembers. The first interval in each final
group supplies the same witness as the pairwise comparison. When
checking smaller regions, the verifier skips rows already ruled out
for their entire parent region.

On the same x86-64 Linux host, two runs using the rules from `c6bc5ae`
gave these mean user CPU times in seconds. All 302 compiled sections
and all region counts matched. These times cover a single language
compile, including proofs and packing, before family compression.

| Language | Linear lookup | Indexed conditions | Indexed conditions and faster proofs |
|---|---:|---:|---:|
| Finnish | 7.14 | 3.57 | 2.44 |
| Japanese | 1.99 | 1.19 | 0.73 |
| Brazilian Portuguese | 4.46 | 2.02 | 1.27 |

A later profile of the Finnish build attributed 19% of user CPU
to looking up records and time shapes. The compiler now indexes both
by their complete bytes and length. If several names give the same
value it keeps the first declaration. Against `e4351d6`, mean user
CPU over two runs fell from 2.46 to 1.84 seconds for Finnish, 0.75
to 0.72 for Japanese and 1.26 to 1.21 for Brazilian Portuguese.
All 302 sections and the full release library stayed identical.

Run the host compiler from the build you want to measure. In Bash,
substitute `jajp` or `ptbr` for `fifi` to time the other two.

```sh
d=lang/fifi/data
time taskset -c 10 zig-out/host/clarus-datac --fuse-rules -o /tmp/fifi.pack lang/voice.rules \
  "$d"/{phones.tsv,phones-features.tsv,mouth.tsv,codes-core.tsv,codes.tsv,*.layout,*.rules}
```

For edit previews, `rule_view.py` sends the original and revised sources
directly to `--eval`. Both versions can use the answers proved for each
diagnostic entry. A change that gives one entry multiple answers still
goes through the source decisions. The following times include both
compiles and all sample queries. Each cell gives the median wall time
of three runs pinned to the same core on x86-64 Linux. The reports
matched byte for byte.

| Arguments to `python3 tools/dev/rule_view.py` | At `54f2a8a` | Direct evaluation |
|---|---:|---:|
| `ptbr transition --try trim-fricative=-4ms` | 16.87 s | 2.36 s |
| `fifi F3 --try entry:4.1=2550Hz` | 23.23 s | 6.74 s |
| `eses nucleus --try entry:11577=95ms` | 2.70 s | 1.38 s |
| `jajp nucleus --try 'unstressed=*4/5'` | 61.65 s | 4.01 s |
| `jajp nucleus --try-group 'unvoiced-or-pause=!voiced except pause'` | 61.81 s | 36.61 s |

## Compile and verify a single stage

Run these commands in Bash from the checkout. The first build, query
and audit use the Korean inventory, [sound groups](GROUPS.md), rules and timing layout. Only
the last command reads reference predictions.

```bash
zig build host -Doptimize=ReleaseSmall
d=lang/kokr/data
inputs=("$d"/{phones.tsv,phones-features.tsv,groups.rules,mouth.tsv,codes-core.tsv,codes.tsv,timing.rules,transition.rules,consonant.rules,nucleus.rules})
dc=zig-out/host/clarus-datac
"$dc" -o timing.pack "${inputs[@]}" "$d/timing.layout"
"$dc" --explain timing/lead snd=8 onset=1 --pack timing.pack
"$dc" --audit-rules timing.pack
"$dc" --check --against timing.pack "${inputs[@]}" "$d/timing.layout" tests/expected/kokr/timing.expected
```

The query prints 360 ticks at entry 192. The audit checks the pack for
legacy inputs and test answers. The last command checks the rules against the answer sheet
and compares the resulting timing section byte for byte with the one in
`timing.pack`. An intentional change can still build, and the comparison
will identify the disagreement. Pass the matching answer sheet alongside
the layout for this comparison.

For all languages, run `zig build check-rules`. This verifies
the expected answers, pack audits and section comparisons together.
It includes diagnostic entries and self-tests. Source manifests differ
because each compiler invocation reads different files.

## Fusing rule answers with diagnostic maps

For the later migration of voice setup, pitch adjustments and English
verb families, see the [comparison with `74a9578`](COMPATIBILITY.md).

The compiler can emit one program to select a result and another
to identify its diagnostic entry. With `-Dfuse-rules`, it can make
one decision supply both. Editable `ReleaseSmall` builds enable fusion
by default. Other optimisation modes keep separate programs by default.
The installed library still needs
only the rules, layouts and usual supporting data to build. The
separate check uses the [regression data](../tests/expected/README.md).

```sh
zig build -Doptimize=ReleaseSmall -Dfuse-rules=false --prefix zig-out/ordinary -j1
zig build -Doptimize=ReleaseSmall --prefix zig-out/fused -j1
zig build check-rules -Doptimize=ReleaseSmall -j1
python3 -B tools/dev/compare_speech.py zig-out/ordinary zig-out/fused --voice-sweep --jobs 1
python3 -B tools/dev/bench_speech.py zig-out/ordinary zig-out/fused --language fi-FI
```

For a single stage add `--fuse-rules` to both the `-o` and `--check`
commands above. Keep using the source viewer to find a rule by
line number. The viewer compiles its inputs in source order and
checks the answer and entry. A query against a fused pack shows
the tested conditions and winning row.

The compiler partitions the inputs wherever a rule or layout test
changes truth value. During this check it records the answer at
each reached entry, after resolving contours, record numbers and
span choices. If every region reaching a given entry yields the
same result, the compiler can store that result there. A
[block index](FORMATS.md#59-compiled-clm-layout) skips groups of
rows whose shared conditions have failed. The position of the winning
row supplies the diagnostic number. An impossible path keeps its
ordinal and reuses a valid neighbouring operand. No input selects it.

An edit can introduce a new distinction. In Canadian French
[`transition-target`](../lang/frca/data/timing.rules), change the
head-size threshold from 65 to 64. With `snd_prev=38 p_type=8
snd_next=0`, sizes 63 and 64 still reach entry 6 of `lead.target`.
Now 63 turns the target off and 64 turns it on. The compiler retains
both programs for that output. Other outputs can still fuse. The
[regression test](../tests/vectors/pack/t_fuse.zig) also changes an
answer without splitting an entry and checks that fusion still works.

The compiler tries selectors with at least two diagnostic
entries. Constant selectors, fixed settings,
accent tables and the phoneme VM keep their existing representations.
An output also keeps separate answers and diagnostics if its clauses
cannot share prefixes in the required order. The loader rebuilds one
12-byte index entry per 32 instructions. The following experiments
record earlier versions of the compiler and release choices.

### Measurements for the first fused build

The comparison used all languages on native x86-64 Linux, Zig 0.17.1,
`-Doptimize=ReleaseSmall -Dwerror`. The ordinary build used Clarus
`1ef04e1`. The reference build used `-Drule-vm=false` at `1da6ec7`.
The change between these two commits affects only editable phone
programs, their tools, tests and guides. The reference build reads
the same original measurements. Historical training provenance
remains unverified.

| Measurement | Ordinary rules | Fused rules | Reference |
|---|---:|---:|---:|
| Shared library bytes on disk | 12,017,464 | 9,850,376 | 9,750,312 |
| First engine CPU time, sum in ms | 1,744.9 | 2,107.0 | 2,090.3 |
| Warm utterance CPU time, sum in ms | 67.13 | 65.33 | 65.67 |
| Largest warm anonymous memory increase, KiB | 23,260 | 24,128 | 24,160 |

Run [the Linux benchmark](../tools/dev/bench_speech.py) with the
three prefixes, `--rounds 6 --repeats 12`. We pinned it to one CPU.
It rotates the builds and uses a fresh process for each language
and round. Timing starts after loading the library. Each process
speaks one warm-up sentence, then repeats the same sentence 12
times with audio discarded. Each sum uses a single median per
language. Memory is the change in anonymous resident pages since
loading the library, measured after speaking. These short samples
do not estimate peak memory or predict speed on every machine.

| Stage | Outputs | Fused | Diagnostic entries in fused outputs |
|---|---:|---:|---:|
| Timing | 231 | 101 | 580,779 |
| Pitch | 606 | 349 | 217,287 |
| Acoustic targets | 648 | 472 | 830,316 |

The selector checks compared 2,547,870 regions. All 15 languages
passed the comparison of the four program sections against a build
with reference checks enabled. In particular, 378 unreachable
entries in the selector maps retain their positions. The compiled
values for such entries carry no claim about historical predictions.
The voice sweep matched original Clarus `36d248a` on all 576 WAV
and event pairs. All five Linux 7.3.9 x86-64 kernel self-test hashes
matched in QEMU.

All eleven compressed language families got smaller. Together they
fell from 10,845,716 to 8,678,612 bytes. Their expanded pools grew
from 52,843,792 to 56,619,536 bytes. The engine loads families as
needed. The median per-language increase after speaking was 868 KiB.
The original branch counts alone occupied 6,509,840 bytes across all
45 model sections. Of 1,627,460 counts, 5,655 exceeded 255.

An earlier prototype assigned record numbers in encounter order and
produced a 9,843,784-byte library. A layout and a reference can
introduce equivalent records in different orders. The integrated
compiler keeps the deterministic assignment used in the ordinary
build, so the complete sections remain comparable byte for byte.
The prototype also lacked the origin marker for the pack audit.

### Compact diagnostic entries

The next experiment kept the entire 8,587,474-byte instruction stream
unchanged. One option was to group 128 subtree counts, using byte
tags for small values and a local overflow table. That would have
taken 1,727,900 bytes including group offsets. A bitmap of leaf
positions with one cumulative count per 128 bytes took 1,342,280
bytes and two bit counts per lookup. Its prototype averaged about
21 ns per lookup.

The chosen index stores a local entry number and a short distance
back to an instruction boundary. Each lookup counts leaves from
there or from the start of the current output, whichever is later.
The table below gives the total index bytes across 45 sections.
Times are from a single-core GCC 16.2 `-O2` microbenchmark using
all 1,628,382 leaf positions once each in shuffled order. The
starting position was known. These times exclude the decision walk
and apply only to calls requesting entry numbers.

| Bytes between checkpoints | Index bytes | Mean lookup time in ns |
|---:|---:|---:|
| 16 | 2,146,968 | 53 |
| 32 | 1,073,540 | 73 |
| 64 | 536,820 | 104 |
| 128 | 268,456 | 186 |
| 256 | 134,284 | 338 |

We chose 64 bytes to keep the scan under 75 bytes while removing
over 91% of the original index. The reconstructed model dumps
matched the first fused build (`7446942`) in all 45 sections.
Across the eleven families, the expanded pools fell from 56,619,536
to 50,646,512 bytes. The compressed branch stream stayed at
2,932,713 bytes. With other bundle data included the language
payload fell by 1,785 bytes. Reader code and alignment consumed
1,081 of those bytes, leaving a 704-byte reduction in the library.

We repeated the six-round benchmark above with all four builds
rotating on the same core. The first three builds use the same
commits as above. The fourth uses the 64-byte checkpoints.
Adding the reader also grew the current ordinary library by 1,104
bytes to 12,018,568. The table keeps the previous ordinary build
as the baseline.

| Measurement | Ordinary rules | Reference | First fusion | Indexed fusion |
|---|---:|---:|---:|---:|
| Shared library bytes on disk | 12,017,464 | 9,750,312 | 9,850,376 | 9,849,672 |
| First engine CPU time, sum in ms | 1,729.3 | 2,092.0 | 2,099.9 | 2,117.9 |
| Warm utterance CPU time, sum in ms | 66.83 | 64.85 | 65.25 | 65.23 |
| Median warm anonymous memory increase, KiB | 5,340 | 6,528 | 6,364 | 5,648 |
| Largest warm anonymous memory increase, KiB | 23,260 | 24,160 | 24,128 | 23,480 |

Comparing like languages before taking the median, the new index
saved 648 KiB after speech against the first fusion. Compared with
ordinary rules, it cost 220 KiB after speech and 28.5 ms to open
a language. Warm speech times were close. The largest measured
memory increase with respect to the ordinary build was 548 KiB for
Finnish. The engine can keep temporary allocation pages resident
even after a smaller language pool has been reconstructed.

For the indexed build we left all 60 reference files out of a
source copy. The complete generated language bundle matched byte
for byte. A build from that copy for `x86-linux-musl` also matched
the original 64-bit Clarus on one sample per language under
`qemu-i386` at L3, L5, L6, events and WAV output. On native x86-64
the 576 voice cases matched all 47,866,670 WAV bytes and 847,161
event bytes. The kernel test in QEMU matched the five expected
audio hashes on Linux 7.3.9 x86-64.

### Sharing repeated decisions

[The branch benchmark](../tools/dev/bench_branches.py) tries common
subexpression elimination on complete ordered subtrees. It reads
trusted local compiler output and expands short guards first so the
experiment can use bytes 224 and 225. To reproduce the experiment, run
these commands from the repository root in Bash. The output should
list 45 sections.

```bash
mkdir -p zig-out
zig build check-rules -Doptimize=ReleaseSmall -Dfuse-rules -j1 >zig-out/branches.log 2>&1
mapfile -t packs < <(sed -n 's/: [0-9][0-9]* fused rule maps.*//p' zig-out/branches.log)
python3 -B tools/dev/bench_branches.py "${packs[@]}" --scope family model global
```

All variants write the original predicates and answers in preorder
and omit jumps. For older packs the decoder recovers each jump from the byte
length of its first child after expansion. A subtree has a key made
of its predicate, its child keys and the difference between the
first answers of the two children. Equal keys mean that all answers
differ by one constant. Equal first answers also imply identical
subtrees. Keys retain the order of the children and every leaf
position, even where sibling answers agree.

The exact variant can replace a subtree with byte 224 and a
variable-length distance to a completed test in postorder. The
offset variant also allows byte 225, a distance and a signed
difference encoded with zigzag and unsigned LEB128. The encoder
keeps a reference only if it is shorter than the literal subtree.
The offset can act on numeric record IDs during reconstruction.
An offset in IDs implies no acoustic relationship between records.
Across models the decoder always restores the destination model's
operands and bindings. In the first run at `f3b8161`, every variant
verified all 8,587,474 bytes of reconstructed instructions, including
the jumps.

| Scope of shared dictionary | Literal bytes after LZMA | Exact bytes after LZMA | With offsets after LZMA |
|---|---:|---:|---:|
| Each model | 3,598,498 | 3,688,875 | 3,861,272 |
| Each language family | 3,583,917 | 3,679,378 | 3,867,261 |
| All languages at once | 3,577,965 | 3,687,916 | 3,922,976 |

The experiment uses raw LZMA1 at preset 6 on each group of branch
programs in isolation. It omits container headers, index space and
decoder code. A single global dictionary also loses independent
loading by family. With family dictionaries the exact graph cut
the number of literal tests from 1,627,460 to 1,461,110 and the
offset graph to 1,358,908. Uncompressed bytes dropped from 6,899,349
to 6,364,479 and 6,240,838 respectively. After compression both
graphs cost more than the literal programs. The branch stream at
`99c466f` used 2,932,713 bytes with its specialised predictors.
A different encoding of graph references could change the result.

We repeated the comparison after lowering the cutoff to two entries.
Each variant reconstructed 8,597,210 bytes across the 45 sections.
Sharing identical subtrees within families removed 166,602 literal
tests but added 95,514 bytes after LZMA. A single global dictionary
saved just 5,659 bytes over family dictionaries on literal programs.
The release keeps independent family loading and uses 2,917,994
bytes for the specialised branch streams.

| Scope with two-entry cutoff | Literal bytes after LZMA | Exact bytes after LZMA | With offsets after LZMA |
|---|---:|---:|---:|
| Each model | 3,602,484 | 3,692,986 | 3,865,623 |
| Each language family | 3,587,809 | 3,683,323 | 3,871,785 |
| All languages at once | 3,582,150 | 3,692,094 | 3,927,369 |

### Predicting longer arguments

The compiler emits 1,627,460 tests in the 45 fused sections. Of these,
272,035 use a multi-byte argument. The older compressor let every
set test share the same prediction for each byte after the first.
The [new encoding](FORMATS.md#32-inspecting-the-reconstruction-rules)
uses the feature to select that prediction. The highest feature
number in this sample was 74. Reusing the top 32 of 128 contexts for
each test type left room for all of these features. Larger feature
numbers still work and share some prediction counts. The bytecode
retains the original feature numbers.

We extracted the six input streams from each compiled model and
reproduced the exact starting size with the production encoder.
Each successful trial passed a full encode and decode comparison.
Except for the last row, the following experiments vary just one
part of the existing encoder. Sizes include the predictor headers.

| Experiment | Branch stream bytes |
|---|---:|
| Existing four encodings | 2,932,713 |
| Use the same context for the first and all later argument bytes | 2,991,642 |
| Predict later bytes from the low four bits of the preceding byte | 2,937,984 |
| Give each test type eight additional contexts for later bytes | 2,927,949 |
| Give each test type 32 or 64 additional contexts | 2,927,100 |
| Halve the history counts at 15 observations | 2,970,715 |
| Halve at 40 observations | 2,924,464 |
| Share 128 contexts, halve at 36 and reduce the shared opcode and argument weights | 2,914,085 |

The compiler tries the last combination as a fifth option in format
4. All 45 models selected it. It adds no predictor arrays and saves
18,628 bytes of compressed instructions. The compiler measures the
cost for each edited model and keeps the previous encoding on a tie.

We repeated the same native Linux benchmark with six rounds of
twelve warm utterances per language. The fourth column is the
checkpoint implementation at `99c466f`. The last column includes
feature-specific argument coding.

| Measurement | Ordinary rules | Reference | Checkpoints | New compressor |
|---|---:|---:|---:|---:|
| Shared library bytes on disk | 12,017,464 | 9,750,312 | 9,849,672 | 9,830,776 |
| First engine CPU time, sum in ms | 1,748.1 | 2,099.4 | 2,112.0 | 2,103.4 |
| Warm utterance CPU time, sum in ms | 67.10 | 64.76 | 64.89 | 65.29 |
| Median warm anonymous memory increase, KiB | 5,340 | 6,528 | 5,648 | 5,652 |
| Largest warm anonymous memory increase, KiB | 23,260 | 24,160 | 23,480 | 23,484 |

Relative to the checkpoint build the median paired difference was
−0.73 ms to open a language, +0.009 ms per warm utterance and +4 KiB
after speech. These small differences do not establish a speed change.
Compared with the ordinary rules baseline, the new compressor and
fusion together saved 2,186,688 bytes on disk. Median paired costs
were 26.6 ms at first use and 224 KiB after speech. The library was
still 80,464 bytes larger than the same-platform reference.

With the new reader the ordinary build measured 12,018,760 bytes.
The benchmark uses the original ordinary build as its fixed baseline.
Every standalone language pack matched `99c466f` byte for byte.
The 576 voice and event comparisons and all five Linux kernel
audio hashes matched. The 32-bit Linux build, made with the 60
reference files absent, produced the same bundle as the native
build. The stage and WAV comparison passed for all 15 languages
under `qemu-i386`. Its library measured 9,688,868 bytes, which is
specific to that target.

### Sharing resonator coefficients

The six decay and cosine tables originally occupied 71,892 bytes.
All 8,982 entries at 11,025 Hz matched the even frequencies of the
corresponding wideband curves. We retained one copy of those values.
Storing each block as a [slope with a one-bit correction per entry](../tools/gen/README)
reduced the four remaining arrays to 7,992 bytes. A 32-entry block
failed to fit the 8 kHz cosine with one correction bit. Shortening
that block to 16 worked. Reconstructing the six arrays reproduced
every one of the original 35,946 signed values, including the first
ten wideband cosine entries.

The unarchived native fused library shrank from 9,830,776 bytes
at `76eb586` to 9,767,032 bytes. In the same six-round test, paired
medians rose by 1.20 ms at first use and 0.107 ms per warm utterance.
The sum of warm utterance medians rose from 64.73 to 66.27 ms.
The integer lookup costs a multiply, shifts and additions in the
resonator setup. The tables stay read-only and require no new
runtime allocation.

### English spelling cues

The shared English reader used 2,563 string pointers in 68 membership
lists. The [editable word groups](RULES.md#english-word-groups)
occupy 10,930 bytes as [five-bit keys](DESIGN.md#82-files-of-a-language).
The list whose positions identify the different homographs stays in
its original order in the reader. A migration check compared each
list with its source and matched 149,139 lookups, including misses.

Storing each word in ASCII with a 16-bit offset and one end offset
per group would take 18,742 bytes. An estimate for front coding
stores a one-byte prefix and suffix length pair, a five-bit packed
suffix rounded up to bytes, and a 16-bit offset per block plus a final
offset per group. With blocks of eight it takes 11,033 bytes. With
blocks of sixteen it takes 10,565 bytes, saving 365 bytes at the cost
of reading up to fifteen preceding spellings. The chosen length index
allows a binary search directly in the read-only array.

On native x86-64 Linux, eliminating 2,563 relocations saved 61,512
bytes in `.rela.dyn`. The library shrank by 81,440 bytes in total.

A later pass moved 419 more spellings in 12 groups to the same format.
The new groups occupy 1,244 bytes. These include the consonant clusters
checked when deciding whether to read an acronym as a word. The count
of relative relocations (`readelf -r` on x86-64 Linux) fell from 3,781
to 3,362. At `d61432a` plus this change the library went from 9,086,440
to 9,072,680 bytes. US and British pronunciations matched for all 1,502
single-word cases and 3,200 additional synthetic spellings.

The [affix tables](RULES.md#english-prefixes-and-suffixes) replaced
86 ending and 67 prefix records in the English reader. Expanding
the generated data matched every spelling, US and British sound,
minimum stem length, stress operation, inflection and boundary in
the original order. They now occupy 1,224 bytes of records, 1,922
bytes of spellings and sounds and six bytes of counts. This removed
341 more relocations and reduced the library to 9,061,320 bytes.
Pronunciations also matched for all 153 affixes combined with 34
stems in both dialects.

The [six-round benchmark](#measurements-for-the-first-fused-build)
rotated all six builds on one CPU. Initialisation and warm speech are
sums of the 15 per-language medians. Memory columns report the median
and largest increase in anonymous resident pages after speaking.

| All-language library | File bytes | First engine ms | Warm speech ms | Median KiB | Largest KiB |
|---|---:|---:|---:|---:|---:|
| Ordinary at `1ef04e1` | 12,017,464 | 1,751.0 | 67.29 | 5,340 | 23,260 |
| Reference at `1da6ec7` | 9,750,312 | 2,108.8 | 65.25 | 6,528 | 24,160 |
| Fused at `12a9cf4` | 9,767,032 | 2,113.0 | 66.81 | 5,644 | 23,480 |
| Ordinary with cues | 11,873,576 | 1,725.7 | 67.61 | 5,332 | 23,256 |
| Reference with cues | 9,606,184 | 2,077.0 | 66.25 | 6,524 | 24,156 |
| Fused with cues | 9,685,592 | 2,095.2 | 66.34 | 5,648 | 23,480 |

The fused library is 64,720 bytes smaller than the earlier reference.
The coefficient and cue changes also benefit the reference compiler.
With the same reader and synthesiser, the editable version still costs
79,408 bytes on disk. Of these, 64,524 belong to the compressed language
data. The median paired difference against the current reference is
+0.95 ms at first use, −0.004 ms per warm utterance and −676 KiB after
speech. Against ordinary rules built from the same source, fusion
saves 2,187,984 bytes, adds 28.1 ms at first use and adds 224 KiB
after speech. These timing differences describe one machine.

The compiled packs still matched `76eb586`. All 200 Linux tests ran
and passed. All 576 voice and event comparisons and five kernel
audio hashes matched. The reference-free x86 Linux build produced
the same embedded data and matched the original speech samples for
all 15 languages under QEMU. In a separate build, adding one
[instrument to the cues](RULES.md#english-word-groups) changed the
reading of *bass clarinet* in both dialects. The fish sentence and
*bass player* retained their original audio.

### English dictionary storage

The two English lexicons contain 125,605 common spellings. Explicit
insertions, deletions and variant-count edits saved less than 1 KiB
over the existing LZMA stream. Instead the compiler [packs a spelling
change and its reading count together](FORMATS.md#31-embedded-language-families)
and stores a stress marker with the phone that follows it. A separate
column of pronunciation lengths saved about 2 KiB more in trials.
Interleaving the lengths lets the reader process a single stream.

With the same language data as `0c7e6b1`, the two filtered sections
fell from 2,881,246 to 1,706,473 bytes. The release library fell from
9,283,368 to 9,215,608 bytes. The compiler checks the complete decoded
sections against the original 2,149,258 and 2,138,195 bytes. British
English still uses 77,561 copies, 45,905 substitutions and 10,540
literals. These counts describe the dictionary, independent of how
often a word occurs in speech.

Deferring the unused dictionary added 160 bytes to the library. With
ten interleaved rounds, first use of US English fell from 198.5 to
177.1 ms and British English from 185.8 to 170.2 ms. Anonymous memory
after opening fell by 828 and 1,072 KiB respectively. When both
locales are used the second open pays for that work. In eight rounds
with `--after en-US --language en-GB` the second open went from 81.4
to 104.4 ms. In the reverse order it went from 93.3 to 111.3 ms.

### English pronunciation lookup

The [blocked dictionary](FORMATS.md#31-embedded-language-families)
keeps stress on the first phone of a syllable and reuses the start
of the previous reading. A complete reading every 16 spellings
bounds the scan. The result owns the expanded pronunciation.
Decoding all the US entries before repacking them would add about
7 ms on the test machine. Instead, the decoder copies packed symbols
and restores only the prefixes at block starts.

A smaller decoded British dictionary originally made the loader
expand it eagerly. The rewrite script and its private copy of the
US pronunciation column together exceeded the new size. When the
US dictionary is already open we can read those pronunciations
directly from its immutable records. In the reverse order, the
British decoder still uses the original US input stream.

| Locale | Spellings | Readings | Decoded bytes at `00d54bd` | With packed readings |
|---|---:|---:|---:|---:|
| en-US | 125,651 | 134,582 | 2,149,258 | 1,151,775 |
| en-GB | 125,953 | 134,006 | 2,138,195 | 1,145,781 |

Every pronunciation, tag and variant order matched the standalone
version 2 dictionaries in both opening orders. The native release
library grew by 2,176 bytes to 8,828,264. Stored family data decreased
by 54 bytes. In 13 paired rounds pinned to one CPU, with 22 warm
utterances per round, the changes were as follows.

| Locale | First open ms | Warm speech ms | Anonymous KiB after open |
|---|---:|---:|---:|
| en-US | 238.1 → 222.4 | 6.48 → 5.98 | 4,800 → 3,224 |
| en-GB | 250.0 → 259.3 | 4.92 → 4.84 | 4,492 → 3,532 |

In nine rounds opening the other locale first, the second open
went from 137.8 to 132.0 ms for US English and 133.2 to 142.6 ms
for British English. Times vary with machine load.

### English spelling and sound alignment

Of the 125,651 US spellings, 33,177 extend the previous spelling.
Only 16,517 also extend the previous pronunciation. In a trial with
regular endings (including plurals, possessives and past tense), the
predicted edit was exact 14,424 times. A separate match flag for each
candidate and literal exceptions reduced the isolated compressed
pronunciation stream from 366,661 to 352,626 bytes.

[Aligning the entire spelling](FORMATS.md#31-embedded-language-families)
works better. The host chooses how to assign each phone to a letter
with a minimum-cost alignment. It favours common sounds, digraphs,
silent letters and occasional pairs of sounds for one letter. It
keeps all stress and syllable marks. A poor alignment can cost
extra bytes, but every selected fragment still comes from the
original reading. Only 41 readings, including abbreviations like
*BMW*, need a full literal because they have more than two phones per
letter. There are 8,736 choices across 2,092 occupied contexts.

| Isolated US pronunciation column | Compressed bytes |
|---|---:|
| Prefix lengths and packed phones | 366,661 |
| Regular endings and exceptions | 352,626 |
| Choices by current letter | 243,455 |
| Current and next letters | 205,913 |
| Also distinguish start, double, after vowel and other | 185,600 |
| Four-bit choices and three-byte fragments in the release build | 176,704 |

The native library went from 8,828,264 bytes at `c46f057` to 8,641,400.
The English family LZMA1 stream went from 778,956 to 589,219 bytes.
In 13 paired rounds pinned to a single CPU, first open went from
172.6 to 170.6 ms for US English and 179.7 to 177.2 ms for British
English. Warm speech went from 4.64 to 4.52 and 3.22 to 3.15 ms,
respectively. Anonymous memory after opening British English fell
from 3,532 to 3,304 KiB as the deferred US dictionary is smaller.
The two decoded dictionaries and every lookup stayed identical.

#### Compressing letter choices with the spelling

At 25,545 boundaries between readings the first phone agrees but its
stress mark changes. A shared spelling can still have a long sequence
of new choices. Forcing the longest possible prefix added 16,498 bytes
in an isolated alignment trial. Adjusting alignment costs according
to how often choices occurred saved only 479 bytes.

The [optional choice stream](FORMATS.md#31-embedded-language-families)
uses the current spelling, earlier phone, overlap with the preceding
word and position relative to primary stress. It encodes the exact
choice among recorded fragments. A letter with just one choice needs
no rank. The compiler compares compressed sizes with the original
four-bit columns. The isolated US pronunciation column fell from
176,704 to 116,214 compressed bytes, including 104,922 bytes for the
interleaved codes. The English family LZMA1 stream went from 541,190
to 480,712 bytes. Against `259d9c9` the all-language native library
went from 8,202,600 to 8,143,592 bytes.

The extra 134,936 bytes of temporary counters and state on x86-64
last for one dictionary load. Computing the four hash bases once per
index increased the library by 304 bytes and improved loading time.
In 19 paired rounds on one core, first use went from 189.4 to 247.8 ms
for en-US and 198.1 to 259.8 ms for en-GB. Warm medians were 4.55
to 4.58 and 3.15 to 3.20 ms. Anonymous memory after opening stayed
at 3,164 KiB for en-US and fell from 3,328 to 3,072 KiB for en-GB.

In a further 13 paired rounds, opening en-GB after en-US took
141.8 and 141.2 ms. Opening en-US after en-GB reads the US choices
again, taking 142.0 and 203.4 ms. This tradeoff keeps the ability
to defer the full US dictionary. The combined resident totals for
the two orders stayed unchanged. All 268,588 readings, their tags
and their variants matched the originals in both orders.

#### Using the sound before a letter pair

The compiler knows which fragments are unchanged when it shares a
pronunciation prefix. If the word continues in the same choice list,
the first changed sound must use a different rank. This allows the
[letter stream](FORMATS.md#31-embedded-language-families) to skip one
position in its unary code. An earlier rank stops being reliable at a
changed spelling boundary, where the following letter selects a
different list. The reader forgets that rank even if the corresponding
sound was retained.

The previous phone is especially useful in combination with the
current letter pair. Counting those together, looking one letter
further ahead and using the fixed coefficients above reduced the
choice stream from 104,922 to 87,265 bytes. The coefficients occupy
180 bytes. A trial coding a separate repeat flag for later ranks
in the overlap took more space. The 41 literal readings, the choice
lists and the phoneme strings are unchanged.

Against `6877e09`, the English family fell from 1,270,164 to
1,252,248 bytes and the pinned library fell by 17,024 bytes.
In 24 alternating rounds on one CPU, median elapsed CPU time from
engine creation through the first utterance went from 275.0 to
263.5 ms for US English and 282.2 to 273.2 ms for British English.
Warm medians changed by less than 0.02 ms. All 268,588 readings,
their tags and variant counts matched in both loading orders.

#### Shared English spellings

The [spelling filter](FORMATS.md#31-embedded-language-families)
stores the US column and byte edits to recover the British column.
It uses the fact that the words are sorted. When the dictionary goes
from *cats* to *dog*, four letters are dropped and the first new letter
must sort above c. No space is needed to choose between two ranges of
letters if only one is possible. Counts of recent letter combinations
help compress the remaining choices. They are discarded before
pronunciation lookup.

| Trial on the two spelling columns | Bytes |
|---|---:|
| Original columns together under LZMA1 | 202,004 |
| US column alone under LZMA1 | 198,032 |
| US column with whole-letter frequencies | 169,291 |
| US column with bit counts shared across fields by hashing | 162,260 |
| US column with separate counts for each field | 160,681 |
| US column with length groups and ranked suffixes | 153,249 |
| British edits alone under LZMA1 | 4,714 |

The whole-letter decoder took 125 ms and the shared bit counts 116 ms
in isolated trials on one core. Keeping rows of counts together and
using fixed coefficients took 59 ms. The coefficients only affect
coding cost.

Of the 125,651 spellings, 117,341 have just one reading. A unary
variant count gives those rows a one-bit code. After the first new
letter, sort the alphabet by increasing frequency at these positions.
This assigns the three shortest ranks to a, n and e. The resulting
letter codes use 762,837 binary choices in place of 840,406.
Indexing counts by the midpoint of each split leaves just 26 slots
per letter context. That makes room to precompute the four weighted
contributions for each field and count state. The scratch area for
either version fell from 433,216 to 418,566 bytes.

Against `056b531`, the complete English family saved 34,218 bytes.
The native library fell from 8,092,952 to 8,061,752 bytes. In 15 paired
rounds on one core, first use rose from 251.1 to 301.0 ms for US English
and 263.5 to 309.7 ms for British English. Warm medians rose by 0.08
and 0.10 ms. Anonymous memory rose by 144 and 156 KiB respectively
when opening just one locale. In nine paired rounds, opening the
second locale took 141.1 and 143.2 ms for British English after US
English and 201.9 and 201.8 ms in reverse. The combined memory totals
were unchanged. All 268,588 readings, including variants and tags,
matched in both orders.

The loader can reuse the largest requested section in the unpublished
pool for the spelling counts. It only borrows a section whose pages
will be written immediately. If none is large enough, the usual
temporary allocation still works. In 11 paired rounds against
`043545f`, anonymous memory after opening fell by 148 KiB for
either English locale, to 3,160 and 3,072 KiB. First use went from
300.3 to 313.6 ms and 309.7 to 309.9 ms. Warm medians changed by
at most 0.07 ms. The library grew by 288 bytes in the native build
and 272 in the pinned size check. The stored data are identical.

With ranked suffixes, the pinned library shrank by 6,368 bytes and
the English family by 7,694 against `6173d5a`. In 29 paired rounds
on one core, the median paired change through the first utterance
was −7.58 ms for US English and −6.77 ms for British English. After
opening, anonymous memory was unchanged for US English and rose by
4 KiB for British English. Both orders reproduced all 268,588 readings.

### British dictionary defaults

The [non-rhotic defaults](FORMATS.md#31-embedded-language-families)
account for 106,556 of the 134,006 British readings without any
additional change. A further 23,582 take one edit, 1,682 take two
and 166 take three. The remaining 2,020 use literal exceptions,
including 557 insertions. The compiler tests each complete reading
against the authored dictionary. It keeps both the source and
target prefix state independent from the edits.

| Trial on the isolated British rewrite stream | Compressed bytes |
|---|---:|
| One replacement from the left | 82,096 |
| Up to three from the left, with a separate literal column | 62,165 |
| Up to three from either end | 54,270 |
| Non-rhotic defaults and up to three from either end | 34,159 |

A fourth change saved only 81 bytes in the trial without defaults.
Broader vowel and final l substitutions saved about 1 KiB in an
early prototype and increased the number of rules. The release
keeps only the r changes. With the same inputs as `3ca7a79`, the
English family stream went from 589,219 to 541,190 bytes and the
native library went from 8,641,400 to 8,594,296 bytes.

In 11 paired rounds with 18 warm utterances per process, British
English opened in 181.1 ms in both builds. US English went from
170.6 to 165.3 ms and its anonymous memory from 3,220 to 3,144 KiB.
Every reading in both locales matched in either loading order.

### Sorted Chinese and Japanese dictionaries

The [ranked differences](FORMATS.md#31-embedded-language-families)
take advantage of the small number of characters that follow most
shared prefixes. In the Chinese dictionary, compressing ordinary
differences alone took 400,666 bytes. Counting only characters in
one list of 2,048 common letters took 314,523. Three frequency bands
and a separate sequence for first-character changes took 295,897.
The same trials took 172,495, 151,817 and 147,608 bytes in Japanese.
The family build saved 104,691 and 24,753 bytes respectively, relative
to `9c08afb`. The library shrank by 128,416 bytes to 9,282,744.

Binary search on each change slowed loading. Indexing the sorted
characters by blocks of 16 and writing UTF-8 directly dropped the
two-column replay from 51.82 to 31.54 ms. A full table with three
positions per scalar took 24.57 ms but required 392 KiB of scratch
space instead of 32 KiB. In seven interleaved rounds, first use of
Japanese went from 397.7 to 392.5 ms. The two Chinese locales went
from 178.2 to 171.0 and 176.1 to 170.2 ms. Anonymous memory after
loading stayed the same.

The Chinese dictionary has 348,974 spellings. Grouping the score
and part-of-speech indices by spelling length reduced an isolated
compressed stream from 296,327 to 274,397 bytes. Sorting by the
last letter instead increased the size of both columns. Combining
each score and tag into a single index also cost more. The library
fell from 9,107,832 to 9,086,440 bytes. Across seven paired rounds
the extra pass over existing spelling spans raised first-use CPU
from 163.1 to 168.0 ms for zh-CN and 160.9 to 166.3 ms for zh-TW.
The loaded tables and executable lookup path are unchanged.

Keeping [compressed spelling blocks](FORMATS.md#31-embedded-language-families)
in the runtime reduces the decoded Japanese dictionary from 8,488,777
to 5,604,362 bytes and the shared Mandarin lexicon from 4,534,564
to 2,547,185. Blocks of 16 allow binary search on their first
spellings and at most 15 suffixes to check. A trial retaining a prefix
of the block's first key for every suffix needed about 2.39 MB of
UTF-8 keys in Japanese. Keeping the preceding key's prefix in whole
16-bit characters needed 1.49 MB. The lookup never reconstructs an
entire block.

Against `05270c1` the library grew by 1,888 bytes. All 325,144 Japanese
keys and 348,974 Mandarin keys matched the standalone tables, including
every character prefix and three extra probes per key. All 697,948
Mandarin value cells matched in each locale. Nine paired rounds pinned
to one CPU with 16 warm utterances per process gave these medians.

| Locale | First use ms | Warm speech ms | Anonymous KiB after opening |
|---|---:|---:|---:|
| ja-JP | 355.0 → 335.2 | 5.75 → 5.45 | 11,544 → 8,728 |
| zh-CN | 208.5 → 204.6 | 9.10 → 9.04 | 6,192 → 4,248 |
| zh-TW | 181.0 → 176.2 | 7.99 → 7.81 | 6,180 → 4,236 |

The Mandarin lexicon has 408 scores and 55 parts of speech. Both
indices [fit in a single 16-bit word](FORMATS.md#31-embedded-language-families).
Of 348,974 spellings, 347,535 use one of the first 255 scores by
frequency. This leaves nearly all of the high bytes determined by
the part of speech. In isolated trials on the index bytes, grouping
by length took 273,719 compressed bytes. Ranking both dictionaries
by frequency took 271,710. Sharing the index and grouping low bytes
for the 16 most frequent tags took 267,878. Giving all 55 tags their
own groups took 267,966.

Every spelling, prefix and value cell matched for each locale.
Against `b2bad01`, the shared library fell from 8,831,384 to 8,826,088
bytes and the decoded lexicon from 2,547,185 to 2,198,211 bytes.
Anonymous memory after opening fell by 336 KiB per process. Across
nine paired rounds on one core, first use fell from 164.5 to
159.5 ms for zh-CN and from 163.0 to 159.2 ms for zh-TW.
Warm speech rose from 7.51 to 7.58 ms and 7.47 to 7.61 ms.

#### Grouping character changes

The more continuations a prefix has, the closer together their initial
characters tend to be in the sorted dictionary. The compiler compares
the [grouped order](FORMATS.md#31-embedded-language-families) with
the spelling order after compressing each, including the 64 extra
bytes of lengths. It restores the table and checks the original keys
and values. Lookup still reads the same blocks of 16 words.

On the Mandarin change codes alone, keeping spelling order took
290,639 compressed bytes. Separating the second character from later
ones took 276,737. Grouping by the number of continuations took
267,555, or 267,251 with a separate group for the second character at
each frequency. The same combined method took Japanese from 142,725
to 136,305 bytes. These figures exclude the alphabet and lengths.

Against `3a14eaf`, the full Japanese family saved 6,765 bytes and
Mandarin saved 23,227. The native library fell from 8,425,608 to
8,396,568 bytes. In 13 paired rounds pinned to one CPU with 16 repeats,
first use went from 332.1 to 339.1 ms for Japanese, 170.1 to 175.5 ms
for zh-CN and 167.6 to 173.0 ms for zh-TW. Warm medians were 5.28
to 5.52, 8.00 to 8.01 and 7.51 to 7.65 ms. Anonymous memory was
unchanged. All dictionary keys, prefix matches, readings, values and
1,297,321 connection costs matched.

#### Reusing familiar spelling suffixes

The last two characters of a longer entry often form a word in their
own right. Of the 75,733 final characters stored as suffix ranks in
four-character Mandarin entries, 52,632 end a shorter listed word.
The [suffix filter](FORMATS.md#31-embedded-language-families)
remembers the last 16 continuations of a character, distinguishing
final letters from internal ones. The decoder uses 128 KiB during
loading. It needs no second copy of the word list.

| Suffix ranks after compression | Japanese | Mandarin |
|---|---:|---:|
| Ordinary frequency order | 139,920 | 255,514 |
| Recent ranks in spelling order | 131,551 | 235,896 |
| Recent ranks in four position groups including lengths | 129,738 | 232,412 |

With half as much history the two columns cost about 4 KB more.
Doubling it saved about 2.7 KB. Grouping by preceding character
alone took 123,426 and 241,576 bytes before paying for the offsets
of 4,808 and 6,426 groups.

Against `1e30ce9` the Japanese family saved 10,084 bytes and
Mandarin saved 22,964. The native library fell to 8,092,952 bytes.
In 15 paired rounds on one CPU, first use went from 370.6 to 379.6
ms for Japanese, 208.0 to 210.3 for zh-CN and 205.7 to 208.4 for
zh-TW. Warm medians changed by at most 0.10 ms and anonymous memory
after opening fell by one 4 KiB page per process.

#### Coding Mandarin word tags

The [paired tag stream](FORMATS.md#31-embedded-language-families)
uses the existing binary rANS coder. The previous tag, length of the
shared prefix and last character of a word help estimate the next
part of speech. The estimate changes only the number of bits the
compiler spends on the tag. Lookup still reads the original paired
index and uses no estimates.

Compressing the old high bytes on their own took 92,729 bytes.
Moving the last tag seen for a spelling group to the front of the
list took more space. The new stream took 64,826 bytes. Trying five
additional groups of counts saved about 3 KiB more in a simulation
but took longer to decode. The low bytes still use LZMA. All
348,974 spellings, 1,016,065 prefixes and 697,948 value cells matched
in each locale. Tests also covered every possible high byte and
spelling block sizes from one to 64.

Against `1565fc9`, the shared Mandarin family went from 1,385,002
to 1,358,114 bytes and the native library from 8,271,672 to 8,247,368.
The decoder temporarily uses 128 KiB for the two spelling contexts.
In 17 paired rounds on one core, first use went from 181.3 to
206.7 ms for zh-CN and 188.7 to 205.8 ms for zh-TW. Warm medians
were 7.75 to 7.29 and 7.70 to 7.62 ms. Anonymous memory after
opening stayed at 3,664 and 3,652 KiB respectively.

Two short codes cover 190,249 of the 348,974 entries. The remaining
entries use a gamma code after two leading zeros. Adding counts for
the penultimate character and using fixed coefficients by word length
and code position reduced the stream from 64,826 to 58,627 bytes.
The three local tables now take 112 KiB. In 25 rounds on one core,
the tag decoder took 29.95 ms against 34.22 ms for `af1a643`.

### Mandarin character lookup

The [hexadecimal key index](FORMATS.md#31-embedded-language-families)
covers 41,860 Han characters, 18,590 Big5 keys and 8,178 GB 2312
keys. In the Han character table, the original keys took 17,806 bytes
compressed on their own. Gaps between code points took 6,025 bytes.
Presence masks took 5,988 and also support direct row lookup.
The sparse symbol tables retain their text keys because storing a mask
for every group of 32 would increase their loaded size.

The shared family saved 253,654 decoded bytes and 13,586 stored bytes.
Against `23a997d`, the library fell from 8,867,336 to 8,854,136 bytes.
All 2,446,677 hexadecimal keys and prefixes tested across the two
locales, including misses, and all 463,958 value cells matched the
standalone packs. In 11 paired rounds on one core, anonymous memory
after opening fell by 252 KiB for each locale. First use went from
173.6 to 175.4 ms for zh-CN and 172.5 to 168.4 ms for zh-TW.

All 13,407 characters with multiple readings repeat their primary
pronunciation at the start of the list. Storing only the remaining
[readings](FORMATS.md#31-embedded-language-families) with a zero
terminator reduced this column from 74,876 to 51,499 compressed
bytes. Storing indices into a shared syllable dictionary cost at least
54,649 bytes in trials with 64 to 4,490 entries. All reconstructed
cells matched, including the 28,453 dashes for no alternatives.
Against `9ab842b`, the shared library shrank by 22,752 bytes to
8,831,384. Over nine paired rounds with 16 warm utterances per
process, median first use went from 157.3 to 157.2 ms for zh-CN
and 156.1 to 155.4 ms for zh-TW. Loaded memory was unchanged.

### Japanese connection costs

The [connection cost matrix](FORMATS.md#31-embedded-language-families)
contains 1,128 distinct rows of 1,139 costs each. Scoring differences
against the chosen column pairs and then the chosen row pairs saved
6,315 bytes in an isolated table trial. Using only adjacent differences
at full width saved 4,896 bytes. Comparing absolute values instead of
differences added more than 250 KB. The refined search runs only in the
compiler and keeps the existing decoder. It saved 7,313 bytes across
the stored family compared with `70087c2`. The library shrank by 7,312
bytes to 9,411,160.

Keeping the [numeric costs](FORMATS.md#31-embedded-language-families)
in the embedded table removes a formatting pass and a binary search
per transition. Comparing every one of the 1,139 × 1,139 pairs with
the standalone pack gave identical costs, including the duplicate
rows. The decoded section went from 3,866,913 to 2,582,121 bytes.
Against `7f6d8c7`, the shared library grew by 192 bytes. Over nine
interleaved rounds with 14 warm utterances each, Japanese median first
use fell from 381.3 to 365.9 ms and warm speech from 5.76 to 5.14 ms.
Anonymous memory after opening fell from 21,052 to 19,796 KiB.

Allowing [references to later entries](FORMATS.md#31-embedded-language-families)
in the numeric table reduced the isolated compressed differences and
their reference lists from 553,786 to 541,663 bytes for rows alone,
and to 532,950 for both axes in the first trial. In a separate
experiment, narrowing the bands for small differences saved another
2,609 bytes on the class and difference streams. Iteratively adjusting
the bands by measured frequencies was more complex for similar gains.
Against `ee1d4fe` the complete family saved 22,940 bytes and the library
fell from 8,962,984 to 8,940,568 bytes.

The decoder uses 9,068 temporary bytes for the orders and visited
indices. All 1,297,321 class pairs matched. First-use CPU varied from
+6.7 ms over nine rounds to −11.4 ms over 15. Pinning both builds to
one CPU and reversing the starting order gave 410.1 to 419.0 ms over
15 rounds with 40 warm utterances each. Warm speech rose from 6.91 to
7.15 ms in that run, though the new ordering code runs only at load
time. Memory after opening stayed at 11,544 KiB.

### Sharing Japanese accent fields

Conjugated forms of different stems often go through the same
sequence of grammatical classes. The compiler tests a shared cost
change for each pair of classes, distinguishing transitions between
spellings from alternatives for one spelling. [Pair mode](FORMATS.md#31-embedded-language-families)
uses a fixed table with one lookup per cost at load time. The
correction for each entry preserves its exact signed cost.

On the 425,189 Japanese analyses, the isolated column with baselines
went from 742,251 to 699,391 filtered bytes and from 462,648 to
425,310 compressed bytes. Doubling the 32 KiB table saved just 218
more compressed bytes. Grouping by accent, length or final character
cost more even before adding lookup tables. Against `3d8b8bc`, stored
family data fell by 36,861 bytes and the library went from 8,904,056
to 8,867,336 bytes. In 15 paired rounds on one core, median first
use rose from 395.5 to 408.8 ms. Anonymous memory was unchanged.
Warm speech varied in both directions across runs. Only loading
uses the cost decoder.

For each dictionary cost, subtract the most common cost of its class.
Then store differences between nearby residuals in spelling order.
The first analysis of each spelling predicts the first of the next
spelling. In an isolated LZMA trial on 425,189 costs, the residual
stream took 461,051 bytes, excluding the baseline table. Taking
differences without class baselines took 471,535 bytes. Using
class medians instead took 466,776. With the new field headers,
baselines and decoder, the library fell from 9,036,312 to 9,017,464
bytes. First use of Japanese went from 360.9 to 359.6 ms over nine
paired rounds. The lookup table in memory is unchanged.

The [reading column](FORMATS.md#31-embedded-language-families) uses
79 katakana characters and has 158,525 empty readings. Keeping the last
nonempty prefix and encoding suffixes one character per byte reduced
the column's isolated LZMA size from 332,192 to 262,319 bytes. Clearing
the prefix after each empty reading took 272,943 bytes. The release
library shrank from 9,215,768 to 9,146,856 bytes. In nine rounds on
the same host, first use of Japanese fell from 391.8 to 375.6 ms
with unchanged anonymous memory.

The compiled Japanese dictionary has 325,144 spellings and 425,189
analyses. Just 648 distinct endings cover the final three accent
fields. The [grouped dictionary format](FORMATS.md#31-embedded-language-families)
stores each ending once. The leading class number of each analysis
also predicts its cost and accent. Grouping by class preserves the
sequence of similar spellings within each group. The encoder checks
the entire 16,935,032-byte table after reconstruction.

The [embedded dictionary](FORMATS.md#31-embedded-language-families)
can keep numbers, kana and shared accent endings in that form. This
avoids expanding them as text and parsing them again during speech.
The decoded section went from 16,935,032 to 8,488,777 bytes. An
exhaustive comparison with the standalone pack checked the 325,144
keys, 425,189 analyses in order, and 1,144,569 kana. Costs, classes,
tags, features and accent fields matched, including missing readings.

Compared with `c62dff5`, the shared library grew by 1,040 bytes and
the compressed family shrank by 56 bytes. In 13 paired rounds of 24
warm utterances, median Japanese first use fell from 405.5 to 357.8 ms.
Warm speech went from 5.56 to 5.35 ms. Anonymous memory fell from
19,796 to 11,544 KiB after opening and from 21,308 to 13,056 KiB
after speech.

The [kana ending filter](FORMATS.md#31-embedded-language-families)
can recover 307,404 characters in 153,660 analyses directly from
the spelling. For example, the last two characters of 食べる supply
ベル in the reading タベル. In an isolated LZMA trial the previous
reading stream took 262,563 bytes. Keeping the last complete reading
and copying matching endings took 239,906. Reusing the last two
stem characters in 48,832 readings reduced that to 223,240 bytes.
A trial reusing up to four characters instead took 227 KB. The reader
needs 32 KiB of temporary pair storage. All 425,189 analyses still
matched the standalone text.

Against `8c28d13` the stored family saved 39,727 bytes and the library
fell from 8,942,456 to 8,904,056 bytes. Across 11 paired rounds pinned
to one CPU, Japanese first use rose from 336.8 to 354.1 ms, and warm
speech from 5.67 to 5.69 ms over 18 utterances per process. Anonymous
memory after opening went from 8,728 to 8,732 KiB.

For comparison, compressing just the three original accent streams
together took 205,394 bytes. Grouping each stream by class took
171,046. Joining the fields into a dictionary and grouping its indices
took 128,505 with variable-length indices. We used two byte planes
for direct indexing. Including the trial directory and string lengths,
frequency order took 132,292 bytes against 135,422 for encounter
order and 176,142 for lexical order. Using byte offsets directly
took at least 163,703 bytes across those orders.

The spelling counts and class numbers took 149,621 compressed bytes
in separate trials. Encoding the 128 most common class sequences
and spelling out the rest took 123,244 bytes. Using one continuation
bit per class and short references for the 240 most frequent codes
took 120,286 bytes. The loader can check the row lengths as it
visits the class numbers without an extra array. This reduced the
release library from 9,146,856 to 9,117,960 bytes. Over nine rounds
first use of Japanese went from 377.9 to 371.5 ms.

The original cost stream compressed to 502,234 bytes on its own.
Grouping by class took 483,056. Keeping adjacent bytes of each
cost together took 487,854. Further grouping by ending took 485,097.
The selected approach uses one shared ordering for costs and indices.

Across the whole Japanese family the filtered input shrank by
1,960,723 bytes. The stored family shrank from 2,486,222 bytes to
2,395,060. At the original 16-entry fusion cutoff the all-language
library measured 9,594,968 bytes. The decoder and alignment cost
538 bytes, leaving a net saving of 90,624. This benefits both the
reference and editable builds.

#### Choosing between a class cost and a cost change

The most frequent cost in Japanese class 979 is 3,064 among
katakana-initial spellings, 12,462 for kanji and 13,707 for hiragana.
The [script filter](FORMATS.md#31-embedded-language-families) compares
such a direct prediction with the usual change in cost for each class
pair. For the trial it prefers short corrections and adds a penalty
of 11 bits per nonzero correction. The compiler compares compressed
streams and verifies the decoded table before selecting the result.

| Cost column in isolation | Compressed bytes |
|---|---:|
| Class pair changes | 425,310 |
| Also allow direct costs by class | 406,741 |
| Also distinguish the initial script | 380,319 |

Of 425,189 analyses, 200,837 used a direct cost, including 82,810
that needed no correction. The total number of exact predictions
rose from 113,522 to 139,009. Using the last character or reading
length instead of the initial script saved less. Falling back to a
class-wide default for infrequent groups saved only 150 more bytes.

Against `ba515dc`, the Japanese family fell from 2,000,145 to 1,955,105
bytes and the native library from 8,247,368 to 8,202,600. In 19 paired
rounds on one core, first use took 363.2 and 364.9 ms and warm speech
5.39 and 5.31 ms. Memory after opening stayed at 8,732 KiB. Every
analysis and connection cost matched the standalone tables.

#### Grouping direct cost corrections

The two predictions leave different kinds of corrections. A change
from the previous analysis benefits from spelling order. Corrections
to a direct cost repeat more often within the same grammatical class.
Keeping the changes in order and separating direct corrections into
64 groups by the low six class bits brings the isolated column down
from 380,319 to 366,720 bytes. Using 32 groups took 367,019 bytes.
Doubling to 128 saved just 33 more bytes and doubled the space needed
for the cursors. The 64 groups use 1 KiB of temporary pointers on
64-bit targets during unpacking.

Against `4b36161`, this saved 13,771 bytes in the family and 13,408 in
the native library. In 19 paired rounds on one core, first use took
365.1 and 360.5 ms and warm speech 5.31 and 5.22 ms. Private anonymous
memory stayed at 8,732 KiB after opening. All 425,189 analyses and
1,297,321 connection costs matched the original tables.

#### Grouping accent IDs by reading length

The same word class often has different accent patterns at different
lengths. Counting kana other than small vowels and small ya, yu, yo and
wa works well enough for grouping. The [accent filter](FORMATS.md#31-embedded-language-families)
still stores every original accent. It selects the new order only if
it compresses better and the result reproduces the compact table.

The accent column alone took 132,141 compressed bytes in class order.
Giving all 2,048 classes eight length groups each took 104,410. Using
512 class buckets and 16 lengths took 104,597, halved the counter
space to 32 KiB and saved another 800 bytes in the linked build. The
counters and kana reader now use the existing temporary scratch space.

Against `977af95`, the Japanese family fell from 2,027,795 to 2,000,145
bytes and the library from 8,298,280 to 8,271,672. In 21 paired rounds
on one core, the extra pass over the analyses brought median first use
from 348.9 to 366.1 ms. Warm speech took 5.23 and 5.30 ms. Anonymous
memory after opening rose by 4 KiB. All 425,189 analyses, 1,144,569
kana and 1,297,321 connection costs matched the standalone tables.

### Sharing Japanese readings across spellings

The [character reading lists](FORMATS.md#31-embedded-language-families)
keep 22,150 choices for 5,817 normalized characters. For example, the
same character 食 can supply タ in 食べる or ショク in a compound. A
short reading with a matching written ending helps establish the
initial choices. The compiler counts fragments across compounds,
then refines their assignment once. The loader never infers which
reading is correct. The compact table still contains the original
1,144,569 kana in the same order.

| Encoding of a Japanese analysis | Count |
|---|---:|
| Absent reading | 158,525 |
| Default choices, including the previous selection at the same position | 188,065 |
| One changed choice | 59,906 |
| Explicit list of choices | 14,031 |
| Literal reading | 4,662 |

The decoder uses the same temporary allocation as the earlier ending
codec. A mask for each group of 32 code points and a running count
locate the list for a character. A previous selection for that
character at the same position goes to the front of the list. This
helps adjacent forms with different endings. The original, ending
and fragment columns took 262,563, 223,240 and 137,491 bytes respectively
when compressed in isolation.

Against `470a0cd`, the Japanese family saved 85,534 bytes and
the native library fell from 8,594,296 to 8,510,040. In 20 paired
rounds pinned to one CPU with 24 warm repeats, first use went
from 313.0 to 316.1 ms and warm speech from 5.29 to 5.40 ms.
Anonymous memory stayed at 8,728 KiB after opening and 10,240 KiB
after speech. A 13-round comparison during other builds showed
a 31 ms startup increase. The larger delay did not persist when
we reversed the starting order after those builds finished.

### Choosing the release build

These trials predate the [ordered row formats](#release-measurements).
The historical sizes below document the choice of a fusion cutoff.

We varied the minimum number of entries eligible for fusion in
`fuse_rules` in [the model compiler](../tools/datac/kind_model.c).
Each trial used an otherwise identical source copy without any of
the 60 stage references. This table counts every language. Library
bytes include the loader, reader, synthesiser and data.

| Minimum entries | Library bytes | Stored data bytes | Expanded family bytes |
|---:|---:|---:|---:|
| 16 | 9,594,968 | 8,566,568 | 50,646,512 |
| 8 | 9,591,800 | 8,563,412 | 50,641,104 |
| 4 | 9,591,240 | 8,562,828 | 50,638,872 |
| 2 | 9,589,880 | 8,561,459 | 50,638,200 |
| 1 | 9,590,520 | 8,562,104 | 50,638,144 |

Two entries gave the smallest library. Fusing constant selectors
reduced the expanded size slightly and cost 640 bytes on disk.
The [French timing test](../tests/vectors/pack/t_fuse.zig) now
checks nine fused outputs and eight after an edit splits one entry.

We also tested `-Dprocedural` independently on the English cue build
at `b6ff9ba`. Calculating 8,705 acoustic midpoints saved 3,690 bytes
in the streams and 1,584 in the library. With the new dictionary
layout and cutoff the same 8,705 midpoints saved 3,688 stream bytes
and 2,416 library bytes, producing a 9,587,464-byte library.
The option remains off by default because the small saving requires
a further 32 KiB temporary index and extra work when opening a language.
In a separate six-round comparison against the release, the median
paired differences were +0.36 ms at first use, +0.028 ms per warm
utterance and 0 KiB after speaking. Both builds matched the original
576 WAV and event pairs.

The default `ReleaseSmall` build and the two-entry trial without
the reference files had byte-identical bundles. The compiler fused
126 of 231 timing outputs, 445 of 606 pitch outputs and 641 of 648
acoustic outputs. Their 1,630,497 diagnostic entries use 537,428
bytes of expanded checkpoints. The original source programs and the
fused answers agreed in 2,547,870 comparison regions. The four stages
of each language matched the separate reference check.

The following [six-round run](#measurements-for-the-first-fused-build)
used the same native Linux target and benchmark as before. Opening
and speaking times are sums of the 15 per-language medians. Memory
columns measure anonymous resident pages after speaking.

| All-language library | File bytes | First engine ms | Warm speech ms | Median KiB | Largest KiB |
|---|---:|---:|---:|---:|---:|
| Ordinary at `1ef04e1` | 12,017,464 | 1,729.7 | 66.38 | 5,340 | 23,260 |
| Reference at `1da6ec7` | 9,750,312 | 2,089.5 | 64.33 | 6,528 | 24,160 |
| Fused at `b6ff9ba` | 9,685,592 | 2,080.0 | 65.77 | 5,648 | 23,480 |
| Fusion trial with `-Dfuse-rules=false` | 11,782,968 | 1,717.9 | 67.13 | 5,336 | 23,256 |
| Historical `-Drule-vm=false` | 9,515,560 | 2,077.8 | 67.15 | 6,528 | 24,156 |
| Selected fusion cutoff | 9,589,880 | 2,056.8 | 64.37 | 5,644 | 23,484 |

Use the median of paired differences to compare like languages.
Against the same compiler with fusion off, the release saves
2,193,088 bytes on disk and adds 24.7 ms at first use and 228 KiB
after speech. Warm utterances took 0.148 ms less CPU time in this
run. Against the current reference it used 672 KiB less after speech,
1.43 ms less at first use and 0.175 ms less per warm utterance.
Small timing differences can reflect variation between runs.

The editable release beats the earlier reference by 160,432 bytes.
Compared with the current reference, it needs 74,320 more bytes,
including 59,394 in language data. The original Clarus library at
`36d248a` measured 11,961,688 bytes. The release saves 2,371,808
bytes against that build.

The release contains 8,561,459 bytes of compressed language data,
including 2,917,994 bytes of branch streams. The other 1,028,421 bytes
include code, constant tables, ELF metadata and alignment. Holding
that part fixed, reaching 7,000,000 bytes would require saving another
2,589,880 bytes of language data. Reaching 5,000,000 would require
saving 4,589,880. Even removing all branch streams would leave
6,671,886 bytes and lose the corresponding speech decisions.
These figures describe that earlier design and give no lower bound
on other lossless representations.

### Release checks

At the time of the fusion trial, the Linux distribution passed
all 200 tests with ECI and Speech
Dispatcher enabled. The source viewer passed its 26 tests. A
reference-free edit changed the musical reading in both English
dialects while preserving the two controls. The 576 voice cases
matched all 47,866,670 WAV bytes and 847,161 event bytes from
original Clarus. The release retained all 39 original public symbol
names and versions. Both kernel modules built with warnings treated
as errors. The five audio hashes matched in a Linux 7.3.9 x86-64
guest under QEMU.

Each runtime comparison below used one sample per language and
compared the segment file (L3), parameter track points (L5),
frames (L6), events and WAV output with `36d248a`. The
32-bit x86 build omitted the 60 stage reference files. Its generated
bundle and the cue and coefficient tables matched the native build.

| Target | Library bytes | Check |
|---|---:|---|
| x86-64 Linux | 9,589,880 | Native, 15 matches |
| x86-64 Linux with `-Dprocedural` | 9,587,464 | Native, 15 matches |
| x86 Linux musl | 9,500,372 | QEMU, 15 matches |
| ARM64 Linux musl | 9,551,280 | QEMU, 15 matches |
| Windows x64 with ECI | 9,652,224 | Cross-compiled `clarus.dll` |

The separate Windows `eci.dll` occupied 9,659,904 bytes. Neither
Windows DLL was exercised on Windows in this run. Only x86-64 kernel
build headers were available. The 32-bit tests cover user space.
The x86 filter, cue and branch decoder objects had no unresolved
64-bit division or remainder helpers.

## Reading a layout

Each file starts with the [data header](FORMATS.md) and `#: kind layout`
followed by `timing`, `pitch` or `targets`. Feature declarations
(`vocab`, `special`, `uses` and `set`) and named time shapes (`shape`)
use the model syntax. A `pool` declares a record type. The rule programs
supply its values. There are no `rec` rows in a layout.

```text
map NAME FEATURE_SET int|ms [track]
map NAME FEATURE_SET record POOL [track]
```

The lines after `map` number entries consecutively from zero. Each row
starts with one number or an inclusive range followed by zero or more
tests. Write `feature@set` for membership, `feature=value` for equality
and `feature<limit` for a strict upper bound. End the map with `end`.

Spell a single category directly. For example, US English timing
previously used `snd@s4` along with `set s4 sound 29`. The same
condition is now `snd=s`. This removes 15,804 one-element declarations
and makes 280,835 comparisons explicit, including 160,467 with named
values. Other sets keep their identifiers so existing references are
stable. The 45 source maps together are 865,517 bytes shorter.

Compared with `cd3d1e8`, 181 fewer compiled masks and shorter guards
save 1,704 expanded bytes. The separate instruction streams shrank
by 369 bytes. The main compressed streams grew by 1,529 bytes, mostly
from a different parse of the Finnish family. The shared library
grew by 1,168 bytes to 9,283,912. This change primarily helps readers.

To read a map by hand, start with an empty list of conditions. Append
the tests on the next row. For each number on that row, check whether
all the current conditions hold. The first match wins. If the conditions
fail, drop the last condition and try the next number. The last entry
has no conditions and covers the remaining inputs.

For example, given a sound set `s0`, this illustrative map has three entries.

```text
map example local ms
  0 snd@s0 v_head<65
  1..2
end
```

| Entry | Context |
|---|---|
| 0 | Sound in `s0` and `v_head` below 65 |
| 1 | Sound in `s0` and `v_head` at least 65 |
| 2 | Sound outside `s0` |

The compiler checks consecutive numbering, valid feature and set names,
a maximum nesting depth of 128 and a single final fallback. Every map
requires a corresponding rule program. Even a constant has an entry 0.
The compiler resolves record references before emitting the final program.
In pools used entirely by selectors, frequently returned records get
shorter operands. Fixed-width band references do not affect that ranking.

An accent map binds its output to a group of fields, as in this excerpt
from the [Italian pitch layout](../lang/itit/data/pitch.layout).

```text
pool law plain
  fields rh 8
end

map law-h pitch record law
  0 rh
end
```

The group declares the field count. [Accent rules](ACCENTS.md) give the
ordered rows and values. A `probe NAME FEATURE=VALUE ... [@N]` stores a
self-test input and an optional expected entry. The compiler computes
the expected result from the rules. Five timing layouts also retain the
existing `form speed 2` integer scaling formula and its numerical `check`.
Those formulas were already independent of tree predictions.

## Provenance and reproducibility

The layouts retain the vocabulary, shape identifiers, measured guards,
entry order, accent field signatures and check inputs from the Clarus
models at `3e41be0`. The [flat answer sheets](../tests/expected/README.md)
record the answers at `2043e47`. A digest in each sheet locks the
corresponding layout. An intentional change to the input partition needs
a review of both the sheet and the numbering. Ordinary speech edits
change the rules alone.

To audit a change in notation against a checkout at `cd3d1e8`, run
`python3 tools/dev/layout.py --compare /path/to/old/checkout`. It
checks feature bindings, probes, each numbered row and the complete
answer sheets. Only the exact layout digests may change in the sheets.
Each digest must match its own layout. The compiler still checks the
current digest on every verification build. The singleton rewrite
changed 31 digests and no answers. Use
`tools/dev/compare_packs.py --compare-rows OLD.log NEW.log` to compare
all compiled ordered programs after resolving guard dictionaries,
single-member sets, record IDs and local answers. This mode checks
the ordered programs only. The default compares all sections byte
for byte except manifests.

Use `--compare-release` instead of `--compare-rows` to include the rest
of each pack in the comparison. It checks the feature and time-form
tables, each other output in order and all embedded check inputs,
expected answers and diagnostic entries. It resolves guard sets,
accent records and the constant record selectors in these 45 sections.
It rejects other selector shapes. The remaining 257 sections, including
the English spelling models, must match byte for byte. Manifests
can differ when input files change. Run the compiler checks as well
to validate the lookup indexes in each build.

Run `python3 tools/dev/layout.py --check-entries` with Python 3.10 or later.
It checks all 45 layout digests, output names and answer counts, then
finds one concrete input per reachable diagnostic entry. Narrow the
check with `--language kokr --stage timing`. The entry numbers include
378 unreachable cases so later IDs stay stable. The [entry comparison](RULES.md#comparing-every-reachable-entry)
checks the 1,630,417 reachable entries against the compiled rules.
