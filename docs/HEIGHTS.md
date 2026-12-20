# Changing pitch heights

Use `-Drule-vm`. Choose the [number of points](COUNTS.md), set the
height of each point here and choose its [time](PLACEMENT.md). The
synthesizer turns each height into a frequency using the current voice
and phrase position.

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
zig build host -Drule-vm -Doptimize=ReleaseSmall
dc=zig-out/host/clarus-datac
dir=lang/plpl/data
set -- "$dir/phones.tsv" "$dir/mouth.tsv" "$dir/codes-core.tsv" \
       "$dir/codes.tsv" "$dir/pitch.clm" "$dir"/heights*.rules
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

For instance, in [German](../lang/dede/data/heights.rules) a phrase
break takes precedence over nuclear tone in `final.2` and
`nuclear-final.4`. At that break both call `phrase-break`. A low
boundary gives 0% and other boundaries give 35%. Without the break,
the second final point consults the following height for high and low
nuclear tones. The fourth nuclear-final point uses nuclear tone alone.
British English uses the boundary tone for that fourth point.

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
zig build -Drule-vm -Doptimize=ReleaseSmall
zig-out/tools/clarus-stage --session apple.cls --emit L5=before.tsv -w before.wav
awk '$5 == "F0"' before.tsv
```

## Provenance and limits

The values and contexts come from each language's existing Clarus
`pitch.clm` at `3e41be0`. We grouped equivalent results, factored
defaults and compared conditions across ranks. We derived short rules
for 16 decisions in German, British and US English, Spain Spanish and
Polish. Both Mandarin varieties retain the exact measured pairs. The
large ordinary and nuclear programs are still mostly measured
exceptions. The underlying linguistic causes of many cuts and the
earlier training provenance remain unknown.

The compiler checked all 109,113 reference regions in the 186
nonconstant height outputs across 15 languages at migration. Each
program preserves the original diagnostic entries separately from its
editable answers. The [binary format](FORMATS.md) uses forward skips
and signed returns. The VM build uses [pitch layouts](LAYOUTS.md) for
declarations, probes and diagnostic partitions. Reference comparisons
use `pitch.clm`.
