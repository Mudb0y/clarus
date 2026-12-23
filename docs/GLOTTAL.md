# Editing the glottal source

Every language has a `data/glottal.rules` file. OQ is the open
quotient, the fraction of a voicing cycle for which the glottis is
open. DI controls irregularity. The rules place points on both
tracks before [voice adjustments](ADJUSTMENTS.md#adjusting-the-voice-source).
Rebuild with `zig build` to hear an edit.

## A first edit

In [British English](../lang/engb/data/glottal.rules), a glottal
onset can start with a short, irregular pulse. These two named levels
give the open quotient first and irregularity second.

```text
glottal OQ DI
level modal 56 0
level catch third(modal) 100
```

Here `third(modal)` gives 18. The compiler divides the open
quotient in the `modal` row by three and drops the remainder.
Changing `modal` to 62 would make the catch start at 20.

Run the following from the top of the checkout in Bash.

```sh
zig build -Doptimize=ReleaseSmall
dc=zig-out/host/clarus-datac
gb=(lang/engb/data/{phones.tsv,phones-features.tsv,groups.rules,mouth.tsv,codes-core.tsv,codes.tsv,targets.layout,glottal.rules} tests/expected/engb/targets.expected)
"$dc" --check "${gb[@]}"
for track in OQ DI; do
    "$dc" --explain "targets/$track" snd=a snd_prev=pause onset=2 interior=51 "${gb[@]}"
done
zig-out/bin/clarus -L en-GB -o before.wav 'An apple.'
```

The two queries reach the same line, with the answer
`catch A modal A+21 R`. The first point has OQ 18 and DI 100
at the end of the transition. The next two use 56 and 0, first
21 ms later and then at the start of the release.

Try `level catch 36 100`. Rebuild and save another recording.

```sh
zig build -Doptimize=ReleaseSmall -Dlangs=engb
zig-out/bin/clarus -L en-GB -o after.wav 'An apple.'
```

With the default voice the first OQ point moves from 18 to 36 at
0 ms. The two modal points stay at 21 and 57 ms. The event times
stay the same. `--check` now reports a difference from the reference.
Restore the original level and rebuild to finish the experiment.

## Writing a decision

[Japanese](../lang/jajp/data/glottal.rules) only needs one level.
The [shared group](GROUPS.md) `stops` selects `b d g k p t`.

```text
glottal OQ DI
level modal 56 0

when sound=b before!=stops -> modal A B
otherwise -> modal A R
```

For `b` followed by anything outside the stop group, hold the level
until the end of the segment. Otherwise the second point comes at
release. A segment with no release can have those anchors at the same
time. Keeping their names distinct lets a duration edit separate them.

* Start a decision with `glottal OQ DI`, either track alone, or
  the two in reverse order. Define a track once per file. Make
  sound groups before a decision and define levels inside it.
* Each `level` has a name and a value for each column. Names start
  with a lowercase letter and can also contain digits and hyphens.
  Use an integer from 0 to 100, `third(name)` for an earlier
  level in the same column, or a dash to leave the column out.
  At least one column must have a value.
* Write `when` lines in priority order. All conditions on the line
  must hold. Use `within` and `end` for shared conditions. The
  [acoustic conditions](ADJUSTMENTS.md#syntax) include `after`
  for the previous sound, `before` for the next, and `interior`
  for the time between transition and release.
* After the arrow, give a level and one or more times. Repeat for
  each change of level. A track can have up to four points.
  Coincident points keep their order. Write `omit` to select an
  empty sequence for every track in the decision.
* Each track takes the first matching answer that supplies points
  for it or says `omit`. A dash skips that level for the track.
  If every level in the answer skips it, later rules can still
  supply its points. End with a top-level `otherwise` covering all
  columns. The compiler checks reachability for each track.

### Anchors and fractions

| Time | Meaning |
|---|---|
| `S` | Start of the segment |
| `A` | End of the transition |
| `F` | Division within a two-piece transition, or S for a single piece |
| `R` | Start of the release |
| `B` | End of the segment |
| `M` | Midpoint of this segment, rounded toward the start |
| `PA`, `NA` | End of the previous or next transition |
| `A+16`, `M-7` | 16 ms after A, or 7 ms before M |
| `S>A@1/3+1` | One third of the way from S to A, plus 1 ms |

The [time form](FORMATS.md#52-shapes-time-forms-and-pools) evaluator
truncates the signed distance toward zero before adding the offset.
Direction matters. For a 20 ms transition starting at zero,
`S>A@1/3+1` gives 7 ms while `A>S@2/3+1` gives 8 ms.

## When only one track changes

The [Korean rules](../lang/kokr/data/glottal.rules) include these
levels and a rule for a glottal onset inside the block for transitions
of at least 4 ms.

```text
level modal 56 0
level sustained third(modal) 10
level return - 0

when transition=under-89ms -> sustained S>A@1/3+1 S>A@2/3+1 return A modal R
```

Both tracks have two onset points. DI returns to zero at A.
OQ stays at 18 until its next point at R. Inspect the same onset
on a vowel and on `r`.

```sh
ko=(lang/kokr/data/{phones.tsv,phones-features.tsv,groups.rules,mouth.tsv,codes-core.tsv,codes.tsv,targets.layout,glottal.rules} tests/expected/kokr/targets.expected)
for sound in _A r; do
    for track in OQ DI; do
        "$dc" --explain "targets/$track" snd="$sound" onset=2 lead=4 "${ko[@]}"
    done
done
```

For `r`, an earlier rule supplies two OQ points at A and B.
The four DI points still follow the onset. The inspector reports
entry 331 for OQ and 279 for DI. Each column keeps its own diagnostic
number and source location.

## Origin and limits

These files were inferred from each language's local Clarus
`targets.clm` at `3e41be0`. We compared the two controls across
27,776 feasible intersections of their original conditions, checking
the record and diagnostic entry of each against the original evaluator.
The times agree throughout 12 languages. In [German](../lang/dede/data/glottal.rules)
the counts agree but times can differ. The rules therefore use
separate decisions. In [French](../lang/frfr/data/glottal.rules)
and Korean even the counts can differ. A single column can finish
early or receive an extra point.

In both English variants and Finnish, a glottal onset with at least
51 ms of interior has one or two onset points followed by two modal
points. English uses two onset points after a vowel. Finnish uses two
except at the edge or after a pause with less than 49 ms of transition.
The paired Finnish onset uses DI 30, the single one DI 100. We checked
these decisions by projecting every reachable path onto the inputs
of the proposed rule. Expressing 18 as a third of 56 is an authoring
choice consistent with the measured values. The original training
procedure is unknown.

Many individual timings still depend on empirical exceptions.
The [target layout](LAYOUTS.md) preserves diagnostic entries.
The VM runs the new rules through
the [record placement instructions](FORMATS.md), with independent
trace data for the two controls.
