# Editing acoustic targets and voice adjustments

A sound has a sequence of acoustic targets. A change of voice can move
some targets and leave others alone. The German nasal adjustment is a
short example from [targets.rules](../lang/dede/data/targets.rules).

```text
group nasals G m n

adjust FNP FNZ
when sound=nasals voice=female -> +50Hz*2 +100Hz
when sound=nasals -> keep*2 keep
otherwise -> keep*2 keep*2
```

FNP is the nasal pole frequency and FNZ the nasal zero frequency.
For a female voice, raise both pole targets by 50 Hz and the single
zero target by 100 Hz. For other voices the same nasal has two pole
targets and one zero at the original frequencies. A different sound
keeps two points on each track.

The number of points matters even for **keep**. Clarus first computes
the usual shared voice adjustment. If the number of points on a track
differs from what the rule expects, that shared result stands. With
matching counts each point uses the rule on its original value, followed
by the shared track-specific transformations. A voice that only needs
the shared adjustments bypasses these programs altogether.

## Try an edit

Build with `-Drule-vm`. Trace a nasal in German with the following
command at the root of the checkout in Bash.

```sh
zig build host
zig-out/host/clarus-datac --explain targets/FNZ.voice \
    lang/dede/data/{phones.tsv,mouth.tsv,targets.clm,targets.rules} \
    snd=m v_class=1
```

The trace shows record `2 100 0`, original entry 1 of 3, and the line
of the first rule in `targets.rules`. Change `+100Hz` to `+75Hz` in
that file and run the command again. The record becomes `2 75 0`.
The pole remains unchanged. The two surrounding numbers identify
a linear adjustment with no tilt contribution.

`zig build -Drule-vm` accepts a deliberate edit. `zig build check-rules`
compares it with the original measurements and will print a differing
context. Restore the original frequency for an exact match.

## Holding tracks over a shared time span

The [British English program](../lang/engb/data/targets.rules) sets
flutter (FL), the tracheal pole frequency (FTP) and the tracheal zero
frequency (FTZ) over the same interval. These are targets of the
default voice, before the adjustments described above.

```text
hold FL=0 FTP=250Hz FTZ=250Hz
when join=none,pause after!=pause -> omit
when next-join=none -> transition-end..syllable-end
otherwise -> transition-end..release
```

If a sound follows another within a syllable or across a pause boundary,
skip these points unless the preceding sound is a pause. When another
sound follows within the same syllable, hold the levels until the end of
the syllable. Otherwise end them at the start of the release. A sound
with no release uses its own end time for that anchor.

A `hold` block names one to three tracks. Give FL an integer level and
FTP and FTZ a frequency in Hz. Levels are in the range 0 to 32767.
`omit` emits an empty point list. The four available intervals combine
either `start` or `transition-end` with either `release` or
`syllable-end`. Each produces two equal values at the named times.
The usual point timing adjustments in [targets.c](../src/model/targets.c)
still apply.

A line can override any subset of the levels. The German pause
exception raises both frequencies to 500 Hz. Inspect it using

```sh
zig-out/host/clarus-datac --explain targets/FTP \
    lang/dede/data/{phones.tsv,mouth.tsv,targets.clm,targets.rules} \
    snd=0 ju_before=2 ju_after=2
```

Try replacing `FTP=500Hz` with `FTP=425Hz` in that rule. The zero
stays at 500 Hz. The compiler shares a single program between outputs
with identical instructions, values and diagnostic mappings. An edit
that changes only the pole automatically separates the two programs.

Use `--symbols` when passing sound names to `--eval` or `--explain`
with a compiled `--pack`. For source files the compiler already knows
the vocabulary. Source inspection also shows the line that won.

## Syntax

Each file declares `kind adjustments` and `origin measured` with source
and corpus headers. Use a single track or two tracks on the `adjust`
line. Each subsequent voice rule supplies one answer per track in that order.
All conditions on a line must hold. The first matching line wins.
An unconditional `otherwise` ends the block. The compiler rejects
unreachable lines, repeated tracks, duplicate predicates on a line and
unknown names. A block supports 255 lines and up to 16 distinct tests
including any extra tests for diagnostic entry numbering.

| Condition | Meaning |
|---|---|
| `sound=m`, `after=d`, `before=p` | Current, preceding or following sound in the language inventory |
| `sound=nasals` | Membership in a previously defined group |
| `voice=female` | Voice class at least 1, including small female and female whisper |
| `voice=small-or-whisper` | Voice class at least 2 |
| `next-stress=none` | The next syllable has stress code zero |
| `join=syllable` | A syllable boundary just before this sound |
| `join=internal` | No boundary or a syllable boundary just before this sound |
| `join=none,pause` | No boundary or a pause boundary before the sound |
| `join=none,word,pause` | Also include a word boundary |
| `next-join=none` | No boundary after the sound |
| `syllable=only`, `syllable=first`, `syllable=mid,last` | The sound is alone, first of several, or later in its syllable |
| `phrase=first` | The sound is first in a phrase of several sounds |
| `onset=none` | No sound folded into this sound's transition |
| `sound=pause`, `after=pause`, `before=pause` | Test the pause sound of this inventory |

Use `!=` to negate a test. Named sounds use the inventory's spellings
and escapes, including `\xA4` for the pause in Chinese. A group can
list `edge`, the missing-neighbor marker. `group other except m n`
includes every inventory sound except m and n. `group left context-except
m n` also includes the edge. Negating membership in either group
includes out-of-inventory values. This distinction preserves the original
fallback for unusual inputs.

| Answer | Effect on one point |
|---|---|
| `keep` | Keep the default voice's target before shared track transformations |
| `idle` | Start from the chosen voice's idle value for OQ, DI or a bandwidth B1 through B5 |
| `+50Hz`, `-50Hz` | Add a signed, nonzero 16-bit offset to FNP, FNZ or a bandwidth, clamping the result at zero |

Append `*2` for two identical adjustments. OQ is the open quotient and
DI is the degree of irregularity. The rules here describe the measured
choices of adjustment. The arithmetic for a particular voice lives in
[voice.c](../src/model/voice.c).

## Exceptions worth hearing

- [US English](../lang/enus/data/targets.rules) preserves both zero
  targets after a glottal stop. After d, the following sound also matters.
- [Finnish](../lang/fifi/data/targets.rules) can lower the zero before an
  unstressed p. A preceding syllable boundary changes the result on m.
- [Japanese](../lang/jajp/data/targets.rules) lowers the pole on m after N.
  It lowers the zero on m after any nasal for a female voice.
- [Brazilian Portuguese](../lang/ptbr/data/targets.rules) distinguishes
  two-point M from single-point nasals and applies the larger shift to
  the small and whisper classes.

## Origin and verification

The groups, paired rules and exceptions were written from the conditions
and measured records of the local Clarus `targets.clm` files at commit
`36d248a`. The common pole and zero shifts are an interpretation of those
records. Their earlier training history has not been independently
verified. No external implementation material was consulted for this work.

The original files still supply the reference outputs, feature bindings,
pooled values and the other tracks. The compiler interns a new value when
an edit needs one. A rule build omits the selected trees from the runtime.
The current files replace all 28 nasal voice outputs plus 22 open
quotient, irregularity and bandwidth outputs across 15 languages.
The 15 shared spans replace 45 more outputs. In US English the original
two branches for syllabic L and other sounds agree. A single timing
rule covers both and inspection preserves the separate entry numbers.

The compiler partitions each signed input at every threshold and on both
sides of equality and membership values. It joins ranges on an axis only
when every reference and authored predicate has the same truth value.
One example from each remaining combination covers every possible input.
During checking, the source must select the reference record. The
compiler then reopens the serialized model and compares every element,
record width and entry number, with and without tracing.

Several original entries can give the same adjustment. The compiler
adds a diagnostic test only when two distinct entries would otherwise
share the same key. It drops conditions from each diagnostic case while
the remaining combinations still identify the entry unambiguously.
Normal synthesis skips all diagnostic-only tests and cases.
