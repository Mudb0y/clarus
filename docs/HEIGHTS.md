# Changing pitch heights

Choose the [number of points](COUNTS.md), set the
height of each point here and choose its [time](PLACEMENT.md). The
synthesizer turns each height into a frequency using the current voice
and phrase position.

## Finding pitch points in a recording

Start with a phrase you want to change. From the checkout, build the
engine, save a recording and list the pitch targets from the same run.

```sh
zig build -Doptimize=ReleaseSmall
python3 tools/dev/rule_view.py zhcn pitch --text '你好。' --wav hello.wav
```

```text
point  time_ms     Hz    seg  target            height source            entry
    0       36  102.5      0  first.1           heights.rules            18
    1      146  126.0      0  first.2           heights.rules            10
  103      216   86.3      2  nuclear-final.1   heights-final.rules      254
  104      325   78.2      2  nuclear-final.2   heights-final.rules      209
  105      372   86.3      2  nuclear-final.3   heights-final.rules      66
```

These are the synthesizer's F0 targets in hertz. The pitch you measure
in the WAV may differ. The point numbers also count other acoustic
tracks, which explains the gap after 1. The `seg` column gives the
start of the syllable or pause in the [sound list](RHYTHM.md#finding-a-rule-by-ear).
Several points can belong to the same syllable. The target gives its
role and the point's rank. When a rank borrows an earlier program, the
program appears in parentheses beside the filename.

In longer texts, each `# Stretch` heading marks a fresh clock.
Times are relative to the start of that stretch. Point and segment
numbers continue across stretches.

To follow the first target of 好 at 216 ms, use its point number.

```sh
python3 tools/dev/rule_view.py zhcn pitch --text '你好。' --point 103
```

The inspector runs the current rules with the inputs used for that
point. It checks the resulting height and entry against the recording.
Here it follows entry 254 to the [shared curve](#changing-the-final-syllable)
that affects both points 103 and 105. A standalone
`--entry 254` query constructs one possible input for the entry.

An entry of `-` means there is no numbered height entry to inspect.
For example, try the first point in this German phrase.

```sh
python3 tools/dev/rule_view.py dede pitch --text 'Ein kleiner Test mit fünf Wörtern.' --point 0
```

The 111.8 Hz target comes from [accent rules](ACCENTS.md). The selected
line is `otherwise -> 70%` under `height opening`. This percentage of
the pitch window replaces the result from the ranked program. For a
fixed third height the inspector checks the value and shows the setting
in `pitch.rules`.

Use plain text in the language's native character repertoire and
rebuild after editing. A disagreement with the current source stops
the lookup. An old build can still give the same answer for a single
point. The viewer uses the default voice. For Polish
it shows only the Polish part of the [blended voice](polish.md).
Use a new filename each time you supply `--wav`. Use `--prefix DIR`
if the build is installed outside `zig-out`.

## Edit a two-point ending

In [Polish](../lang/plpl/data/heights.rules) a single decision sets
both final points. Read the values in the same order as the headings.

```text
final.1 final.2
when phrase-type=statement -> 45% 35%
within nuclear-tone=none,comma
  when phrase-tone=low -> 50% 70%
  otherwise -> 80% 90%
end
when nuclear-tone=question -> 110% 120%
when phrase-type=comma,semicolon,question -> 50% 40%
otherwise -> -10% -20%
```

The first line of results gives a falling contour. Try changing
`45% 35%` to `35% 45%` to reverse it. Run the following in a shell
from the checkout root before and after the edit.

```sh
zig build host -Doptimize=ReleaseSmall
dc=zig-out/host/clarus-datac
dir=lang/plpl/data
set -- "$dir/phones.tsv" "$dir/mouth.tsv" "$dir/codes-core.tsv" \
       "$dir/codes.tsv" "$dir/pitch.layout" tests/expected/plpl/pitch.expected "$dir"/heights*.rules
"$dc" --explain pitch/h-l0 "$@" p_type=0
"$dc" --explain pitch/h-l1 "$@" p_type=0
"$dc" --check "$@"
```

Each point has its own diagnostic number. Here both are entry 0 of 6.
After the edit, both explanations point at the same changed line.
The check reports the first disagreement for each point and gives
inputs to reproduce it. The regular build accepts deliberate edits.
Rebuild to hear them. Restore the original values to pass the check.

## Reading a height rule

Roles, point numbering and file grouping follow the [placement
conventions](PLACEMENT.md#finding-a-contour). Substitute `heights` for
`placement` in filenames and `h-` for `t-` in inspector names. For
example, `ordinary.2` is `pitch/h-o1`. Two constant third points are
[pitch settings](RULES.md#pitch-settings) in British English and Polish.

* Use one to four headings. Give one result per heading. Every condition
  on a line must hold. The first matching result wins. A `within` block
  with no match continues after its `end`. Finish each program with a
  default. A [pattern](COUNTS.md#writing-rules) gives the same answer
  to each column where it is applied.
* In `#: kind heights percent`, write signed whole percentages from
  −32767 to 32767. Zero is the pitch floor and 100 is one pitch window
  above it. The voice can limit the final frequency. Values below zero
  and above 100 occur in the measurements.
* All [placement conditions](PLACEMENT.md#finding-a-contour) are available
  when the model declares the corresponding features. On models with
  `h_next`, use `next-height<-10%`, `next-height>=50%`, `next-height=0%`
  or `next-height=-12..-1%`. Ranges include both ends. Comparisons use
  signed 16-bit thresholds. An exact value or range must end below 32767.
* With `height-order backward` the engine chooses the last point first.
  `next-height` reads the following point on this syllable. Without
  a following point or when evaluating forward it reads −1. This is
  distinct from `last-height`, which reads earlier pitch history.
* The [accent rules](ACCENTS.md) can override a height after all the
  general heights have been chosen. A point can also disappear if its
  time is unavailable or too early. Inspect the final F0 track as well
  as the individual rules.

To see a decision in any of the 186 nonconstant height programs, use
the [source viewer](../tools/dev/rule_view.py) with the point heading.

```sh
python3 tools/dev/rule_view.py plpl final.2 p_type=0
python3 tools/dev/rule_view.py zhcn ordinary.1 tone=0 tone_prev=0 item_count=2
```

In the Mandarin example the first two points share a pattern called
`neutral-after-neutral`. The viewer shows its definition and calls from
the selected point. Only the lines marked `>` are winning results.
Earlier decisions in the file can also affect the choice.

For instance, in [German](../lang/dede/data/heights.rules) a phrase
break takes precedence over nuclear tone in `final.2` and
`nuclear-final.4`. At that break both call `phrase-break`. A low
boundary gives 0% and other boundaries give 35%. Without the break,
the second final point consults the following height for high and low
nuclear tones. The fourth nuclear-final point uses nuclear tone alone.
British English uses the boundary tone for that fourth point.

## Conditional pitch changes

A small change to a height can be written relative to the surrounding
pitch window. In the [US English program](../lang/enus/data/heights.rules)
a point in `ordinary.1` moves down when there are no words left.

```text
when word-size=at-least-3 -> 35% -25pp if words-left=under-1
```

Read `pp` as percentage points. The base is 35% of the pitch window
above the floor. When the test succeeds, subtract 25 percentage points
to get 10%. When it fails, keep 35%. This is an additive change before
the pitch law converts height to Hz. A different voice or phrase
position can give the same change in height a different size in Hz.

Write one signed nonzero whole adjustment and one test. Both results
must lie in −32767% through 32767%. Use this on a single percentage
column, with `when` or `otherwise`. Put shared conditions before the
arrow or in enclosing `within` blocks. The adjustment supplies both
answers once that line is reached. Tonal programs and multiple columns
keep their existing syntax.

```sh
python3 tools/dev/rule_view.py enus ordinary.1 --entry 42
python3 tools/dev/rule_view.py enus ordinary.1 --try 335=-20pp
python3 tools/dev/rule_view.py enus ordinary.1 --try 335=40%
```

Use the current line number from the first command if the file has
changed. The second command alters the shift alone. On the migrated
file one of 913 sampled entries changes, entry 42 from 10% to 15%.
The third command edits the base and moves both answers. The preview
checks one representative input per reachable diagnostic entry.
Use `zig build check-rules` for full comparisons with the original
models.

[The migration tool](../tools/dev/height_steps.py) considers only
adjacent single-test `when` and `otherwise` rows with the same indentation.
It combines changes up to a quarter of a pitch window in either direction.
This cutoff is an editing choice. It does not imply a perceptual threshold.
The other contrasts remain explicit. Use `--expand` to recover the two
rows for such an adjustment. Both modes report proposed changes unless
given `--write`. The tool checks the original rows can be recovered
exactly before combining them.

```sh
python3 tools/dev/height_steps.py --expand lang/*/data/heights*.rules
```

At `74a9578`, 3,106 pairs in 24 files met the criteria. They include
358 changes with the gap between targets, 339 with syllable duration,
306 with nucleus duration and 288 with stress or accent conditions.
The compiler resolves the offsets to the same heights, ordered tests
and entry numbers. The 15 packed pitch programs compared byte for byte
with the originals. No additional interpreter operation is needed for
these shifts.

## Mandarin tonal frames

Use `#: kind heights tonal` when `tonal-frame` is on. The compiler
checks the unit against the model. Each result gives the two inputs
`v10` and `H` of [the tonal calculation](../src/model/pitch.c), in that
order. For example, `tone 1184 372` sets `v10` to 1184 and `H` to 372.
The first must be a multiple of eight from 0 to 2040 and the second a
multiple of four from −16 to 492. The program stores the lossless code
`(v10 / 8) * 128 + H / 4 + 4`. The inspector shows the code and the pair.
Use the pair when editing. The actual frequency also depends on the
voice and position in the phrase.

Try changing the default for `first.1` in
[Mainland Mandarin](../lang/zhcn/data/heights.rules) from
`tone 1184 372` to `tone 1480 372`. For the sentence 他爱吃苹果。
(encoded below in GB2312), the first point moves from 119.4 Hz to
141.0 Hz and stays at 75 ms. Use a new filename on the second run.

```sh
cat >apple.cls <<'EOF'
#: clarus-data 1
#: kind session
#: lang zhcn
#: origin authored
#: source own
lang zhcn
text \xcb\xfb\xb0\xae\xb3\xd4\xc6\xbb\xb9\xfb\xa1\xa3
then
EOF
zig build -Doptimize=ReleaseSmall
zig-out/tools/clarus-stage --session apple.cls --emit L5=before.tsv -w before.wav
awk '$5 == "F0"' before.tsv
```

## Changing a Mandarin contour

The [Mainland](../lang/zhcn/data/heights-nuclear.rules) and
[Taiwan](../lang/zhtw/data/heights-nuclear.rules) Mandarin programs
share a way of choosing H for many contexts. Each variety has its own
editable files. Here is the whole default for the third pitch target
of a nonfinal nuclear syllable.

```text
contour nuclear.3
when tone=under-3 -> 244
when next-tone=3 -> 76
otherwise -> 0
```

A rising tone normally ends at H = 244. A third tone before another
third tone uses 76 here. Other third tones use 0. These defaults
apply only where a `base` asks for the contour. The [target count](COUNTS.md)
determines whether this point is spoken. H is an input to the voice's
pitch calculation, so a change of four units need not give four Hz.

Run the following from the checkout with Python 3.10 or later.

```sh
zig build host -Doptimize=ReleaseSmall
python3 tools/dev/rule_view.py zhcn nuclear.3 --entry 27
python3 tools/dev/rule_view.py zhcn nuclear.3 --try 44=72
```

The first query shows the contour line and a local answer
`otherwise -> base 1168 +4`. Together they give `tone 1168 248`.
Use the current contour line number in the second command if it has
moved from line 44. The viewer compiles a temporary copy and checks
one input per reachable diagnostic entry. With H changed to 72,
541 samples move from 244 to 72 and 325 from 248 to 76. The other
1,207 samples keep their values. All retain their diagnostic numbers
and v10. The full compiler check also covers inputs between samples.

To hear the change, build the unedited voice and say 明天。

```sh
zig build install -Dlangs=zhcn -Doptimize=ReleaseSmall
zig-out/bin/clarus -L zh-CN -o before.wav '明天。'
```

In `lang/zhcn/data/heights-nuclear.rules` change
`when tone=under-3 -> 244` to `when tone=under-3 -> 72`. Rebuild
and repeat the command using `after.wav`. At 215 ms the pitch of
the first syllable moves from 131.9 Hz to 117.6 Hz with the default
voice. The segment timings and events stay the same. Restore 244 and
rebuild to recover the original pronunciation. An intentional change
will fail the reference comparison until it is restored.

### Writing a contour

* Put `contour` and one to four point headings before the matching
  height programs in the same `heights tonal` file. Give one H per
  heading in order. Use the same tests and first-match order as
  height programs. End with `otherwise`.
* Write `base V` to get v10 from V and H from the contour. For
  several headings write one V per heading after `base`. A single
  heading also accepts `base V +4` or `base V -4` to move H one step.
  The limits for both numbers are the same as for an explicit pair.
* Use `tone V H` for an exception that should keep both values when
  the contour changes. The compiler rejects unused contour values.
* Each `base` must select the same contour line for every possible
  input that reaches it. The compiler checks the conditions of both
  programs, including earlier rules that already took some cases.
  Even two lines with the same value can be edited independently.
  If a base crosses two lines, split that base using the relevant
  condition or supply a fixed pair. The diagnostic includes an input
  and both source locations.

The compiler resolves the pair once during the build. The VM uses
its existing height instruction. No contour table or second lookup
is needed during speech.

## Changing pitch across a phrase

The base input `v10` often falls as the speaker gets further into
a phrase. In [Mainland Mandarin](../lang/zhcn/data/heights-nuclear.rules)
and [Taiwan Mandarin](../lang/zhtw/data/heights-nuclear.rules), a
named base follows a curve. Edit its two endpoints in tenths of Hz.
For example, the following curve starts at 148.7 Hz and would reach
82.0 Hz at the far boundary of the phrase.

```text
decline rise 1487 820
```

In `nuclear.3`, one of the conditions leading to `otherwise -> base rise`
fixes the syllable index at 2 in a six-syllable phrase. The starting
index is zero, so the third syllable is one third of the way along
the curve. Here the base is 1216. The contour supplies H = 244.
The [tonal frame](../src/model/pitch.c) combines these inputs with
the voice settings to get the spoken frequency.

```sh
python3 tools/dev/rule_view.py zhcn nuclear.3 --entry 37
python3 tools/dev/rule_view.py zhcn nuclear.3 --try rise=1487,900
```

The first command reports the local rule, contour and curve lines,
the fraction `2/6` and the resulting pair. The second previews a
gentler fall. At entry 37 the base moves from 1216 to 1256. On this
point 183 of 2,073 reference samples change. All keep their H and
diagnostic numbers. A curve applies across its file. The preview
samples one point at a time, so check other points using the same name.

To hear it, build the unedited voice as above and run

```sh
zig-out/bin/clarus -L zh-CN -o before.wav '我们学习中文。'
```

In `lang/zhcn/data/heights-nuclear.rules` change the end of `rise`
from 820 to 900. Rebuild and repeat with `after.wav`. With the
default voice the target at 694 ms moves from 103.2 to 107.3 Hz.
Restore 820 and rebuild before checking against the reference.

### Changing the final syllable

The [Mainland Mandarin endings](../lang/zhcn/data/heights-final.rules)
and [Taiwan Mandarin endings](../lang/zhtw/data/heights-final.rules)
use `by-role` when the syllable's role helps determine its position
on the curve. For example, a two-syllable phrase ends at index 1.
The first and third targets of 好 in 你好。 both select `by-role lift`
at 1/2. Their middle target uses a separate rule.

```sh
zig build -Doptimize=ReleaseSmall
python3 tools/dev/rule_view.py zhcn nuclear-final.1 --entry 254
python3 tools/dev/rule_view.py zhcn nuclear-final.1 --try lift=1450,950
python3 tools/dev/rule_view.py zhcn nuclear-final.3 --entry 66
zig-out/bin/clarus -L zh-CN -o before.wav '你好。'
```

In `lang/zhcn/data/heights-final.rules`, change `decline lift 1450 786`
to `decline lift 1450 950`. Rebuild and record `after.wav`. The base at
1/2 moves from 1064 to 1176. H stays at 76. With the default voice,
the points at 216 and 372 ms rise from 86.3 to 94.5 Hz. The dip at
325 ms stays at 78.2 Hz. Restore the original curve to recover the
reference recording. Changing a curve affects all its uses in that
file. The preview above lists 13 changed samples for the first target.

### Changing just the first point on 好

Start again with the original curve. Run the pitch inspector on
point 103 of 你好。 and find the selected `otherwise -> by-role lift`
line in `nuclear-final.1`. Insert one condition immediately above
that line at the same indentation.

```text
      when word-accent!=0 -> base 960
      otherwise -> by-role lift
```

Rebuild and compare the two lookups.

```sh
zig build -Doptimize=ReleaseSmall
python3 tools/dev/rule_view.py zhcn pitch --text '你好。' --point 103 --wav accent.wav
python3 tools/dev/rule_view.py zhcn nuclear-final.1 --entry 254
```

Both report entry 254. In the recording the word accent is 2. The new
condition selects 960 and the first target falls from 86.3 to 78.7 Hz.
The other four points keep their times and frequencies. The example
input for the entry has a zero word accent and still selects the curve
at 1064. An entry number alone cannot distinguish the two cases.

This example applies wherever that part of the rule sees a nonzero
word accent, including in other phrases. Remove the added line and
rebuild to recover the reference speech.

### Writing a curve

* Declare `decline NAME START END` outside a program before using it.
  The name starts with a lowercase ASCII letter and may also contain
  digits and hyphens. Names are local to the file. The compiler checks
  `8 <= END <= START <= 2040` and rejects duplicate or unused names.
* Use the name wherever a `base` takes a V. For instance, `base rise +4`
  uses the curve for v10 and adds four units to H. Keep a numeric
  base for a local exception. The optional step affects only H.
* With `base NAME` the conditions must fix one `syllable-in-phrase` index n and one
  `phrase-syllables` count S with `0 <= n < S`. Earlier alternatives
  can narrow the range. For consecutive points see
  [applying a curve to a range](#applying-a-curve-to-a-range).
  Otherwise split the rule or give a number. For example, entry 27
  above shares its numeric base with other phrase positions.
* Use `by-role NAME` to add the position constraints in the table
  below. It accepts a curve name and the same optional H step as
  `base`. The compiler must find exactly one possible pair of index
  and length across all the contexts reaching the line. It rejects
  ambiguous or impossible positions, even for a flat curve.
* The compiler interpolates in log frequency, using
  `START × (END / START)^(n / S)`. It uses Clarus fixed-point math
  and rounds the result to the nearest multiple of eight, with half
  steps rounded up. The last syllable starts before the far endpoint.
  No curve evaluator is needed in the VM.

| Syllable role | Allowed index n in a phrase of S syllables |
|---|---|
| `ordinary` | 1 through S − 2 |
| `first` | 0 with at least two syllables |
| `only` | 0 in a one-syllable phrase |
| `nuclear` | 0 through S − 2 |
| `final` | S − 1 with at least two syllables |
| `nuclear-final` | S − 1, including 0 in a one-syllable phrase |

These are the roles selected by [the pitch scheduler](../src/model/pitch.c).
For example, an ordinary syllable in a three-syllable phrase must be
at 1/3. A nuclear syllable may also be first, so that same length alone
does not determine its position. The compiled answer applies to the
whole rule, even when a diagnostic query supplies an index that would
never occur in speech. Reference checks still cover those inputs.

### Applying a curve to a range

When consecutive points follow the same curve, write one result
with `for lengths` or `for positions`. For example, the
[Mainland Mandarin program](../lang/zhcn/data/heights-ordinary.rules)
uses this line where earlier conditions have fixed the syllable index
at 3 and excluded phrases longer than 12 syllables.

```text
when phrase-syllables=at-least-10 -> base floor for lengths 10..12
```

The compiler evaluates `floor` at 3/10, 3/11 and 3/12. Each length
gets its own rounded base. To vary the index in a phrase of length
three, the following line uses 1/3 and 2/3.

```text
when phrase-syllables=3 syllable-in-phrase=1..2 -> base fall for positions 1..2
```

Declare the curve before using it. Use one tonal point per column
heading and put the range after any `+4` or `-4` adjustment. A range
can follow a named `base` or `by-role` in a `when` or `otherwise` line,
including in a shared pattern. It describes the inputs that reach the
line after earlier choices. The conditions must still select those
inputs. Both endpoints are included. Every value must occur, in
ascending order, with exactly one possible position and length after
the normal role checks. Missing points and ambiguous points are errors.

The two Mandarin varieties use 1,475 ranges in place of 3,143
individual answers. The shorter spelling preserves the original
compiled programs and their diagnostic numbers. The viewer reports
the shared line and the particular fraction selected by the input.

The names describe the measured register. `floor` is the lowest,
`low` and `lift` are above it, followed by `middle`, `rise`, `high`
and `peak`. The `light-` versions are lower, typically at a weaker
accent. The `gentle-` versions fall more slowly, often at a question
or a marked nuclear tone. The local rule chooses the curve explicitly.

## Provenance and limits

The values and contexts come from each language's existing Clarus
`pitch.clm` at `3e41be0`. We grouped equivalent results, factored
defaults and compared conditions across ranks. We derived short rules
for 16 decisions in German, British and US English, Spain Spanish and
Polish. The earlier training provenance remains unknown.

For Mandarin, the contour defaults were inferred from the local height
programs at `ee5e2d1`. We compared the two varieties by syllable role,
point, tone, nearby tones, word accent, position in the word and
target count. The first target of an ordinary syllable considers
the target count before the tone. The second considers the tone
first. A fourth tone can stop above the floor inside a word or before
another fourth tone. The two varieties share these defaults, with
individual exceptions in each program.

Of the 41,962 result lines outside phrase-initial syllables, 32,598
used the default H and 6,836 used one step above or below it. The
remaining 2,528 retained literal pairs. These counts precede the
factoring of the identical neutral-tone patterns. The short
phrase-initial programs keep their explicit pairs.

The declination curves were inferred from both varieties' local
Clarus programs at `de1bcd1`. We grouped fixed positions by contour
height, accent and phrase type. For each group we fitted endpoints
that reproduce the most observed bases after rounding. We used a
curve only where the compiler could prove a single phrase position
and reproduce the original pair exactly. This replaced 4,202 numeric
bases in Mainland Mandarin and 4,276 in Taiwan Mandarin.

We then applied the same curves to more of the local Clarus measurements
at `a26314e`, using the role and phrase features in the scheduler. This
replaced 1,301 additional numeric bases in Mainland Mandarin and 1,377
in Taiwan Mandarin. Of these, 2,659 use `by-role` and 19 use `base`
with explicit position constraints. The curves are local to each file
and variety. These curves explain part of v10. Many
phrase-position boundaries and the reasons for the remaining literal
values are still empirical.

The compiler checked all 109,113 reference regions in the 186
nonconstant height outputs across 15 languages at migration. Each
program preserves the original diagnostic entries separately from its
editable answers. The [binary format](FORMATS.md) uses forward skips
and signed returns. The VM build uses [pitch layouts](LAYOUTS.md) for
declarations, probes and diagnostic partitions. Reference comparisons
use `tests/expected/<tag>/pitch.expected`.
