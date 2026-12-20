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

## Adjusting bandwidths

B1 through B5 control the widths of the five formants. A wider band
gives a less sharply resonant peak. The rules here change the width
when changing voices. The original targets for the default voice
still come from the acoustic model.

This [British English rule](../lang/engb/data/targets.rules) uses
`group nasals G m n` from the same file.

```text
adjust B1
when voice!=female -> keep*2
when sound=b,d,s -> idle*2
when before=nasals next-join=none -> idle+150Hz*2
when sound=G -> narrow(30Hz)*2
otherwise -> idle*2
```

For a female voice, start with the voice's idle width. Add 150 Hz
before a nasal in the same syllable unless the current sound is b, d
or s. On G away from this context, subtract 30 Hz for the regular
female voice or 20 Hz for small female and whisper voices. The
subtraction stops at zero. Shared bandwidth adjustments for voice
and head size still apply.

`narrow(NHz)*2` expresses the recurring two-thirds relationship.
Use it in a single-track B1 block with a positive multiple of three,
at most 32766. Classes below 2 get the full reduction, classes 2 and
above get two thirds. Handle male voices separately with `keep*2`
where needed. The compiler expands the line into two rows with the
same source location. If only one class can reach this line, use
`idle-NHz*2` for the exact reduction instead. Several French and
US English exceptions work this way.

Try the following commands. Both refer to the same rule, with
reductions of 30 and 20 Hz and diagnostic entries 6 and 7.

```sh
for class in 1 2; do
    zig-out/host/clarus-datac --explain targets/B1.voice \
        lang/engb/data/{phones.tsv,mouth.tsv,targets.clm,targets.rules} \
        snd=G v_class="$class"
done
```

Change `30Hz` to `27Hz` on this line. The two reductions become
27 and 18 Hz. The trace reports the width change before the shared
transformations. In [Mandarin](../lang/zhcn/data/targets.rules),
watch for a single `keep` after _V before a pause. Its conditions
differ across the five bands. Adding `*2` would change the point count.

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
unknown names. Each block supports 255 compiled rows, 127 source tests
and up to 128 distinct tests including diagnostics. At most 255
diagnostic entries can be retained.

| Condition | Meaning |
|---|---|
| `sound=m`, `after=d`, `before=p` | Current, preceding or following sound in the language inventory |
| `two-back=m`, `two-ahead=n`, `three-ahead=Z` | Sound at the stated distance |
| `sound=nasals` | Membership in a previously defined group |
| `voice=female` | Voice class at least 1, including small female and female whisper |
| `voice=regular-female` | Voice class 1 only |
| `voice=small-or-whisper` | Voice class at least 2 |
| `stress=primary`, `next-stress=none` | Current sound or next syllable, using none, primary, secondary or mandarin |
| `next-class=vowel`, `previous-class=stop` | Neighbor's manner class |
| `nucleus=yes` | Current sound is the syllable nucleus |
| `same-syllable-ahead=yes`, `same-word-ahead=no` | Compare the current sound and the sound two places ahead |
| `syllable-size=under-5` | Syllable contains fewer than five segments |
| `interior=under-148ms` | Current duration minus its lead is below 148 ms |
| `next-transition=under-43ms` | Following segment's lead is below 43 ms |
| `join=syllable` | A syllable boundary just before this sound |
| `join=internal` | No boundary or a syllable boundary just before this sound |
| `join=none,pause` | No boundary or a pause boundary before the sound |
| `join=none,word,pause` | Also include a word boundary |
| `next-join=none` | No boundary after the sound |
| `syllable=only`, `syllable=first`, `syllable=mid,last` | The sound is alone, first of several, or later in its syllable |
| `phrase=first` | The sound is first in a phrase of several sounds |
| `onset=none`, `next-onset=h` | Current or next folded onset, using none, h, glottal or hh |
| `sound=pause`, `after=pause`, `before=pause` | Test the pause sound of this inventory |

Use `!=` to negate a test. For a list of sounds or named categories,
separate alternatives with commas and no spaces. For example,
`sound!=b,d,s` excludes all three sounds. The names for joins are
none, syllable, word, phrase, pause and edge. Manner classes are none,
vowel, diphthong, glide, liquid, nasal, fricative, affricate, stop, flap,
glottal, syllabic and pause. Numeric thresholds range from 0 to 32767.

Named sounds use the inventory's spellings
and escapes, including `\xA4` for the pause in Chinese. A group can
list `edge`, the missing-neighbor marker. `group other except m n`
includes every inventory sound except m and n. `group left context-except
m n` also includes the edge. Negating membership in either group
includes out-of-inventory values. This distinction preserves the original
fallback for unusual inputs. In a sound list, `unlisted` matches any
integer outside the inventory except the edge. For example,
`sound=G,edge,unlisted` handles G and any out-of-inventory value.

| Answer | Effect on one point |
|---|---|
| `keep` | Keep the default voice's target before shared track transformations |
| `idle` | Start from the chosen voice's idle value for OQ, DI or a bandwidth B1 through B5 |
| `idle+150Hz`, `idle-40Hz` | Add a signed, nonzero 16-bit offset to the voice's idle bandwidth and clamp at zero |
| `narrow(30Hz)*2` | Reduce both B1 idle widths by 30 Hz or 20 Hz according to voice class |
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

The groups, formulas, paired rules and exceptions were written from the conditions
and measured records of the local Clarus `targets.clm` files at commit
`36d248a`. The common pole and zero shifts are an interpretation of those
records. Their earlier training history has not been independently
verified. No external implementation material was consulted for this work.

The original files still supply the reference outputs, feature bindings,
pooled values and the other tracks. The compiler interns a new value when
an edit needs one. A rule build omits the selected trees from the runtime.
The current files replace all 28 nasal voice outputs, 14 open
quotient and irregularity outputs, and all 75 bandwidth voice outputs
across 15 languages. The 15 shared spans replace 45 more outputs. In US English the original
two branches for syllabic L and other sounds agree. A single timing
rule covers both and inspection preserves the separate entry numbers.

For the bandwidths, we grouped regions with equal measured actions,
merged adjacent groups and removed redundant conditions. The adjustments
always use a single operation across both endpoints, with five
one-point exceptions in the Mandarin model. Comparing reductions
across voice classes yielded the two-thirds formula in 62 source
lines. These are exact descriptions of the measured choices. Some
long sets of contexts, particularly in German and Brazilian Portuguese,
still lack a phonetic explanation.

The compiler partitions each signed input at every threshold and on both
sides of equality and membership values. It joins ranges on an axis only
when every reference and authored predicate has the same truth value.
It then splits regions only on unresolved tests that can affect the
reference, selected rule or diagnostic entry. When all three are fixed,
one example covers that region. The verifier limits a feature to 64
distinct truth patterns and a program to one million regions.

During checking, the source must select the reference record. The
compiler reopens the serialized model and compares every element,
record width, time anchor and entry number, with and without tracing.
A mismatch reports the source line and a concrete input.

For an independent check build the original host compiler in a
separate prefix, then build the current host compiler. For example,
if the original prefix is `work/baseline`, run

```sh
zig build host
python3 tools/dev/compare_targets.py work/baseline zig-out
```

This compiles two separate packs in a temporary directory for each
language. It checks every local record output in both packs with the
same numeric inputs and compares the values and diagnostic entry
numbers. The default 512 contexts per language include threshold
neighbors and signed extremes. Use `--language engb` to isolate one
inventory or `--samples 2048` for more coverage. This sampled check
supplements the compiler's exhaustive region check.

Several original entries can give the same adjustment. An independent
list of diagnostic clauses preserves their numbering in original leaf
order. A clause needs only the positive tests on the path. At a negative
branch, all entries on the positive side have already had their chance
to win. The compiler verifies this property for every region. Ordinary
synthesis skips the diagnostic list.
