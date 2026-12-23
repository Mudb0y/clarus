# Editing the overall frication level

The AF track sets the strength of the noise that feeds the
[parallel bands and bypass](FRICATION.md). Each language has a
`data/noise.rules` file. Rebuild with `zig build` to hear the change.
[Voice adjustments](ADJUSTMENTS.md#overall-frication) apply after
these points have been placed.

## A quieter English s

In [British English](../lang/engb/data/noise.rules) and
[US English](../lang/enus/data/noise.rules), the highest point of
an s drops by 3 dB before a pause and another 2 dB if it follows t.
All three levels depend on one setting.

```text
frication AF
level hiss 70dB
level final-hiss hiss-3dB
level after-t final-hiss-2dB
```

In Bash, run these commands from the top of the checkout.

```sh
zig build -Doptimize=ReleaseSmall -Dlangs=engb
dc=zig-out/host/clarus-datac
gb=(lang/engb/data/{phones.tsv,phones-features.tsv,groups.rules,mouth.tsv,codes-core.tsv,codes.tsv,targets.layout,noise.rules} tests/expected/engb/targets.expected)
"$dc" --check "${gb[@]}"
"$dc" --explain targets/AF snd=s snd_next=a interior=7 "${gb[@]}"
"$dc" --explain targets/AF snd=s snd_next=pause interior=6 "${gb[@]}"
"$dc" --explain targets/AF snd=s snd_next=pause snd_prev=t interior=7 "${gb[@]}"
zig-out/bin/clarus -L en-GB -o before.wav 'Six silver spoons.'
```

| British English context | Levels in dB | Time of peak | Entry |
|---|---|---|---|
| Before a | 60, 70, 60 | Halfway from A to R | 9 |
| Before a pause, 6 ms interior | 57, 67, 57 | A + 1 ms | 5 |
| After t before a pause, 7 ms interior | 55, 65, 55 | Halfway from A to R | 4 |

To [preview the change](ADJUSTMENTS.md#finding-a-sound-in-the-source)
before editing, use the same host build.

```sh
python3 tools/dev/rule_view.py engb AF --uses hiss
python3 tools/dev/rule_view.py engb AF --entry 3
python3 tools/dev/rule_view.py engb AF --try hiss=60dB
```

Entry 3 shows the chain from `hiss` through `final-hiss` to `after-t`.
Seven of 744 sampled entries change. The three peaks drop from 70,
67 and 65 dB to 60, 57 and 55 dB.

Change `level hiss 70dB` to `level hiss 60dB` in the British English
file. Repeat the three queries. Each level drops by 10 dB. The times
and entry numbers stay the same. Rebuild to hear the change.

```sh
zig build -Doptimize=ReleaseSmall -Dlangs=engb
zig-out/bin/clarus -L en-GB -o after.wav 'Six silver spoons.'
```

In the default voice the first s has points at 0, 55 and 110 ms.
The change gives levels of 50, 60 and 50 dB at those times.
`--check` now reports a difference on AF. Restore the original 70dB
and rebuild to reproduce the measurements.

## Choosing an envelope

Start a decision with `frication AF` on its own. Use the same
[conditions, named levels and point syntax](FRICATION.md#writing-a-rule)
as a single noise band. AF can have up to six points. The levels
range from 0 to 100 dB. A level can be absolute or an earlier name
with one signed offset. The compiler rejects missing names and
out-of-range results. On AF the names `peak` and `decay` are reserved
along with `burst` and `omit`.

The compiler expands these envelopes into ordinary points. A marks
the end of the transition, R the start of the release and B the end
of the segment. See [times and fractions](GLOTTAL.md#anchors-and-fractions).

| Answer | Equivalent points |
|---|---|
| `peak 65dB` | `55dB A 65dB A>R@1/2 55dB R` |
| `peak 65dB at S+1` | `55dB A 65dB S+1 55dB R` |
| `burst 65dB` | `0dB A R 65dB R B` |
| `decay 65dB` | `0dB A R 65dB R R+5 60dB R+6 50dB B` |
| `decay 65dB from 55dB` | `55dB A R 65dB R R+5 60dB R+6 50dB B` |
| `decay 65dB release-only` | `65dB R R+5 60dB R+6 50dB B` |

A peak needs at least 10 dB. A decay needs at least 15 dB. On a
decay you can replace the two intermediate times by appending
`at` and two times after the level and any closure choice.
The first is the last point at full strength. The second is the
point 5 dB below it. The last point at B is 15 dB below full strength.
Keep coincident points in order. Voice adjustments can address them
independently.

### A change in the release length

In [Brazilian Portuguese](../lang/ptbr/data/noise.rules), compare
the following two contexts. Unspecified inputs default to zero.

```sh
pt=(lang/ptbr/data/{phones.tsv,phones-features.tsv,groups.rules,mouth.tsv,codes-core.tsv,codes.tsv,targets.layout,noise.rules} tests/expected/ptbr/targets.expected)
for ms in 15 16; do
    "$dc" --explain targets/AF snd=k tail="$ms" "${pt[@]}"
done
```

The shorter tail selects `burst k-strong` at 60 dB. The longer
one selects `decay k-strong+5dB at R+5 A>B@1/2`. It holds 65 dB
through R+5, steps to 60 dB at the A to B midpoint and ends at 50 dB.
Other sounds and contexts can have different thresholds and times.

## Origin and limits

These rules were inferred from each language's local Clarus
`targets.clm` at `3e41be0`. We compared 21,128 reachable AF entries.
Of 2,783 three-point records, 2,776 have a peak 10 dB above equal
ends. The other seven are delayed onsets in Japanese. All 2,150
six-point decays and two releases without closures follow the
same level differences. Of the six-point cases, 83 use different
intermediate times from the usual R+5 and R+6.

The level names and which edits propagate are authoring choices.
The original training procedure is unknown. The conditions for
Portuguese stop strength, Finnish tap times and Korean Z still
contain many empirical exceptions. The AF and AB tracks make
independent decisions even when they share timing. The compiler
uses [target layouts](LAYOUTS.md) for diagnostic entries and the
target answer sheets for comparison.
