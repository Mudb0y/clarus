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
when interior=under-65ms -> pulse rhotic-outer rhotic-middle A A+19 A+20 R-21 R-20 R
```

A `pulse` holds the outer level for the first two points, the
middle level for the next two, then returns to the outer level.
Change `level rhotic-middle 50dB` to `level rhotic-middle 45dB`
in the voicing file and rebuild with `-Drule-vm`. Here is what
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

## Inspecting a choice

From the checkout in Bash, build the compiler and inspect the
unedited sources. The first example reproduces the records above.
The inspector reports the selected file and line, diagnostic entry,
ordered levels and time expressions.

```sh
zig build host -Drule-vm
dc=zig-out/host/clarus-datac
it=(lang/itit/data/{phones.tsv,phones-features.tsv,groups.rules,mouth.tsv,codes-core.tsv,codes.tsv,targets.clm,voicing.rules,aspiration.rules})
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
fall-base-6dB A down 2dB NA
```

The first level is 47 dB at the transition end. The second is 45 dB
at the end of the next transition. Raising `fall-base` by 1 dB moves
both points up by 1 dB. Replacing `down 2dB` with `down 3dB` changes
only the second point. To keep the starting level independent of
future edits to `fall-base`, use `47dB` in its place.

Each language has a local reference for common two-point falls.
We used the most frequent starting level among the written falls in
each file and linked starts within 6 dB of that reference. Larger
differences stay explicit. In AH, `steady` links the 34 dB holds
with two points. Other uses of 34 dB can have their own settings.
To check the scope of an edit, search the file for uses of the name.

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
* Use `omit` for a record with no points. A zero level still places
  a point and can affect interpolation and later adjustments.
* A level can be a literal from `0dB` to `100dB`, a previously
  defined name or a name with one signed dB offset. A whole name
  takes precedence. Start names with a lowercase letter and use only
  lowercase letters, digits and hyphens. Reserve `omit`, `burst`,
  `pulse` and `down`.
* After a point, `down NdB` subtracts N from the current level.
  Supply at least one time after it. Drops can be chained. For
  example, `50dB A down 3dB R R down 47dB B` gives 50, 47, 47, 0.
  Every level must stay within the allowed range.
* A `pulse` is a complete answer. Write the outer and middle
  levels followed by exactly six times. The compiler expands both
  `pulse` and `down` into ordinary point records.

## Origin and limits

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

The named controls are authoring choices based on these measured
patterns. Many context tests and time offsets remain empirical.
Equivalence to the local reference establishes the behavior of
these programs. The original acquisition history remains unverified.
