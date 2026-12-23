# Editing the five formants, bandwidths and nasal frequencies

Each language has six files in `data/` for these acoustic tracks.
Files use [shared sound groups](GROUPS.md) and can add local lists.
Both decisions for one track
belong in the same file. You can compile and inspect each file alone
with its target layout and answer sheet, or check them together.

| File | Tracks |
|---|---|
| `bands.rules` | Five bandwidths B1 through B5, nasal pole FNP and nasal zero FNZ |
| [`formant-1.rules`](#moving-a-vowel-and-its-half-glides) | First formant frequency F1 |
| [`formant-2.rules`](#finding-and-editing-a-glide) | Second formant frequency F2 |
| [`formant-3.rules`](#finding-and-editing-a-glide) | Third formant frequency F3 |
| `formant-4.rules` | Fourth formant frequency F4 |
| `formant-5.rules` | Fifth formant frequency F5 |

A larger bandwidth gives a less sharply resonant peak. FNP moves a
resonance and FNZ moves an antiresonance. To change how an
individual voice responds to these values, see
[voice adjustments](ADJUSTMENTS.md).

## Finding and editing a glide

In [German F2](../lang/dede/data/formant-2.rules), find the `b`
between `o~` and `r`. The following commands run from the checkout
with Python 3.10 or later. Use `--prefix DIR` if the compiler lives
in `DIR/host`.

```sh
zig build host
python3 tools/dev/formant.py dede F2 snd=b snd_prev=o~ snd_next=r cls=8 interior=75
python3 tools/dev/formant.py dede F2 snd=b snd_prev=o~ snd_next=r cls=8 interior=76
python3 tools/dev/formant.py dede F2 --entry 2422
python3 tools/dev/formant.py dede F2 --try lip-stop-low=616Hz
```

The first two commands resolve the same glide. Here `cls=8` selects
the stop class. The inspector marks the winning lines with `>` and
shows their enclosing conditions and named inputs. Check earlier
alternatives in the file when changing the conditions.

```text
frequency lip-stop-low 600Hz
frequency lip-stop-high 800Hz
```

The glide needs 76 ms of interior time. Below that threshold both
points use the mean. The last command tries changing the low endpoint
in a temporary copy. Both durations keep the `end` placement.

| Interior | Diagnostic entry | Original F2 in Hz | F2 with the edit in Hz |
|---|---|---|---|
| 75 ms | 2421 | 700, 700 | 708, 708 |
| 76 ms | 2422 | 600, 800 | 616, 800 |

To keep the change, edit the `frequency lip-stop-low` line and
rebuild with `zig build`. This affects other uses of the same name,
including derived means. To limit an edit to one glide, change the
operand at that glide. Leave the shared declaration alone.

For a diagnostic number, `--entry` finds one input satisfying the
reference tests. Features can vary independently in this search.
The example can therefore give a sound a class it would never have
in speech. The preview tries one such input per reachable reference
entry, checks placement and diagnostic identity, and groups the value
changes. Here it reports 52 changed examples out of 3,830. Use it
to locate other affected rules. It does not cover every context.
Preview a literal named endpoint, following any `mean` definitions
back to their inputs. The same commands work on F1 through F5.

For a speech example, try changing `vowel-low` from 1450 Hz to
1466 Hz in [Finnish F2](../lang/fifi/data/formant-2.rules). With
the default settings, “Hän on täällä.” changes at three F2 points.
At 50 and 777 ms the derived mean moves from 1500 to 1508 Hz.
At 724 ms the low endpoint moves by the full 16 Hz. The point
times, other acoustic tracks and output events stay the same.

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
hold the level up to the start of the release. Japanese
[groups.rules](../lang/jajp/data/groups.rules) selects `b d g k p t` by stop class.

```text
span B1 B2 B3 B4 B5 FNP
when sound=stops before!=stops -> end
otherwise -> release
```

Try these queries from the top of the checkout in Bash.

```sh
zig build -Doptimize=ReleaseSmall
dc=zig-out/host/clarus-datac
jp=(lang/jajp/data/{phones.tsv,phones-features.tsv,groups.rules,mouth.tsv,codes-core.tsv,codes.tsv,targets.layout,bands.rules} tests/expected/jajp/targets.expected)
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
zig build -Doptimize=ReleaseSmall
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

## Moving a vowel and its half glides

The first formant, F1, helps distinguish vowels. In
[Finnish](../lang/fifi/data/formant-1.rules) one family of glides on
`a` starts at 625 Hz and rises to 700 Hz. A shorter excursion reaches
662 Hz. The rules share these settings.

```text
frequency a-center 625Hz
frequency a-high 700Hz
frequency a-low 580Hz
frequency a-up mean(a-center,a-high)
frequency a-down mean(a-center,a-low)
```

The compiler adds the two frequencies, divides by two and truncates
toward zero. The answer `a-center,a-up` means 625 Hz followed by
662 Hz. The answer `a-down,a-up` uses the two means, 602 and 662 Hz.
The separate `capital-a-center` setting belongs to the sound `A`.

To see the direct uses of a setting or find everything an edit can
affect, run these commands after `zig build host -Doptimize=ReleaseSmall`.

```sh
python3 tools/dev/rule_view.py fifi F1 --uses a-high
python3 tools/dev/rule_view.py fifi F1 --scope a-high
python3 tools/dev/rule_view.py fifi F1 --scope entry:5433
python3 tools/dev/rule_view.py fifi F2 --scope vowel-mid
```

`--uses` includes the definition of `a-up`. The [coverage report](ADJUSTMENTS.md)
from `--scope` follows that definition to the answers that use it, as
well as the answers using `a-high` directly. These 599 lines cover
1,441 entries, all on `a`. In F2 the midpoint `vowel-mid` is shared
between `A` and `O`. A line number or `entry:NUMBER` selects a whole
level answer, including both endpoints of a glide. The span decision
controls placement and is excluded from this report.

Try these commands from the repository root in Bash. The queries
set individual inputs directly. Unspecified inputs default to zero.

```sh
zig build -Doptimize=ReleaseSmall -Dlangs=fifi
dc=zig-out/host/clarus-datac
fi_data=(lang/fifi/data/{phones.tsv,phones-features.tsv,groups.rules,mouth.tsv,codes-core.tsv,codes.tsv,targets.layout,formant-1.rules} tests/expected/fifi/targets.expected)
"$dc" --check "${fi_data[@]}"
for ms in 15 16 89; do
    "$dc" --explain targets/F1 snd=a onset=1 onset_next=1 interior="$ms" "${fi_data[@]}"
done
"$dc" --explain targets/F1 snd=a interior=89 onset_next=1 "${fi_data[@]}"
zig-out/bin/clarus -L fi-FI -o before.wav 'Kahvia ja maitoa.'
```

Change `frequency a-high 700Hz` to `frequency a-high 740Hz` and
repeat the queries. The full endpoint moves 40 Hz, the midpoint
moves 20 Hz and the lower endpoint stays fixed.

| Entry | Original frequencies in Hz | After the edit |
|---|---|---|
| 5400 | 662, 662 | 682, 682 |
| 5433 | 625, 700 | 625, 740 |
| 5675 | 625, 662 | 625, 682 |
| 5668 | 602, 662 | 602, 682 |

```sh
zig build -Doptimize=ReleaseSmall -Dlangs=fifi
zig-out/bin/clarus -L fi-FI -o after.wav 'Kahvia ja maitoa.'
```

In the default voice, the first `a` stays at 625 Hz at 75 ms and
ends at 740 Hz at 136 ms. The edit changes only one F1 point in
this sentence. Restore 700 Hz and rebuild to reproduce the reference.

### Full and half glides for one vowel

The [Finnish F2](../lang/fifi/data/formant-2.rules) glide on `o`
has endpoints of 840 and 900 Hz. The shorter movement runs between
840 and 870 Hz. Both occur in both directions. The three settings
for this movement are

```text
frequency o-low 840Hz
frequency o-high 900Hz
frequency o-mid mean(o-low,o-high)
```

```sh
python3 tools/dev/rule_view.py fifi F2 --scope o-high
python3 tools/dev/rule_view.py fifi F2 --try o-high=940Hz
```

Changing the upper endpoint to 940 Hz moves the start of entry 9510
from 900 to 940 Hz and the start of entry 9509 from 870 to 890 Hz.
Both still end at 840 Hz. The scope covers 773 answers and 1,920
entries, all on `o`. The preview changes all 1,920 samples.

We used the same evidence for 24 sets of endpoints covering 8,217
answers across Finnish, Japanese, Brazilian Portuguese, Canadian
French and both Spanish inventories. Each set has repeated full
and half movements in both directions. We checked that every winning
region of each answer stays on one sound. The link is an editing
choice. Steady levels, other pairs and answers shared by several
sounds keep their own settings.

### One point at the segment end

In [German](../lang/dede/data/formant-1.rules) a `p` after `m`
with a 2 ms tail gets one point at the start of the release.
At 3 ms that point moves to the segment end. Change the preceding
sound to `n` and the 3 ms case gets two points, at A and B.

```sh
de=(lang/dede/data/{phones.tsv,phones-features.tsv,groups.rules,mouth.tsv,codes-core.tsv,codes.tsv,targets.layout,formant-1.rules} tests/expected/dede/targets.expected)
for ms in 2 3; do
    "$dc" --explain targets/F1 snd=p snd_prev=m tail="$ms" "${de[@]}"
done
"$dc" --explain targets/F1 snd=p snd_prev=n tail=3 "${de[@]}"
```

The three entries are 43, 66 and 64. Each has a level of 300 Hz.
Use `after=m` in the source to test `snd_prev=m` in the inspector.

## Short glides and missing targets

In [Canadian French](../lang/frca/data/formant-4.rules), an `i` before
`r` with four or more active formants has a falling fourth formant.

```text
when before=r sound=i -> glide(3600Hz,3300Hz,16ms)
```

Read the arguments as the starting frequency, ending frequency and
minimum interior length for the glide. At 16 ms or more the frequency
falls from 3600 Hz to 3300 Hz. Below 16 ms the two points both take
their mean of 3450 Hz. Editing either frequency updates the mean.
For an odd sum the compiler rounds toward zero. It evaluates the
arithmetic at compile time. Both alternatives keep the chosen span.

Try these examples with `dc` set as above. The first two select
different levels on the same line.

```sh
ca=(lang/frca/data/{phones.tsv,phones-features.tsv,groups.rules,mouth.tsv,codes-core.tsv,codes.tsv,targets.layout,formant-4.rules} tests/expected/frca/targets.expected)
"$dc" --explain targets/F4 snd=i snd_next=r v_nf=4 interior=15 "${ca[@]}"
"$dc" --explain targets/F4 snd=i snd_next=r v_nf=4 interior=16 "${ca[@]}"
"$dc" --explain targets/F4 snd=x snd_next=o v_nf=4 ju_after=2 "${ca[@]}"
"$dc" --check "${ca[@]}" lang/frca/data/{bands,formant-5}.rules
```

The third query puts a word boundary after `x` before `o`. It
selects `omit`. This writes an empty shape with no target points
and preserves the diagnostic entry. A zero value would still place
a point on the track. The inspector reports `span none` for an
omission. Both source locations point to the level rule.

To listen to a change, try `glide(3800Hz,3200Hz,16ms)` on the same
`i` rule and rebuild. Use `Il faut le dire.` with the default
Canadian French voice. Restore the original rule after testing.

## Setting both ends of a formant transition

The fifth formant frequency, F5, can change within a segment. B5
controls the width of the same resonance. To change the direction
or size of a glide, edit the two frequencies under `level F5`.
To change how far it extends, edit `span F5`.

In [European Spanish](../lang/eses/data/formant-5.rules), try `D` before
`r` with a 3 ms release tail. At 19 ms of interior, both targets
are 3750 Hz. At 20 ms, the first is 4000 Hz and the second 3500 Hz.
The tail takes the second point to the end of the segment. This
part of the rule also applies to `S`, `T`, `Y` and `Z`.

```sh
es=(lang/eses/data/{phones.tsv,phones-features.tsv,groups.rules,mouth.tsv,codes-core.tsv,codes.tsv,targets.layout,formant-5.rules} tests/expected/eses/targets.expected)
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
in [Japanese](../lang/jajp/data/formant-5.rules) to
`when sound=m -> 3950Hz,4150Hz` and rebuild. In
`みんなの名前。` the first `m` now rises from 3950 Hz at 0 ms to
4150 Hz at 57 ms with the default voice. Restore the original rule
after the experiment.

The active formant count also matters. In Mandarin, compare these
two settings with all other inputs at zero.

```sh
cn=(lang/zhcn/data/{phones.tsv,phones-features.tsv,groups.rules,mouth.tsv,codes-core.tsv,codes.tsv,targets.layout,formant-5.rules} tests/expected/zhcn/targets.expected)
"$dc" --explain targets/F5 v_nf=3 "${cn[@]}"
"$dc" --explain targets/F5 v_nf=5 "${cn[@]}"
```

With three formants the level is `raw(-3)`. With five it is
`3900Hz`. The [synthesizer](../src/synth/synth.c) processes only the
active resonators. Some inactive tracks still have signed values
in the target log. Keep them to preserve the measured output.
The [feature code](../src/model/feat.c) derives the count from the
sample rate, gender and head size.

## Editing a frequency and its signed alternate

The [Brazilian Portuguese F5 rules](../lang/ptbr/data/formant-5.rules)
share a base frequency between `b` and `p`. Edit one value to
change both the ordinary target and its signed alternate.

```text
within sound=labial-stops
  alternate 3600Hz when formants=reduced
end
```

The full count is four formants at 8000 Hz and five at 11025 Hz.
A head size up to 30 for a male voice or 40 for a female voice
subtracts one. The rule tests the count directly. It also works
when you supply independent diagnostic inputs. It matches fewer
than four formants at either rate, then fewer than five when
`v_rate8k=0`. All other inputs use the ordinary frequency.

Try changing `3600Hz` to `3651Hz` without writing to the source file.
Use `entry:162` to select the level line for the same input as
`--entry 162`. The preview evaluates one input per
reachable diagnostic entry and reports which samples changed.
This edit changes four of the 189 samples.

```sh
python3 tools/dev/formant.py ptbr F5 --entry 162
python3 tools/dev/formant.py ptbr F5 --try entry:162=3651Hz
```

To keep the change, edit the line in the file. Inspect the same sound
with different settings using the source inputs. The inspector then
knows the sound names and can show the rule's line number.

```sh
br=(lang/ptbr/data/{phones.tsv,phones-features.tsv,groups.rules,mouth.tsv,codes-core.tsv,codes.tsv,targets.layout,formant-5.rules} tests/expected/ptbr/targets.expected)
"$dc" --explain targets/F5 snd=b v_nf=3 v_rate8k=0 "${br[@]}"
"$dc" --explain targets/F5 snd=b v_nf=4 v_rate8k=0 "${br[@]}"
"$dc" --explain targets/F5 snd=b v_nf=4 v_rate8k=1 "${br[@]}"
"$dc" --explain targets/F5 snd=b v_nf=5 v_rate8k=0 "${br[@]}"
```

| Entry | Formants | Rate | Original | After the edit |
|---|---|---|---|---|
| 162 | 3 | Other | `raw(-303)` | `raw(-253)` |
| 163 | 4 | Other | `raw(-303)` | `raw(-253)` |
| 164 | 4 | 8 kHz | `3600Hz` | `3651Hz` |
| 165 | 5 | Other | `3600Hz` | `3651Hz` |

The compiler rounds the base down to an even integer, subtracts
3904 and adds one if the result is negative. For 3651 it uses
3650 − 3904 + 1 = −253. For 4000 it gives 96. The ordinary answer
always keeps the exact base, including an odd final unit.

To leave the three-formant answer alone, spell out that exception
before the paired rule.

```text
within sound=labial-stops
  when formants=under-4 -> alt(3600Hz)
  alternate 3651Hz when formants=under-5 rate!=8k
end
```

`alt(3600Hz)` gives just the signed value. Use it when the two
answers have different placements or other conditions. For example,
`when formants=reduced -> alt(3600Hz)@end` sets the reduced target
at the end and lets other voices continue to the next rule.

### Short glides and reduced formants

In [Finnish F3](../lang/fifi/data/formant-3.rules), try `S`
between `e` and `a`. The rule is
`alternate glide(2500Hz,2400Hz,17ms) when formants=reduced`.
Read it in this order.

1. With fewer than four formants, use the signed pair at every duration.
2. With at least four and an interior shorter than 17 ms, hold the
   mean of the ordinary endpoints. Round toward zero.
3. For a longer interior, including exactly 17 ms, use the signed pair
   if the count is reduced and the ordinary pair otherwise.

| Formants | Rate | 16 ms | 17 ms |
|---|---|---|---|
| 3 | 8000 Hz | `raw(-1403),raw(-1503)` | `raw(-1403),raw(-1503)` |
| 4 | 11025 Hz | `2450Hz` | `raw(-1403),raw(-1503)` |
| 4 | 8000 Hz | `2450Hz` | `2500Hz,2400Hz` |
| 5 | 11025 Hz | `2450Hz` | `2500Hz,2400Hz` |

```sh
fi=(lang/fifi/data/{phones.tsv,phones-features.tsv,groups.rules,mouth.tsv,codes-core.tsv,codes.tsv,targets.layout,formant-3.rules} tests/expected/fifi/targets.expected)
for ms in 16 17; do
  "$dc" --explain targets/F3 snd=S snd_prev=e snd_next=a v_nf=4 v_rate8k=0 interior="$ms" "${fi[@]}"
done
```

To preview just one end of the glide, add `.1` for its start or `.2`
for its end after the entry or level line number. Changing the first endpoint
to 2550 Hz changes five of the 47,214 reference samples. The short
hold moves to 2475 Hz and the signed start to `raw(-1353)`. The end
stays at 2400 Hz or its alternate.

```sh
python3 tools/dev/formant.py fifi F3 --entry 4
python3 tools/dev/formant.py fifi F3 --try entry:4.1=2550Hz
```

The entry selects the level even if the span has a different line.
For `alt(2400Hz)`, give the ordinary frequency in Hz.
For a named endpoint, use `--try NAME=NUMBERHz` to preserve its links.
The preview leaves `raw` and `omit` results alone.

### Evidence for the alternate frequencies

We compared the local Clarus F2 through F5 rules at `3c8c9a5` in
Finnish, Korean, Brazilian Portuguese and both Mandarin variants.
Of 23,421 explicit signed endpoints, 23,228 matched exactly one
ordinary frequency written in the same track under the calculation
above. Those bases are editing choices. Two adjacent frequencies
can have the same alternate, so the signed value alone cannot
identify the original base. The other 193 endpoints retain `raw`.

We combined the count tests only where the answers agreed. This
gave 404 fixed pairs, 108 glides with a short hold and 206 tests
that continue on a miss. The resulting target programs matched
the previous compiled bytes in all five languages. The calculation
and case order come from these observations and the Clarus voice
features. The original measurements have the provenance recorded in
each file header.

## Writing rules

* Each track you define needs one `level` and one `span`. Either
  can come first. Group tracks differently for each decision.
* Use `when` for alternatives in priority order. All conditions on
  one line must hold. The first matching answer wins. Use `within`
  and `end` to share a condition over several rows. A local
  `otherwise` applies inside that block. Finish each decision with
  an unconditional `otherwise` or a complete `alternate` pair.
  The compiler rejects unreachable rows.
* A simple level answer gives one integer from `0Hz` through `32767Hz`
  per track. Optionally append `@` and a span to a level, with no
  spaces. Each span answer gives one choice for the entire group.
  At least one level per track must use the span decision. A span
  reached only in contexts with a fixed placement is unreachable.
* Name a formant endpoint outside the decisions with `frequency`,
  a name and a frequency or `mean(left,right)`. Names start with a
  lowercase letter and may contain lowercase letters, digits and
  hyphens. Reserve `omit`. Each name is local to the file. A mean
  can use literals or earlier names, including earlier means.
  Each step rounds toward zero before the next step.
* On F1 through F5, write `4000Hz,3500Hz` for different starting and ending
  frequencies. A single frequency sets both ends. The compiler rejects
  any reachable combination of different values and a one-point span.
  A suffix such as `@release` applies to the whole pair.
* Use `glide(start,end,minimum)` on one formant track for
  two different levels with a short-interior mean. The minimum
  is an integer from 1 through 32767 ms. You can append a fixed
  placement to the closing parenthesis.
* On F1 through F4, `omit` replaces the whole answer and has no suffix.
* On a single track from F2 through F5, `alternate BASE when CONDITIONS`
  selects the [signed alternate](#editing-a-frequency-and-its-signed-alternate)
  when all conditions match. Otherwise it selects the base. Use
  `unless` to swap the two answers. This ends the current block or
  level. Supply one nonnegative frequency or a comma-separated pair,
  using literals or named frequencies. Both answers use the span
  decision. To change only one endpoint, write, for example,
  `alternate last 2400Hz,2600Hz when rate=8k`. Use `first` for the
  other endpoint.
* Use `formants=reduced` as the sole test of `when` on one F2
  through F5 level. Put additional conditions in a surrounding
  `within`. Supply a frequency or pair with optional placement
  after `->`. In an `alternate` statement the base may also be
  a [glide](#short-glides-and-reduced-formants). This test has
  no `unless` form.
* On F1 through F5, `alt(2400Hz)` or `alt(name)` computes the
  signed alternate of a nonnegative literal or named frequency.
  Use it as an endpoint in a level or ordinary glide. An
  `alternate` statement already applies the operation itself.
* On F1 through F5, `raw(n)` stores a signed 16-bit target value.
  The inspector prints negative values in this form. On F4 and F5
  it also uses this form below 1000. In the current F5 rules these
  occur only with fewer than five active
  formants. F4 can have negative values even on an active track.
  Preserve these values through voice processing and interpolation.
* Use `fold=under-3ms` to test the first part of a two-piece
  transition. A single-piece transition has a fold of zero.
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
| `at-end` | One at B |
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

The F2 and F3 files were inferred from each local Clarus
`targets.clm` at `3e41be0`. We separated placement from frequency
and checked both against the reference over 770,362 input regions.
Of 330,975 diagnostic entries, 172 are unreachable, all in US English.
The rules preserve the entry numbers.

We linked endpoints where full and half glides recurred for the same
sounds. The original 30 named pairs are editing choices. Holds at similar
frequencies can have their own rules. We found 8,322 places where a
short glide collapses to its mean. Another 2,954 rules use a signed
alternate, including 358 that change just one endpoint. These
relationships hold only under the conditions in the files. In Finnish,
Korean, Brazilian Portuguese and both Mandarin variants the negative
values must survive voice processing.

Sound classes were checked against each local `phones-features.tsv`.
The US English voiced group excludes syllabic `L`. Many remaining
branches still encode measured exceptions. The corpus and model
headers record the available local provenance. A matching output
cannot establish how a measurement was originally obtained.

The F1 files were inferred from each local Clarus `targets.clm` at
`3e41be0`. Of 52,385 reachable entries, 51,513 have two endpoints,
743 have one and 129 omit the track. Two unreachable US English
entries keep their diagnostic numbers. Of the pairs, 31,075 hold
one frequency. The five repeated A points occur in Mandarin.
Only German and Japanese have a single point at B.

The names and links between edits are authoring choices. They express
observed frequency relationships. Many context tests are still empirical,
particularly in Finnish, Canadian French and Brazilian Portuguese.
Some Finnish holds are 613 Hz. They remain separate from the
612 Hz truncated mean of 625 and 600 Hz. Keep the 16 ms examples
local to their contexts. Other glides have different thresholds.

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

For F4 we compared the timing of every reachable entry and tested
which features could affect it. In [US English](../lang/enus/data/formant-4.rules)
only the sound and the 3 ms tail threshold matter. In
[German](../lang/dede/data/formant-4.rules) the following sound
distinguishes releases of `k` and `t`. The [British English rules](../lang/engb/data/formant-4.rules)
also check the sample rate and active formant count. Other languages
often give timing with the level. We combined short and long cases
only where the mean reproduced the shorter target exactly. Many
neighbor and syllable conditions in Finnish and Brazilian Portuguese
remain empirical.

The [VM](FORMATS.md) evaluates two programs and combines their choices
in a table of records. A fixed placement gives the same record in every
column of its row. The compiler checks the selected record, including
point count, anchors and values, against the reference over the
combined input regions.
The 135 outputs retain 92,582 diagnostic entries. Contradictory tests
make 55 of those entries unreachable. The [target layouts](LAYOUTS.md)
supply diagnostic numbering. Reference comparisons use `tests/expected/<tag>/targets.expected`.
