# Editing voicing and aspiration

Each language has two programs that set the strength of the speech
sources before [voice adjustments](ADJUSTMENTS.md#adjusting-voicing-amplitude).
Edit `data/voicing.rules` for the voiced source (AV) and
`data/aspiration.rules` for aspiration noise (AH). These programs
choose ordered points in milliseconds and dB. The [glottal rules](GLOTTAL.md)
control the open quotient and irregularity of voicing.

## Changing the middle of an Italian rr

Say “Il carro è rosso.” with the default Italian voice. The double r
in `carro` produces the long rhotic `R`. The segment begins at 319 ms,
its transition ends at 354 ms (A), and its release starts at 414 ms
(R). The sound symbol and the release anchor happen to use the same
letter.

Find `rhotic-middle` in the [Italian voicing file](../lang/itit/data/voicing.rules).
These are the two levels and the winning rule for this context.

```text
level rhotic-outer 30dB
level rhotic-middle 50dB
```

```text
when interior=under-65ms -> pulse rhotic-outer rhotic-middle A A+19 +1ms R-21 +1ms R
```

A `pulse` holds the outer level for the first two points, the
middle level for the next two, then returns to the outer level.
Change `level rhotic-middle 50dB` to `level rhotic-middle 45dB`
in the voicing file and rebuild with `zig build`. Here is what
happens to this segment.

| Points in ms | Original AV | Edited AV | AH |
|---|---|---|---|
| 354 and 373 | 30 dB | 30 dB | 20 dB |
| 374 and 393 | 50 dB | 45 dB | 0 dB |
| 394 and 414 | 30 dB | 30 dB | 20 dB |

The [Italian aspiration file](../lang/itit/data/aspiration.rules)
defines its own `rhotic-outer` and `rhotic-middle`. Its middle level
is lower than its outer level. Either file can be edited independently.
To change only this one branch, replace the middle name on the
`pulse` line with `45dB`. Changing the declaration affects all uses,
including 446 distinct six-point timings on Italian AV.

## Changing the noise on Spanish rr

The [Spanish program](../lang/eses/data/aspiration.rules) uses two
levels for the alternating aspiration noise on the sound `R`. Find
the first rr in “El perro corre por la carretera.” with these commands.

```sh
zig build -Doptimize=ReleaseSmall
python3 tools/dev/rule_view.py eses AH --text 'El perro corre por la carretera.' --segment 4
python3 tools/dev/rule_view.py eses AH --scope rhotic-high
python3 tools/dev/rule_view.py eses AH --try rhotic-high=32dB --limit 3
```

In the original voice, the first rr starts at 229 ms. Its transition
lasts 50 ms. The winning answer at entry 2867 starts the noise at the
end of that transition, holds it at 20 dB, falls to 0 dB in the middle,
then returns to 20 dB.

```text
level rhotic-high 20dB
level rhotic-low 0dB
```

```text
when interior=under-73ms -> pulse rhotic-high rhotic-low A A+19 +1ms R-21 +1ms R
```

Change the high declaration to `level rhotic-high 32dB` and rebuild.
Both outside holds rise to 32 dB. The two middle points stay at 0 dB.
For a narrower change, replace the high name with `32dB` on this
answer alone. Every context that selects this answer shares that edit.
The low and high names refer to the levels, regardless of which comes
first. Try an example with four holds.

```sh
python3 tools/dev/rule_view.py eses AH --entry 122
```

```text
when after=fricatives -> pulse rhotic-low rhotic-high A A+15 +1ms M+3 A>R@1/2 R-10 +1ms R
```

| Hold | Points | Original AH | With the shared edit |
|---|---|---:|---:|
| First | `A`, `A+15` | 0 dB | 0 dB |
| Second | `A+16`, `M+3` | 20 dB | 32 dB |
| Third | `A>R@1/2`, `R-10` | 0 dB | 0 dB |
| Fourth | `R-9`, `R` | 20 dB | 32 dB |

The declarations are local to each file. We used the compiler's
sound coverage to link alternating 0 and 20 dB answers only where
every reachable sound is `R`. A pulse shared with the lateral `L`,
for example, keeps literal levels. The two controls cover the same
entries in each language, including both starting orders where present.

| Aspiration file | Answers | Diagnostic entries |
|---|---:|---:|
| [Spanish, Spain](../lang/eses/data/aspiration.rules) | 1,446 | 1,861 |
| [Spanish, US](../lang/esus/data/aspiration.rules) | 1,554 | 2,091 |
| [Finnish](../lang/fifi/data/aspiration.rules) | 487 | 646 |

Run `python3 tests/tools/check_voicing.py --aspiration` to recheck
these scopes and the existing Italian pair. The counts measure rule
coverage. They give no estimate of how often the pulses occur in speech.
Restore the high level to 20 dB to reproduce the original voice.

## Moving a level change

In “perro” the first fall takes one millisecond. The time `A+19`
sets the end of the high hold. The next point, `+1ms`, follows
that point even when the hold moves. Try shortening the first hold
by seven milliseconds.

```sh
python3 tools/dev/rule_view.py eses AH --text 'El perro corre por la carretera.' --segment 4 --try-time 2=A+12
```

Point 2 moves from `A+19` to `A+12` and point 3 from `A+20` to
`A+13`. Here `A` is 279 ms, so the fall moves from 298–299 ms to
291–292 ms. Point 4 has its own anchor, `R-21`, and stays put.
To keep the change, edit just `A+19` on the winning line and rebuild.
Use `--scope` with that line number to check which other contexts
share the edit. In these sources, `eses AH --scope entry:2867` reaches
only `R` and one diagnostic entry. Other occurrences of `R` can
still take the same branch.

### Checking the result in speech

With the default voice all three rr sounds in the sentence select
the same line. We built a copy changing only `A+19` to `A+12` there.
The [point trace](LEVELS.md#4-l5-the-stream-file) showed these changes.

| Segment | Word | Original fall in ms | Edited fall in ms |
|---:|---|---:|---:|
| 4 | perro | 298–299 | 291–292 |
| 8 | corre | 639–640 | 632–633 |
| 17 | carretera | 1,188–1,189 | 1,181–1,182 |

Only six of 1,344 points moved. All levels, rule IDs, segment timings
and events stayed the same. At 11,025 Hz, AH fell from 20 dB to 0 dB
in three of 405 frames. Every other frame parameter stayed the same.
The waveform also differs later in the sentence. In
[`cascade_block`](../src/synth/synth.c), a frame at AH zero skips
the aspiration noise generator. Later frames draw different noise
samples. Compare the point or frame traces to check the scope of
an edit, even if the waveforms differ for longer.

### Changing the interval

Compare moving the rise and lengthening it in the four-hold case.

```sh
python3 tools/dev/rule_view.py eses AH --entry 122 --try-time 2=A+12
python3 tools/dev/rule_view.py eses AH --entry 122 --try-time 3=+4ms
```

The first command moves points 2 and 3 together. The second keeps
point 2 at `A+15` and moves only point 3, from `A+16` to `A+19`.
To make point 3 independent again, give it an anchored time such as
`A+16`. The preview recompiles a temporary copy and lists changed
base times for this input. It leaves the source alone. If you also
request `--wav`, the recording comes from the installed voice.

## Inspecting a choice

From the checkout in Bash, build the compiler and inspect the
unedited sources. The first example reproduces the Italian rr.
The inspector reports the selected file and line, diagnostic entry,
ordered levels and time expressions.

```sh
zig build host
dc=zig-out/host/clarus-datac
it=(lang/itit/data/{phones.tsv,phones-features.tsv,groups.rules,mouth.tsv,codes-core.tsv,codes.tsv,targets.layout,voicing.rules,aspiration.rules} tests/expected/itit/targets.expected)
for tr in AH AV
do
    "$dc" --explain "targets/$tr" snd=R snd_prev=a snd_next=o lead=35 interior=60 dur=95 "${it[@]}"
    "$dc" --explain "targets/$tr" snd=R snd_prev=R dur=10 interior=4 "${it[@]}"
done
"$dc" --check "${it[@]}"
```

| Inputs | AV entry | AV levels | AH entry | AH levels |
|---|---|---|---|---|
| Between a and o, 60 ms interior | 1375 | 30 30 50 50 30 30 | 1299 | 20 20 0 0 20 20 |
| After R, 4 ms interior | 862 | 30 30 50 50 30 30 | 181 | 20 20 0 0 20 |

The short probe exercises different timing decisions. Even the
number of points differs. The compiler checks each track against
its reference separately. A deliberate level change should make
`--check` report a difference on that track. Restore the original
declaration to repeat the comparison against the baseline.

## Controlling a fall

In the same Italian AV program, `fall-base` is 53 dB. Read this
answer from left to right.

```text
fall-base-6dB A down vowel-drop NA
```

The first level is 47 dB at the transition end. The second is 45 dB
at the end of the next transition. Raising `fall-base` by 1 dB moves
both points up by 1 dB. Changing `level vowel-drop 2dB` to
`level vowel-drop 3dB` lowers the second point to 44 dB everywhere
this answer is used. Write `down vowel-drop+1dB` to make just this
answer fall one extra dB as the control changes. Use `down 3dB`
to keep its drop fixed through future edits.

Each language has a local reference for common two-point falls.
We used the most frequent starting level among the written falls in
each file and linked starts within 6 dB of that reference. Larger
differences stay explicit. In AH, `steady` links the 34 dB holds
with two points. Other uses of 34 dB can have their own settings.
Use the inspector to see where a name applies and to preview its
effect on one sample per reachable reference entry.

```sh
python3 tools/dev/rule_view.py frfr AV --uses rhotic-drop --limit 3
python3 tools/dev/rule_view.py frfr AV --scope rhotic-drop
python3 tools/dev/rule_view.py frfr AV --try rhotic-drop=8dB --limit 3
python3 tools/dev/rule_view.py itit AV --try vowel-drop=3dB --limit 3
```

In French (France), changing the drop on `r` from 10 to 8 dB
raises the second point by 2 dB in 1,496 of 6,440 reference samples.
The Italian edit affects 560 of 3,132 samples.

The [scope report](ADJUSTMENTS.md) checks every region where the
answer can win. For the French setting, only the sound `r` is possible.
For raw data, run these commands with the Bash variables from the
Italian example above.

```sh
"$dc" --coverage AV/snd "${it[@]}" | awk '$2 == 261'
"$dc" --coverage AV/lead "${it[@]}" | awk '$2 == 261 || $2 == 262'
```

Each row gives the source line, diagnostic entry, low bound and high
bound, inclusive. For entry 261, sound numbers 15 and 25 appear on
separate rows. The transition length for 261 ends at 1 ms and for
262 starts at 2 ms. Take the union of the intervals for a line.
Different input regions can produce overlapping rows.

## Choosing the first time

The attack is the time of the first point. In Italian AV, this
answer puts 53 dB at the attack and 51 dB at the start of release.

```text
when after=nasals -> fall-base attack(transition,2ms) down vowel-drop R
```

For a transition shorter than 2 ms the first time is `A`, the end
of that transition. At 2 ms or longer it is `S+1`, one millisecond
after the segment starts. Use the same Bash variables as above to
probe both sides of the boundary. The two diagnostic entries 261
and 262 point to the same source line.

```sh
for ms in 1 2
do
    "$dc" --explain targets/AV snd=i snd_prev=N stress=1 lead="$ms" "${it[@]}"
done
```

Write `attack(measure,threshold)` in place of the first time after
a level on AV, AH or [TL](TILT.md). The threshold ranges from
`1ms` to `32767ms`. Each measure selects `A` strictly below the
threshold and `S+1` otherwise. All later points stay in written order.

| Measure | Diagnostic field | Time compared |
|---|---|---|
| `transition` | `lead` | Initial transition |
| `interior` | `interior` | Segment duration less the transition |
| `duration` | `dur` | Entire segment |

Use separate answers when another point changes or the times use
different anchors. The compiler expands the two choices before
building the program. There is no new runtime operation.

## Writing a program

* Set `#: kind excitation`. Start a decision with `excitation AV`
  or `excitation AH`. Use a single track per decision. Declare
  sound groups before the decision and named levels before its rules.
* Use the [acoustic conditions](ADJUSTMENTS.md#syntax) with
  `when`, `within`, `end` and `otherwise`. The first matching
  answer wins. Use `next-onset=edge` when there is no next segment.
  For example, on Finnish AV, `snd=S snd_next=I onset_next=1` gives
  0, 0, 30, 30. Changing just `onset_next` to 65535 leaves two zeros.
  This synthetic probe isolates the onset test.
* Write a level followed by one or more
  [time expressions](GLOTTAL.md#anchors-and-fractions). A new level
  applies to the times following it. Preserve coincident points and
  their order. A track can have up to eight base points.
* After the first point on AV or AH, `+Nms` adds a nonnegative
  whole number of milliseconds to the preceding time in this answer.
  It keeps the anchors and fraction, even across a level change.
  For example, `R>A@1/3-2 +1ms` ends at `R>A@1/3-1`. Each interval
  and the resulting signed offset must fit in 32 bits. Intervals can
  follow each other or the first point of an `attack`. The compiler
  resolves them separately for both attack choices. A fresh anchor
  starts a new timing calculation. With `0dB R 40dB +0ms NA` the
  two points at `R` remain distinct and in order.
* Use `omit` for a record with no points. A zero level still places
  a point and can affect interpolation and later adjustments.
* A level can be a literal from `0dB` to `100dB`, a previously
  defined name or a name with one signed dB offset. A whole name
  takes precedence. Start names with a lowercase letter and use only
  lowercase letters, digits and hyphens. Reserve `omit`, `burst`,
  `pulse` and `down`.
* After a point, `down` subtracts a literal, named or offset dB
  amount from the current level. The amount must be between zero
  and that level, inclusive.
  Supply at least one time after it. Drops can be chained. For
  example, `50dB A down 3dB R R down 47dB B` gives 50, 47, 47, 0.
  Every level must stay within the allowed range.
* A `pulse` is a complete answer. Write two levels followed by six or
  eight times. Each pair of times holds one level. Six points give the
  sequence first, second, first. Eight add one more hold at the second
  level. The compiler expands both `pulse` and `down` into ordinary
  point records.

## Origin and limits

At Clarus `61098cc` we linked adjacent points across level changes
when they had the same anchors and fraction and their offsets were
equal (19,141 pairs) or one millisecond apart (20,009 pairs). This
covers 18,845 voicing and 20,305 aspiration changes in 33,300 answers
across the 15 languages. Other intervals and ordinary holds retain
their written times. These links are editing choices inferred from
the measured shapes. They need no new VM instructions.

We compared all 15 compiled target sections byte for byte with that
revision. We also moved every linked pair by 3 ms, then separately
widened every interval by 4 ms. In each experiment the compiled
sections matched the result of making the corresponding edits to
the explicit times at `61098cc`.

### Where the timing links apply

Count each boundary between written levels once, including changes
inside a `pulse`. A three-hold pulse contributes two boundaries.
The table excludes times within a hold. “Other” includes 812 AV
boundaries after a conditional attack. Counts describe the sources
at the time of conversion, independent of how often the rules win.

| Language | AV +0ms | AV +1ms | AV other | AH +0ms | AH +1ms | AH other |
|---|---:|---:|---:|---:|---:|---:|
| dede | 790 | 559 | 6,876 | 4,093 | 790 | 857 |
| engb | 1,494 | 525 | 11,954 | 1,189 | 336 | 0 |
| enus | 1,675 | 563 | 12,083 | 1,163 | 342 | 0 |
| eses | 204 | 1,045 | 3,394 | 21 | 1,379 | 2,773 |
| esus | 203 | 965 | 2,921 | 29 | 1,236 | 2,517 |
| fifi | 2,353 | 4,461 | 8,967 | 2,677 | 5,088 | 5,030 |
| frca | 281 | 43 | 2,685 | 97 | 7 | 80 |
| frfr | 313 | 73 | 2,911 | 52 | 0 | 0 |
| itit | 317 | 968 | 1,772 | 34 | 941 | 1,395 |
| jajp | 57 | 38 | 1,139 | 71 | 44 | 0 |
| kokr | 516 | 87 | 1,705 | 490 | 46 | 0 |
| plpl | 343 | 27 | 592 | 33 | 33 | 87 |
| ptbr | 531 | 365 | 4,505 | 20 | 48 | 107 |
| zhcn | 29 | 0 | 2,703 | 22 | 0 | 0 |
| zhtw | 20 | 0 | 2,386 | 24 | 0 | 0 |
| All | 9,126 | 9,719 | 66,593 | 10,015 | 10,290 | 12,846 |

Of the other boundaries, 78,028 use different anchors or fractions
and 599 have another offset difference. For instance, German AH
uses `A>R@1/2` followed by `R>A@1/2+1`. When A and R are 60 ms
apart those points differ by 1 ms. At 61 ms they differ by 2 ms
because the signed distances round toward zero. We kept both forms
and left the conditional attacks independent of later points.

### Earlier controls and measurements

We found the four-hold form in 768 explicit answers at Clarus
`e1464bf`. The two levels alternated at every pair of points in 641
aspiration answers and 127 voicing answers. We kept each time expression
in order, including repeated times. The three new pairs of rhotic
controls use the same snapshot. The acoustic programs compiled to the
same bytes in all 15 languages. For each new pair we also compared an
edit of each level separately against explicitly changing that level
on each qualifying answer. The levels and timing come from Clarus
measurements whose earlier provenance remains unverified.

The programs were inferred from each local Clarus `targets.clm` at
`3e41be0`. We compared the two decisions over 31,032,106 intersecting
input regions. Both a direct traversal and a separate calculation
using sets of compatible entries gave the same counts. Among the
4,187,750 regions with at least six points on either track, 73,377
had identical timing. These counts describe the input partition.
They do not estimate how often a pattern occurs in speech.

We found 10,294 reachable AV entries and 5,866 reachable AH entries
with the six-point return to the outer level. We found 44,943
two-point AV entries with a drop of exactly 2 dB. Many other
falls use different amounts. We kept each time expression and
the local drop in the source.

We derived the attacks from adjacent pairs in the Clarus rules at
`274ca71`. The two answers had identical levels and later times,
and only the first condition added a strict duration test. We found
826 pairs on AV, 101 on AH and 104 on TL. Of these, 634 test
transition length, 368 test interior length and 29 test duration.

For the drop controls, we traced each two-point AV fall at that same
revision to every reference entry it covered during `--check`.
We collected the possible sounds and stresses on the paths to those
entries and used each language's `phones-features.tsv` for sound
classes. We linked a fall only when the entire set fit the stated
class and the amount matched. The counts below are written answers
after combining attacks. Each declaration belongs to one language.

| Control | Where used | Drop | Answers |
|---|---|---|---:|
| `vowel-drop` | Vowels in all 15 languages | 4 dB in both English varieties, 2 dB elsewhere | 19,429 |
| `primary-vowel-drop` | English vowels with primary stress | 2 dB | 4,030 |
| `nasal-drop` | English nasals | 3 dB | 752 |
| `rhotic-drop` | French (France) `r` | 10 dB | 1,036 |
| `diphthong-drop` | Diphthongs in both Mandarin varieties | 2 dB | 514 |

These settings describe subsets. Some primary English vowels fall
by 4 dB and use `vowel-drop`. Mixed sound classes and other amounts
keep their own drops. The compiler accepts an explicit amount in
any of these positions.

After `zig build host`, run `python3 -B tests/tools/check_voicing.py`
to check the associations in the table against the current programs.
This uses only the inventories, rules and layouts. At the initial
settings, the 25,761 answers reach 48,960 distinct entries across
the 15 languages. In 73 of them a different answer outside these
controls can also win. The audit checks the sound classes, the
identity of French `r` and the English primary stress restriction.
It leaves the level values editable.

The named controls are authoring choices based on these measured
patterns. Many context tests and time offsets remain empirical.
Equivalence to the local reference establishes the behavior of
these programs. The original acquisition history remains unverified.
