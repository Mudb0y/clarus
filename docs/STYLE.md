# Building a voice with a performance program

[Linden](examples/linden.style) is an original voice variation for a
measured, gently accented reading. It uses a stock voice as its starting
point. Its nine settings are creative choices. They require no training
or historical model files. The underlying languages, presets and their
measurements keep their existing origins.

## Build and listen

Run these commands at the top of the checkout. Two prefixes keep the
ordinary and experimental builds available side by side.

```sh
zig build install -Dlangs=enus -Doptimize=ReleaseSmall -j1 --prefix zig-out/base
zig build install -Dlangs=enus -Doptimize=ReleaseSmall -j1 \
  -Dstyle=docs/examples/linden.style --prefix zig-out/linden
for name in base linden; do
  "zig-out/$name/bin/clarus" -L en-US -v 2 -o "$name.wav" 'Take a walk.'
done
python3 tests/tools/check_style.py zig-out/base zig-out/linden --out zig-out/listen
```

`-Dstyle` applies to **all presets and languages in that build**.
It does not replace a numbered preset. Leave out the option to restore
the ordinary behaviour. A program calibrated for English can change
vowel identity or lexical tone in another language. Listen before
combining languages. The compatibility tests and kernel self-test
hashes apply to an ordinary build.

## Write a part for the voice

Copy the example and change one line at a time. This short version
emphasizes stressed syllables and draws the resonance of unstressed
vowels towards the middle of the vowel space.

```text
nucleus primary scale 108%
pitch primary scale 105%
F1 unstressed toward 500Hz 18%
F2 unstressed toward 1500Hz 15%
```

A percentage on `nucleus` changes the time budget for the vowel and
its associated transitions. It acts after any language-specific
[reductions](RULES.md#vowel-reductions), before the speaking rate,
minimum lengths and sharing of time between segments. `transition`
scales the incoming lead of a phone before splitting and enforcing
minimums. Silence and pause leads are left alone. Some transitions
belong to adjacent nuclei, so one setting can change a neighbor.

`pitch` shifts the output fundamental frequency F0 of a syllable's
pitch points. The predictor keeps its own unmodified pitch history.
The stress belongs to the syllable issuing the point. Its time may
fall in an adjacent segment. Points issued on a pause are unchanged.

`F1`, `F2` and `F3` act on vowel and diphthong targets after the preset
and head size adjustments. A `toward` instruction moves a target by
a fraction of its distance to a chosen center. Moving different vowels
toward the same center reduces the acoustic distance between them.
Timing and this form of vowel reduction can be edited independently.

## Arithmetic and limits

| Channel | Input | Scale | Destination for `toward` |
|---|---|---|---|
| `nucleus`, `transition` | [timing ticks](RHYTHM.md#writing-a-program) | 50–150% | unavailable |
| `pitch` | tenths of a Hz | 75–125% | 50–500 Hz |
| `F1` | Hz | 75–125% | 150–1300 Hz |
| `F2` | Hz | 75–125% | 500–3200 Hz |
| `F3` | Hz | 75–125% | 1400–4000 Hz |

The second field selects `unstressed` (0), `primary` (1), `secondary`
(2), `tone` (stress code 3) or `any`. The tone selector tests the
stress code alone. It does not distinguish individual tones. The first
matching instruction wins. Put `any` last for its channel. An absent
match retains the input. The compiler rejects duplicate selectors and
a setting hidden by an earlier `any`. Blank lines and `#` comments are
allowed. A line fits in 255 bytes before the newline.

Use integer amounts. For `scale p%` compute `trunc(input * p / 100)`.
For `toward centerHz p%`, convert the center to the channel's units,
then add `trunc((center - input) * p / 100)` to the input. Truncation
is toward zero even for negative differences. The weight ranges from
1 through 100%. Zero or absent targets stay unchanged. Values outside
1 to 1,000,000 are passed through to keep arithmetic bounded.

## Trace and verify

```sh
zig build host
gen=zig-out/host/gen_style
"$gen" --explain docs/examples/linden.style F1 unstressed 550
"$gen" --explain docs/examples/linden.style F2 unstressed 1177
"$gen" --explain docs/examples/linden.style pitch primary 1977
"$gen" docs/examples/linden.style
```

The first three commands locate the line and evaluate it with the
same integer interpreter as the renderer. The last emits the C array.
Each instruction stores a channel and stress in one byte, a percentage
in the next and an optional little-endian destination in two bytes.
A zero tag ends the program. Linden uses 37 bytes including the
terminator. No parser or per-utterance allocation is needed in the
renderer. The default build omits the program.

The [example check](../tests/tools/check_style.py) records both the
ordinary and styled readings, then renders both again with identical
forced timing. In the first pair the vowel in `take` changes from 153
to 162 ms and `a` from 48 to 44 ms. In the second pair the first
pitch target goes from 197.7 to 207.5 Hz. The weak vowel's F1 moves
from 550 to 541 Hz. With the [light vowel setting](US-ENGLISH.md),
this vowel after the stop has no explicit F2 or F3 target. An additional
fixed reading of *Call a friend* tests those channels. On the weak
vowel the first F2 target moves from 1177 to 1225 Hz and the first F3
target moves from 3094 to 3047 Hz. The check compares every target,
its time and diagnostic entry, and the event files.
Forcing a plan can omit context from the original text analysis.
Compare the two forced runs with one another.

For builds containing every language, run the wider check as well.

```sh
python3 tests/tools/check_style.py zig-out/base zig-out/linden --all-languages
```

This compares a sentence or short passage in each of the 15 languages.
With Linden, 308 of the 454 segment durations changed. Sound identities,
stress, word membership, accent and phrase membership stayed the same.
This checks where the program acts. It cannot tell whether the result
sounds natural to a listener.

This example is one way of using the existing languages to author a
voice. It neither creates a new pronunciation system nor establishes
the provenance of the underlying historical measurements.
