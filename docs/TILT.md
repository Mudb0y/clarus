# Editing spectral tilt

The TL track sets the drop in dB at 3 kHz. Higher values make the
voice darker. The [voice rules](ADJUSTMENTS.md#adjusting-spectral-tilt)
can change individual points, including zeros. Edit `data/tilt.rules`
to change the base intervals for a language.

## Change a falling step

In [Canadian French](../lang/frca/data/tilt.rules), a falling step
starts at 18 dB and ends 3 dB lower. A rising step goes from zero
to 5 dB. The following commands use Bash from the repository root.

```sh
zig build -Doptimize=ReleaseSmall -Dlangs=frca
dc=zig-out/host/clarus-datac
fr=(lang/frca/data/{phones.tsv,phones-features.tsv,groups.rules,mouth.tsv,codes-core.tsv,codes.tsv,targets.layout,tilt.rules} tests/expected/frca/targets.expected)
"$dc" --check "${fr[@]}"
"$dc" --explain targets/TL snd=b snd_prev=R 'snd_next=E~' ju_before=2 "${fr[@]}"
"$dc" --explain targets/TL snd=r snd_prev=S snd_next=A "${fr[@]}"
"$dc" --explain targets/TL snd=b tail=3 next_lead=32 "${fr[@]}"
zig-out/bin/clarus -L fr-CA -o before.wav 'Le renard regarde la route.'
```

Change `level fall-start 18dB` to `level fall-start 8dB`. Repeat the
three queries. The first step moves down by 10 dB on both sides.
The rising step and the reset keep their original levels.

| Entry | Original dB | After the edit |
|---|---|---|
| 772 | 18 18 15 15 | 8 8 5 5 |
| 1025 | 0 0 5 5 | 0 0 5 5 |
| 1148 | 35 35 0 0 0 0 0 0 | 35 35 0 0 0 0 0 0 |

```sh
zig build -Doptimize=ReleaseSmall -Dlangs=frca
zig-out/bin/clarus -L fr-CA -o after.wav 'Le renard regarde la route.'
```

In the default voice the first r has points at 89, 119, 120 and
164 ms in both recordings. The first two points move from 18 to
8 dB and the last two from 15 to 5 dB. The edit changes four
interval pairs in this sentence. `--check` reports the intentional
difference on TL. Restore 18 dB and rebuild to reproduce the reference.

## Writing intervals

Start with `tilt TL`. Define local levels before the first condition.
Use [the usual conditions](ADJUSTMENTS.md) and
[symbolic times](GLOTTAL.md#anchors-and-fractions). A level can be
a whole number from 0 to 100 followed by `dB` or a previously
defined name with an optional signed offset in dB. Reserve `omit`,
`reset`, `step` and `burst` as keywords. A result can contain up to
eight points. Use `omit` for no points.

```text
tilt TL
level neutral 0dB
level steep 35dB
level fall-start 18dB
when sound=b tail=at-least-3ms -> reset steep R B B+30 NA
when sound=b -> step fall-start A+1 fall-start-3dB A>R@3/5+1
otherwise -> neutral A R
```

This small example illustrates the syntax. The full language file
includes additional context. The compiler expands each answer into
ordinary timed points before building the VM program.

| Answer | Levels in dB | Times in point order |
|---|---|---|
| `neutral A` | 0 | A |
| `steep S R` | 35 35 | S R |
| `reset steep R B` | 35 35 0 0 | A R R B |
| `reset steep R R+5 NA` | 35 35 0 0 0 0 | A R R R+5 R+5 NA |
| `reset steep R B B+30 NA` | 35 35 0 0 0 0 0 0 | A R R B B B+30 B+30 NA |
| `step fall-start A+1 fall-start-3dB A>R@3/5+1` | 18 18 15 15 | A A+1 A>R@3/5+1 R |

A reset takes one starting level and two to four interval ends.
The first interval starts at A. Each following interval starts
at the preceding end and uses zero. The zero is fixed even if you
rename or change `neutral`. A step takes the first level, its end,
the second level and its start. The outer endpoints are A and R.
Use explicit points for other changes, for example `10dB S A 5dB R B`.
An ordinary sequence can use an [attack](EXCITATION.md#choosing-the-first-time)
for its first time. For example, British English has
`neutral attack(interior,5ms) R`. This holds the level from A
to R when the interior is shorter than 5 ms, and from S+1 to R
otherwise.

## Evidence and limits

We inferred these conventions from each local Clarus `targets.clm`
at `3e41be0`. Of 41,546 reachable TL entries, 37,673 hold a single
level across two points. Another 2,760 reset at shared boundaries,
790 omit the track and 15 set a single point. All 212 falling and
96 rising steps occur in Canadian French. The 65 unreachable US
English entries remain in the diagnostic numbering.

The level names and links between edits are authoring choices.
In [Korean](../lang/kokr/data/tilt.rules), the lateral levels are
5 dB apart. Editing `lateral` shifts all three. The initial m and
the glide after kk have their own settings. The English files
still have many measured timing exceptions. A zero-valued interval
can determine where the selected voice applies an adjustment, so
even equal and coincident points retain their positions. The
original training procedure is unknown.
