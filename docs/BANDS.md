# Editing formant bandwidths, nasal frequencies and F5

Each language's `bands.rules` sets five formant bandwidths, B1 through
B5, the nasal pole frequency FNP, the nasal zero frequency FNZ and
the fifth formant frequency F5.
A larger bandwidth gives a less sharply resonant peak. FNP moves a
resonance and FNZ moves an antiresonance. To change how an
individual voice responds to these values, see
[voice adjustments](ADJUSTMENTS.md).

## Follow a sound through two decisions

In [Japanese](../lang/jajp/data/bands.rules), `m` has a second
formant bandwidth of 60 Hz and a third of 55 Hz. Read the two
columns in track order.

```text
level B2 B3
when sound=m,unlisted,edge -> 60Hz 55Hz
when sound=N -> 150Hz 120Hz
when sound=n -> 200Hz 90Hz
when sound=w -> 80Hz 400Hz
when sound=y -> 250Hz 500Hz
otherwise -> 100Hz 150Hz
```

The five bandwidths and FNP in Japanese share a timing rule. Extend the last
stop in a sequence to the end of its segment. For other sounds,
hold the level up to the start of the release.

```text
group stops b d g k p t

span B1 B2 B3 B4 B5 FNP
when sound=stops before!=stops -> end
otherwise -> release
```

Try these queries from the top of the checkout in Bash.

```sh
zig build -Drule-vm -Doptimize=ReleaseSmall
dc=zig-out/host/clarus-datac
jp=(lang/jajp/data/{phones.tsv,mouth.tsv,codes-core.tsv,codes.tsv,targets.clm,bands.rules})
"$dc" --explain targets/B2 snd=m "${jp[@]}"
"$dc" --explain targets/B2 snd=b snd_next=a "${jp[@]}"
"$dc" --explain targets/B2 snd=b snd_next=g "${jp[@]}"
"$dc" --check "${jp[@]}"
```

The first query reports `level 60Hz` and `span release`. The next
two keep B2 at 100 Hz. The span changes from `end` before `a` to
`release` before `g`. Each decision points to its own source line.
The entry number still identifies the original diagnostic context.

For an audible experiment, change only the final `otherwise -> 120Hz`
under `level B1` to `otherwise -> 190Hz` and rebuild. The explicit
120 Hz values on stops and in the nasal context stay in effect.

```sh
zig build -Drule-vm -Doptimize=ReleaseSmall
zig-out/bin/clarus -L ja-JP -o bandwidth.wav 'こんにちは。'
```

Run `--check` again to see the differing input and both source
locations. Restore the default to reproduce the measurements.
`zig build check-rules` checks all languages together.

## Moving the nasal zero

The [Korean rules](../lang/kokr/data/bands.rules) put a single point
on `ng`, `m` and `n` when the release tail is shorter than 3 ms.
Other cases use two points. The suffix on a frequency fixes its
placement. A bare frequency gets its placement from `span FNZ`.

```text
level FNZ
when tail=at-least-3ms -> 200Hz@end
when sound=ng -> 400Hz
when sound=m,n -> 350Hz
otherwise -> 200Hz@release

span FNZ
when interior=at-least-4ms -> mid-interior
when after=edge -> start+1ms
otherwise -> transition+1ms
```

For a long enough interior, put the point halfway from the transition
end to the release. For a shorter one, put it 1 ms after the segment
start if there is no preceding segment, or 1 ms after the transition
otherwise. In [Mexican Spanish](../lang/esus/data/bands.rules) the
minimum length for that midpoint is 4 ms on `ng`, 5 ms on `m` and
`n`, and 10 ms on `N`. [Italian](../lang/itit/data/bands.rules)
tests the whole segment duration and keeps a midpoint on repeated `N`.

Try these Japanese examples with the variables from the first example.

```sh
"$dc" --explain targets/FNZ snd=m interior=4 "${jp[@]}"
"$dc" --explain targets/FNZ snd=m interior=3 snd_prev=edge "${jp[@]}"
"$dc" --explain targets/FNZ snd=g interior=4 "${jp[@]}"
"$dc" --explain targets/FNZ snd=g tail=3 "${jp[@]}"
```

The first two produce one 350 Hz point at `mid-interior` and
`start+1ms` respectively. Both `g` examples give two 300 Hz points.
The second point moves from R to B. The source inspector shows the
same line for both decisions when an `@` suffix supplies the span.

To try a new frequency and time together, change the Japanese line
`when sound=m,n -> 350Hz` to `when sound=m,n -> 475Hz@transition+2ms`.
Rebuild and listen to `みんなの名前。`. In the first `m` the target
moves from 28 ms to 2 ms. Changing the time can shift a phoneme
event by a sample even when the segment lengths stay the same.
To keep the measured placement, use just `475Hz`. Check the segment
and target files with `clarus-stage` to see exactly which points
moved. Restore the original line before checking agreement with
the reference.

## Setting both ends of a formant transition

The fifth formant frequency, F5, can change within a segment. B5
controls the width of the same resonance. To change the direction
or size of a glide, edit the two frequencies under `level F5`.
To change how far it extends, edit `span F5`.

In [European Spanish](../lang/eses/data/bands.rules), try `D` before
`r` with a 3 ms release tail. At 19 ms of interior, both targets
are 3750 Hz. At 20 ms, the first is 4000 Hz and the second 3500 Hz.
The tail takes the second point to the end of the segment. This
part of the rule also applies to `S`, `T`, `Y` and `Z`.

```sh
es=(lang/eses/data/{phones.tsv,mouth.tsv,codes-core.tsv,codes.tsv,targets.clm,bands.rules})
"$dc" --explain targets/F5 snd=D snd_next=r tail=3 interior=19 "${es[@]}"
"$dc" --explain targets/F5 snd=D snd_next=r tail=3 interior=20 "${es[@]}"
"$dc" --explain targets/F5 snd=D snd_next=r tail=2 interior=16 "${es[@]}"
"$dc" --explain targets/F5 snd=J tail=2 "${es[@]}"
```

With the shorter tail, `D` can make the same fall in 16 ms. Check
the `after` condition for exceptions. The fall now ends at release.
The last query shows `repeat`. Both points occur at the transition
end and each still counts for [voice adjustment](ADJUSTMENTS.md#adjusting-the-upper-formants).

For a listening test, change `when sound=m -> 3600Hz` under `level F5`
in Japanese to `when sound=m -> 3950Hz,4150Hz` and rebuild. In
`みんなの名前。` the first `m` now rises from 3950 Hz at 0 ms to
4150 Hz at 57 ms with the default voice. Restore the original rule
after the experiment.

The active formant count also matters. In Mandarin, compare these
two settings with all other inputs at zero.

```sh
cn=(lang/zhcn/data/{phones.tsv,mouth.tsv,codes-core.tsv,codes.tsv,targets.clm,bands.rules})
"$dc" --explain targets/F5 v_nf=3 "${cn[@]}"
"$dc" --explain targets/F5 v_nf=5 "${cn[@]}"
```

With three formants the level is `raw(-3)`. With five it is
`3900Hz`. The [synthesizer](../src/synth/synth.c) processes only the
active resonators. Some inactive tracks still have signed values
in the target log. Keep them to preserve the measured output.
The [feature code](../src/model/feat.c) derives the count from the
sample rate, gender and head size.

## Writing rules

* Each track you define needs one `level` and one `span`. Either
  can come first. Group tracks differently for each decision.
* Use `when` for alternatives in priority order. All conditions on
  one line must hold. The first matching answer wins. Use `within`
  and `end` to share a condition over several rows. A local
  `otherwise` applies inside that block. Finish each decision with
  an unconditional `otherwise`. The compiler rejects unreachable rows.
* Each level answer gives one integer from `0Hz` through `32767Hz`
  per track. Optionally append `@` and a span to a level, with no
  spaces. Each span answer gives one choice for the entire group.
  At least one level per track must use the span decision. A span
  reached only in contexts with a fixed placement is unreachable.
* On F5, write `4000Hz,3500Hz` for different starting and ending
  frequencies. A single frequency sets both ends. The compiler rejects
  any reachable combination of different values and a one-point span.
  A suffix such as `@release` applies to the whole pair.
* For measured F5 values, `raw(n)` stores a signed 16-bit integer.
  The inspector prints F5 values below 1000 in this form. In the
  current rules they occur only with fewer than five active formants.
* Use the [acoustic conditions](ADJUSTMENTS.md#syntax) available in
  the local model. `before` tests the following sound and `after`
  tests the preceding sound. `edge` marks a missing neighbor.
  `unlisted` includes out-of-inventory values other than the edge.
  Keep the fallback behavior when simplifying a sound list.

| Span | Target points at the selected level |
|---|---|
| `point` | One at the end of the transition (A) |
| `repeat` | Two at A, in the order written |
| `release` | Two, at A and the start of the release (R) |
| `end` | Two, at A and the end of the segment (B) |
| `at-release` | One at R |
| `mid-interior` | One halfway from A to R |
| `mid-rest` | One halfway from A to B |
| `start+6ms` | One 6 ms after the start of the segment |
| `transition+1ms` | One 1 ms after A |

The last two forms accept positive offsets from 1 through 32767 ms.
The [Brazilian Portuguese rules](../lang/ptbr/data/bands.rules)
use both midpoint forms and distinguish a point at R from a hold
ending there. The [German rules](../lang/dede/data/bands.rules)
use `start+23ms` on some short nasal segments.

R and B can coincide when a sound has no release. Keep the distinction
because the two anchors can separate after a timing edit. The ordinary
target timing and voice processing still apply.

In [German](../lang/dede/data/bands.rules), the five bandwidths and FNP extend
stops to B with two exceptions. Use R for `k` before `g` or `k`,
and for `t` before `d` or `t`. In [British English](../lang/engb/data/bands.rules),
B1 has its own sound contexts. B2 through B5 and FNP use R for a tail
shorter than 3 ms and B otherwise.

## Origin and limits

The measured source for each file is that language's Clarus
`targets.clm` at `3e41be0`. We separated the time anchors from
the frequency in each record. Comparing the anchors over feasible
input intervals identified 43 distinct span decisions for B1 through
B5 and FNP within the 15 languages. We grouped matching tracks,
tested which decisions only needed the current sound or a pair of
neighbors, and simplified exceptions under shared conditions.
Many of the longer frequency tables still describe empirical contexts.
The rules record what the local model does. They do not establish
how the original measurements were produced.

For FNZ we compared single-point placement against the interior length,
previous segment and chosen frequency. In British English all 320 Hz
and 450 Hz cases hold through R. The 350 Hz and 400 Hz cases use the
same 4 ms midpoint rule. US English has additional short-interior
exceptions. We preserved those as explicit offsets. Removing conditions
already implied by earlier decisions shortened both English programs.
Many word and neighbor conditions are still empirical.

For F5 we separated the two endpoint values from their time anchors.
We checked which timings could be shared with the six older band
programs. Each language had a counterexample for each of those six.
In Italian many timing decisions follow the same conditions as the
frequencies, so the rules use `@end` for exceptions to `release`.
In Finnish, Korean, Brazilian Portuguese and both Chinese languages,
we also compared all six combinations of the formant count intervals
and sample rate classes. The inactive values do not follow a single
offset from the active frequency. We retain the individual cases.

The [VM](FORMATS.md) evaluates two programs and combines their choices
in a table of records. A fixed placement gives the same record in every
column of its row. The compiler checks the selected record, including
point count, anchors and values, against the reference over the
combined input regions.
The 120 outputs retain 39,833 diagnostic entries. Contradictory tests
make 44 of those entries unreachable. The compiler still needs the
reference model for diagnostics, comparison and the other acoustic
tracks.
