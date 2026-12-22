# Checking the editable speech programs

The comparison uses `74a9578` as its baseline. The candidate engine
was built at `42a2bec`. The pack comparison tool was added at
`cedc7d6`. Both builds use all 15 languages and the same release
settings. The default candidate reproduces the original programs.
[Linden](STYLE.md) is a creative variation selected separately.

## What changed

| Input | Change | What stays fixed |
|---|---|---|
| [Voice setup](VOICE.md) | Shared and local settings describe resting frequencies, bandwidths and piecewise formant shifts in 27,506 bytes. | The original 15 voice models remain available for independent checks. The compiled programs occupy the same 31,188 bytes across the unpacked packs. |
| [Pitch heights](HEIGHTS.md#conditional-pitch-changes) | 3,106 conditional offsets in 24 files across 13 languages replace pairs of explicit heights. This saves 46,081 source bytes. | Larger differences, multi-column answers and tonal contours keep their explicit forms. |
| [English spelling families](VERBS.md) | One shared file groups 8,040 families and 1,710 individual spellings. This saves 840,931 source bytes. | Both readers receive the same 33,870 forms and ambiguity tags. |
| [Performance program](STYLE.md) | Six channels can respond to syllable stress. Linden uses nine instructions and a terminator. | The default build omits the interpreter and the program. |

These are different kinds of evidence. A grouping of old predictions
can be exact even when the underlying linguistic explanation is
unknown. The [voice](../lang/voice.rules) and pitch sources retain
their measured status and earlier provenance is unverified. The English
forms retain the [existing WordNet attribution](../notices/oewn.txt).
The interpreter and the Linden settings were authored here. They
operate on top of the existing language data.

## Reproduce the checks

Use two checkouts with separate Zig caches. Set `BASE_SRC` to the
absolute path of the `74a9578` checkout. Keep both caches until the
last comparison. The host checks use the original reference files.
From the candidate checkout run the following commands.

```sh
set -e
BASE="$BASE_SRC/zig-out/base"
(cd "$BASE_SRC" && zig build install check-rules -Doptimize=ReleaseSmall -Dwerror -j1 \
  --prefix zig-out/base >check.log 2>&1)
zig build install kernel-src check-rules -Doptimize=ReleaseSmall -Dwerror -j1 \
  --prefix zig-out/base >check.log 2>&1
python3 -B tools/dev/compare_packs.py "$BASE_SRC/check.log" check.log --reference-root "$BASE_SRC"

zig build install -Dstyle=docs/examples/linden.style -Doptimize=ReleaseSmall -Dwerror -j1 --prefix zig-out/linden
python3 -B tools/dev/compare_stages.py "$BASE" zig-out/base
python3 -B tools/dev/compare_speech.py "$BASE" zig-out/base --voice-sweep --jobs 1
python3 -B tests/tools/test_rule_view.py
python3 -B tests/tools/check_style.py zig-out/base zig-out/linden --all-languages
```

All 75 program sections matched the independent reference checks.
The compiler reported 2,548,224 comparison regions for 1,233 outputs,
1,630,543 diagnostic entries and 6,455 ordered accent rows. The
segment checks covered 9,547 regions and 36,010,008 enumerated contexts.
The default packs contain 1,212 fused maps, 273 other rule outputs and
16 segment decisions, with zero unmarked reference tree outputs.
At that revision the fused maps ran as binary trees. See the [current format and measurements](LAYOUTS.md#where-trees-still-run) for the later migration. All 302 non-manifest
sections also matched the baseline packs byte for byte. The
[pack comparison](../tools/dev/compare_packs.py) takes paths from the
two local compiler logs and checks the contents, counts and schemas.
It requires one successful audit per language. It reports changed
manifests separately because these record source paths and contents.

The voice sweep compared 576 pairs of renders. All 47,866,670 WAV
bytes and 847,161 event bytes matched. Both native libraries also
retained all 39 exported symbol names and types.

One passage per language matched for WAV and ten traces, including
the segment plan, pitch and acoustic targets, frames and events.
An independent build with `-Drule-vm=false` also matched the editable
build for L3, L5, L6, LE and WAV on those inputs. These samples check
the complete pipeline. The section comparisons cover choices that
the samples never exercise.

The Linux distribution suite included ECI and Speech Dispatcher.
All 203 tests passed with no skips. Another 27 Python inspector tests
passed. The [editing exercises](VOICE.md#check-an-edit) include an
intentional formant change and a [pitch preview](HEIGHTS.md#conditional-pitch-changes).
Across all 15 passages, Linden changed 308 of 454 segment durations
and preserved the tested linguistic plan fields. No listening panel
evaluated naturalness.

## Native measurements

The x86-64 Linux libraries used Zig 0.17.1 and `ReleaseSmall`. To
repeat the measurement, choose an available CPU and run all three
builds on that CPU in a single invocation.

```sh
taskset -c "$CPU" python3 -B tools/dev/bench_speech.py "$BASE" \
  zig-out/base zig-out/linden --rounds 6 --repeats 24
```

The [benchmark](../tools/dev/bench_speech.py) rotates build order and
starts a fresh process for each language, build and round. It times
the first engine after loading the library. It then warms up once and
averages 24 renders of the same text. Each time column sums the 15
language medians, in milliseconds of process CPU time. The memory
columns show the median and maximum across languages of the median
anonymous memory growth after speech, relative to library load.
These readings exclude file-backed mappings and do not measure peak
memory.

| All-language library | File bytes | First engine ms | Warm speech ms | Median KiB | Largest KiB |
|---|---:|---:|---:|---:|---:|
| Baseline `74a9578` | 9,589,880 | 1,988.36 | 63.53 | 5,640 | 23,484 |
| Default | 9,590,152 | 1,971.07 | 64.43 | 5,644 | 23,480 |
| Linden | 9,591,256 | 2,009.55 | 65.36 | 5,644 | 23,480 |

The default build grew by 272 bytes in `.rodata`. Its `.text` section
stayed at 809,127 bytes. Adding Linden costs another 1,104 file bytes,
including 1,049 bytes of `.text` and a 37-byte program. Linden changes
the number of output samples, so its rendering time includes a
different amount of synthesis work.

Warm speech took 1.4% more CPU time in total for the default build
in this run. Pairing each language with its own baseline gives median
changes of −0.990 ms to open an engine, +0.033 ms per warm utterance
and 0 KiB after speech. For Linden the corresponding changes were
+0.945 ms, +0.099 ms and 0 KiB. Small differences can vary with CPU
load and code layout.

An earlier version at `8c30c0e` put the adjustment and the normal
timing calculation in a helper even with the style disabled. Two
separate runs measured about 4% more warm speech CPU time than the
baseline. Restoring the original default timing path while keeping
the new data improved that result. The revised code excludes all
three lead adjustments at preprocessing time unless a style is
selected. Code placement can affect timings, so the trial cannot
isolate the cost of a single call.

## Portability

* The 32-bit x86 Linux musl build omitted every `.clm` file. It produced
  the same generated pack bundle as the x86-64 build. Its 9,500,708-byte
  shared library passed the same 15 WAV and trace comparisons under
  `qemu-i386`. Use `--emulator qemu-i386` with `compare_stages.py`.
* Both ordinary and Linden modules compiled against Linux 7.3.9 x86-64
  with warnings treated as errors and the kernel stack limit enabled.
  The QEMU [kernel self-test](../port/linux-kernel/selftest/clarus_selftest.c)
  matched all five hosted sample counts and hashes for each build.
  The ordinary hashes also matched the checked-in references.
* Windows x64 core and ECI DLLs cross-compiled. The Linden static
  library cross-compiled for x86-64 UEFI using declarations for the
  [firmware C library surface](../README.md#uefi-firmware).
  Runtime testing covered Linux. The Windows and firmware checks
  covered compilation only.
