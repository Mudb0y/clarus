# Editing speech rules

Clarus compiles editable programs that turn phonemes into
sounds. Start with [Japanese](../lang/jajp/data/realise.rules). It shows how
to split an affricate, fold an h into the following vowel and keep the
measured fallback for an unusual input. [Korean](../lang/kokr/data/realise.rules)
shows how the boundary before a phone affects its onset. [US English](../lang/enus/data/realise.rules)
shows how to give two occurrences of the same sound different sources.
To trace a word from speech to the rule that produced its sounds, try the
[phoneme viewer](SEGMENTS.md#from-speech-to-the-source). For a first
pronunciation edit, try the [Spanish nasal rule](SEGMENTS.md#a-first-edit).
All 15 languages also have [duration settings](#duration-settings),
[pause rules](PAUSES.md), [transition decisions](#transition-decisions),
[consonant releases](#consonant-releases), [sound lengths](RHYTHM.md),
[pitch settings](#pitch-settings), [pitch target counts](COUNTS.md),
[pitch heights](HEIGHTS.md), [pitch target placement](PLACEMENT.md),
[bandwidths, nasal frequencies and the five formants](BANDS.md),
[voicing and aspiration](EXCITATION.md), [glottal source levels and timing](GLOTTAL.md),
[spectral tilt](TILT.md),
[frication envelopes](NOISE.md), [noise bands and stop bursts](FRICATION.md) and
[shared target spans and voice adjustments](ADJUSTMENTS.md). Eleven languages also have
[editable accent rules](ACCENTS.md) for target heights and times.

For a list of the available acoustic tracks and voice adjustments, run
`python3 tools/dev/rule_view.py jajp targets`. See the [source viewer
examples](ADJUSTMENTS.md#finding-a-sound-in-the-source) to trace a decision
and preview a change.

## Build and listen

Run these commands from the top of the checkout.

```sh
zig build -Doptimize=ReleaseSmall
zig-out/bin/clarus -L ja-JP -o sample.wav '今日はいい天気ですね。'
zig build check-rules
```

All 15 languages use `data/realise.rules`. Fixed durations, [pause rules](PAUSES.md),
[transition decisions](#transition-decisions), [consonant releases](#consonant-releases)
and [vowel reductions](#vowel-reductions)
come from `data/timing.rules`. Edit [transition, consonant and nucleus
lengths](RHYTHM.md) in `transition.rules`, `consonant.rules` and
`nucleus.rules` respectively. Pitch settings and [target ownership](#pitch-ownership)
come from `data/pitch.rules`. Edit the number of pitch targets per
syllable in [`data/counts.rules`](COUNTS.md). Set the heights of the
points in [`data/heights*.rules`](HEIGHTS.md). In Mandarin you can
[change the contour for a tone](HEIGHTS.md#changing-a-mandarin-contour),
[adjust the pitch decline across a phrase](HEIGHTS.md#changing-pitch-across-a-phrase)
or [edit the final syllable](HEIGHTS.md#changing-the-final-syllable)
and preview which syllables use it. Move individual contour points
in [`data/placement*.rules`](PLACEMENT.md).
Where present, `data/accents.rules` supplies the accent tables.
Set the five formant bandwidths, nasal pole and nasal zero in
[`data/bands.rules`](BANDS.md). Each formant frequency has its own file,
`data/formant-1.rules` through `data/formant-5.rules`. See
[inspecting a formant and previewing an edit](BANDS.md#finding-and-editing-a-glide),
[editing F1](BANDS.md#moving-a-vowel-and-its-half-glides)
and [setting a glide threshold](BANDS.md#short-glides-and-missing-targets).
Set the two source amplitudes in [`data/voicing.rules` and
`data/aspiration.rules`](EXCITATION.md). Set the open quotient and irregularity points in
[`data/glottal.rules`](GLOTTAL.md) and the spectral tilt in
[`data/tilt.rules`](TILT.md).
Set the overall frication level in
[`data/noise.rules`](NOISE.md). Set the parallel bands, release bursts and bypass in
[`data/frication.rules`](FRICATION.md).
`data/targets.rules` supplies held levels, [voice adjustments to bandwidths](ADJUSTMENTS.md#adjusting-bandwidths),
[F4 and F5 adjustments](ADJUSTMENTS.md#adjusting-the-upper-formants),
[adjustments to the glottal source](ADJUSTMENTS.md#adjusting-the-voice-source)
and other voice adjustments.

To find a rule by ear, [list the sounds in a sentence](RHYTHM.md#finding-a-rule-by-ear)
and select one by its start time. The same segment number works for
its sound length and all its acoustic tracks. To change the melody,
[list the pitch points in a recording](HEIGHTS.md#finding-pitch-points-in-a-recording)
and select one by its point number.

Duration and acoustic programs share [phonetic groups](GROUPS.md)
derived from each language's sound inventory. Use `rule_view.py` to
locate their uses and preview a change to a class.

### Sharing an answer

In timing, pitch, accent and acoustic programs, use `or` between
alternatives on a `when` line. For example, the German release rule

```text
when sound=k before=velar-stops or sound=t before=alveolar-stops -> release
```

matches a **k** before a velar stop or a **t** before an alveolar stop.
Both conditions on one side of `or` must hold together. Any enclosing
`within` (or `if` in accent programs) applies to both sides.
The compiler tries each alternative in order, just as if it were on a
separate line. The first match wins. Each alternative has its own rule
number in `--explain` and points to the shared line. Split the line if
you want to change just one answer.

### Sharing conditions

Use `within` when consecutive answers apply to the same context.
For example, the [German targets](../lang/dede/data/targets.rules)
test the sound ahead, voice and nucleus once for five alternatives.

```text
within before=m voice!=regular-female nucleus!=no
  when next-join=word -> idle+100Hz*2
  when sound=E,E:,I,Y,e,oe,y -> idle+150Hz*2
  when after=p -> idle+250Hz*2
  when sound=@,A,R,a,i,j,w -> idle+200Hz*2
  otherwise -> idle+250Hz*2
end
```

Here `otherwise` only applies within the block. The third answer has
the same frequency as the last one, but moving it would let the
fourth line match some of its contexts. To change one context,
keep the alternatives in their original order.

### Using an earlier answer as an exception

The [Finnish F2 program](../lang/fifi/data/formant-2.rules) uses
the following choices in one context for unstressed `u`.

```text
when after=fricatives onset=none -> 850Hz,800Hz
within onset=none
  when before=I -> 800Hz,900Hz
  otherwise -> 750Hz,800Hz
end
```

The first line already handles every case after a fricative with
no onset. The block below can therefore omit `after!=fricatives`.
Changing the definition of `fricatives` moves the boundary in just
one place. Moving the first line below that block would hide it.

The same reasoning applies to different tests. In [Japanese
timing](../lang/jajp/data/nucleus.rules), a rule for
`word-size=under-4 two-ahead!=d` returns 78 ms. The next block
requires `two-ahead!=d,k,n,o,s`, so it can only see words of four
or more syllables. Always check that the earlier answer covers the
entire excluded context before dropping a condition.

### What the rules cover

Editable rules supply the answers for all 1,501 original tree outputs.
These cover 16 segment choices, 231 timing decisions, 606 pitch outputs
and 648 acoustic outputs. The compiler takes declarations, shapes and
diagnostic entry numbers from [layouts](LAYOUTS.md). All 15 language directories
are free of `.clm` files. The [test data](../tests/expected/README.md)
is only needed for comparisons.
[Voice rules](VOICE.md) set resting frequencies, bandwidths and formant
shifts. Many measured exceptions remain in the rules. Recovering a
shorter general rule requires checking every context it changes.
Rebuild after an edit. A syntax error stops the build.

To compare two builds side by side, use separate output directories.

```sh
zig build -Doptimize=ReleaseSmall --prefix zig-out/editable
zig build -Doptimize=ReleaseSmall -Dfuse-rules=false --prefix zig-out/reference
python3 tools/dev/compare_speech.py zig-out/reference zig-out/editable --voice-sweep
```

The second build keeps the answers and diagnostic maps separate. See the [size comparison](LAYOUTS.md#where-trees-still-run).
Editable `ReleaseSmall` builds enable [rule fusion](LAYOUTS.md#fusing-rule-answers-with-diagnostic-maps)
by default. Use `-Dfuse-rules=false` to keep separate programs or
`-Dfuse-rules` to try fusion in another build mode. Both forms use
the same rule sources and entry numbers. Fused programs return the first matching
[ordered row](FORMATS.md#59-compiled-clm-layout). Its position gives
the diagnostic entry. The compiler can assign one-byte codes to
frequent conditions in each section. Keep writing the conditions in
full. The rule viewer shows the original comparisons and source lines.
Compare memory, first-use time and synthesis
time alongside file size.
The independent `-Dprocedural` option enables the acoustic storage experiment.
Explicit segment programs take priority when present.

Use `check-rules` to test a migration. For segments it compares each program with
[expected records](../tests/expected) in the same inventory. For shared onset programs it compares every combination of
current phone, previous phone, next phone and boundary. It also varies
stress and the next phone's class whenever either input reads them. The
checker varies class independently of the phone, even for combinations
that cannot occur in speech. The expected records include the resolved flap
source. The comparison covers every field, including source IDs and onset flags.
[Per-phone programs](SEGMENTS.md#checking-a-change) can read a larger context.
The compiler checks these by intersecting the possible values of each feature.
If a change deliberately
alters a pronunciation, the standalone program still builds. The comparison
prints a counterexample so you can inspect the difference before deciding
whether to keep the edit.

By default `check-rules` also compares the compiled sections in the
standalone packs with those built during verification. Each layout
requires a rule for every mapped output. For example, omitting
`nucleus.rules` stops compilation of `timing/nucleus`. The pack audit
also rejects older trees, imported models and test answers. Across all languages it counts
1,485 model rule outputs, including the [1,212 compiled as ordered rows
in ReleaseSmall](LAYOUTS.md#where-trees-still-run). The independent segment
comparisons cover the other 16 outputs. Use `clarus-datac --audit-rules FILE.pack`
to check an individual pack and see how many conditions each stage stores.

For an end-to-end comparison, use two installed builds with their own
executables and libraries. Keep the unmodified reference in a separate
directory, such as `work/baseline`. The candidate below is `zig-out`.

```sh
python3 tools/dev/compare_speech.py work/baseline zig-out
python3 tools/dev/compare_speech.py work/baseline zig-out --language en-US
python3 tools/dev/compare_speech.py work/baseline zig-out --input-file
```

The full run checks 306 pairs of WAV files and event logs across all
15 languages. It exercises eight voices, six rates, inline head-size
changes, pauses and additional English pronunciation examples. It
reports the first differing byte and the input to reproduce it. This
sample complements the exhaustive checks for individual rules.
Use `--input-file` for text outside the active Windows code page. Both
clients then read the same UTF-8 bytes through `-f`. A separate run
without that option also tests command-line character conversion.

For a second comparison of two editable installations, run
`python3 tools/dev/compare_stages.py BEFORE AFTER`. The tool uses
one sample per language and compares WAV, segments, targets, frames,
events, features, phones, pitch heights, holds, segment spans and cuts.
Use `--language en-US` for one sample or `--emulator qemu-i386`
to run a 32-bit Linux candidate from an x86-64 host.

### Comparing every reachable entry

Use Python 3.10 or later and two builds with `host/clarus-datac` that
understand answer sheets. You can use the same build for both arguments.
From the checkout under test, run each comparison separately.

```sh
python3 tools/dev/compare_targets.py work/baseline zig-out --all-entries
python3 tools/dev/compare_targets.py work/baseline zig-out --all-entries --timing
python3 tools/dev/compare_targets.py work/baseline zig-out --all-entries --pitch
```

The baseline compiler reads [layouts](LAYOUTS.md) and flat answer
sheets. The candidate reads those layouts and the speech rules.
The checker writes each language's queries to a temporary file. It
compares answers as they arrive, so large expanded pitch records stay
in memory for just one query at a time. The first command checks acoustic
records. The next two cover timing and pitch, including the expanded
accent records. Add `--language enus` to check a single locale.

For an [accent program](ACCENTS.md), the first differing row and field
are numbered from one in the expanded record. Count the conditions
first, then the answer. A height has one answer field. A placement has
a span and percentage. For example, changing the first `110%` answer
in [French `height accent-high`](../lang/frfr/data/accents.rules) to
`111%` reports `law-h` row 5, field 33. The 32 conditions agree and
the height differs.

The checker finds one input for each reachable reference entry.
For each signed feature it considers the intervals separated by
thresholds, set members and the values immediately after those members.
It intersects the allowed values of each feature as guards enter the
prefix. After each entry it excludes the consumed guard from subsequent
matches at that level. Even if two entries return the same answer, the
baseline must reach the requested entry number and the candidate must
match both the answer and the number.

Features vary independently, so some inputs cannot arise in ordinary
speech. One input per entry can miss a new condition that changes only
part of that entry. Keep the compiler checks and speech comparisons.
For additional samples, replace `--all-entries` with `--samples 4096`.

## English word groups

For the US pronunciation changes and the five adjustments applied to
the acoustic and pitch predictions, see [US English delivery](US-ENGLISH.md).

To change the class of an inflected verb, start with the shared
[English verb families](VERBS.md). Use the word groups below for
context clues such as the words that distinguish two readings of `bass`.

The US and British readers use the same
[word groups](../lang/en/data/cues.rules) to split compounds, tag
parts of speech, check syllables, place accents and choose between
pronunciations. Each bracketed
heading starts a group. Use lowercase ASCII letters and straight
apostrophes, separate spellings with whitespace and start comments
with `#`. Order within a group is immaterial. The compiler rejects
duplicate spellings within one group, empty groups, duplicate headings
and words longer than 64 characters. A spelling may appear in several
groups. Keep the existing headings when editing words. The reader
refers to those groups by name.

For example, `[onsets]` lists ordinary initial consonant clusters.
`[name_onsets]` adds clusters like `szcz` for names like Szczecin.
All-caps words use only the ordinary list, so adding `vl` to the name
list leaves the spelling of VLAN alone. Use `[codas]` for final clusters.
The `[non_name_next]` group helps distinguish street names from titles.
In `[accent_singular_endings]` each entry matches the last two letters
of a word ending in `s`. The other `accent_` groups match whole words.
`[after_letter_a]` lists words that make initial `A` sound like a
letter, as in "A equals B". List exceptions to the `-ward` boundary
in `[unsplit_ward]`. A single entry for `steward` covers `stewards` too.

For Roman numerals, put section labels such as `chapter` in
`[roman_structure]` and personal names or titles in `[roman_title]`.
The preceding word must start with a capital. A structural label
can introduce a single I or L. Either group permits multi-letter
numerals from XL upward or when abbreviation expansion is off.
The [shared reader](../src/text/roman.c) recognizes standard
spellings up to 3,999. German, English, Spanish, Italian, Polish
and Portuguese each decide which of these to read as numbers.
French also accepts some other spellings and keeps its own groups.

Try `The bass clarinet.` before and after putting `clarinet` on a
new line immediately below `[bass_music]`. Run these commands for
each build and keep the first WAV under a different name.

```sh
zig build install -Dlangs="enus engb" -Doptimize=ReleaseSmall -Dfuse-rules -j1
zig-out/bin/clarus -L en-US -o bass.wav 'The bass clarinet.'
```

The edit changes the vowel of `bass` from `A` to `e` in the L3
segment trace for both dialects. In the [homograph resolver](../lang/en/src/homograph.c), a nearby
instrument counts toward the musical reading. An adjacent fish cue
takes priority. Compare with `The bass swam in the river.` and
`The bass player.` in both dialects. Rebuild after removing the
extra spelling to restore the previous behaviour. The word groups
are compiled separately from the five program sections that `check-rules`
compares, so test these edits with speech.

## English prefixes and suffixes

Edit [affixes.rules](../lang/en/data/affixes.rules) for both dialects.
Try the smallest change that fits a family of words. A direct dictionary
entry wins over an affix rule. Rules run in file order, so put a longer
spelling first if the shorter one would find the wrong stem.

```text
# spelling   minimum   stress   boundary   US       GB
tion         3         pre      join       0SXn     0Sxn
```

For `tion`, at least three letters must remain. `pre` requests stress
on the last syllable of the stem. `heavy` restricts the shift to heavy
syllables, `keep` leaves stem stress alone and `demote` makes room
for primary stress on the suffix. Use `join` to continue the stem or
`split` to start another syllabic part. In a pronunciation, digits
`0`, `1` and `2` mark unstressed, primary and secondary stress.
A dot starts a new part. A final `=` reuses the US pronunciation.

The first group, `[clitics]`, also applies before a stem goes to the
spelling fallback. The remaining `[suffixes]` need a recognized stem.
Use `+plural`, `+possessive`, `+trailing` (apostrophe after s),
`+past`, `+would`, `+have`, `+am` or `+will` in the US column to
choose an inflection by sound. These operations need `keep join` and
`=`. Spelling changes and linking sounds still live in
[word.c](../lang/en/src/word.c).

The last group, `[prefixes]`, omits the boundary column. Use `plain`
for ordinary prefixes. `combine` promotes the prefix before a
one-syllable head. `counter` promotes it before a head stressed on
the first syllable. For example, compare `microbot` and `microbiology`.
Build and listen in both dialects as for the word groups above.

## Duration settings

Start with [US English](../lang/enus/data/timing.rules) and
[Brazilian Portuguese](../lang/ptbr/data/timing.rules). Each fixed setting
controls one output. The same key has the same meaning across languages.
Use the [pauses section](PAUSES.md) after the settings when the length
depends on context, as it does for German voice changes. An omitted
output falls back to the timing model.

| Key | Meaning |
|---|---|
| `minimum-transition 1 ms` | Floor for a transition after scaling for speech rate. |
| `minimum-interior 3 ms` | Floor for an interior piece. Also used for the vowel squeeze allowance. |
| `minimum-second-part 3 ms` | Minimum length of the second half of a split transition. |
| `units-per-ms 10` | Number of ticks in one millisecond in this model's speed formula. |
| `punctuation-transition 50 ms` | Closing transition when the ordinary pause lead is zero. |
| `voice-change-pause 50 ms` | Unscaled silence on a change of voice head size. |
| `stop-transition outside` | Whether the transition after a syllable-initial voiceless stop falls `inside` or `outside` the vowel nucleus. |
| `following-glides-and-liquids inside` | Whether glides and liquids after the vowel in the same syllable are `inside` or `outside` the nucleus. |
| `transition-target off` | Use `on` to allow for a pitch target 97 percent through an undivided vowel transition. |

Use whole milliseconds for fixed durations. Only the punctuation transition
is converted to ticks here. In Brazilian Portuguese, 50 ms becomes 500
ticks before speed scaling. The voice-change pause stays at 50 ms.
Keep `units-per-ms` in sync with the model's speed formula and measured
lengths. It describes the unit of the data and is independent of the
user's speech rate.

```sh
zig build host
zig-out/host/clarus-datac --explain timing/pause.mark \
  lang/ptbr/data/phones.tsv lang/ptbr/data/mouth.tsv \
  lang/ptbr/data/codes-core.tsv lang/ptbr/data/codes.tsv \
  lang/ptbr/data/timing.rules lang/ptbr/data/timing.layout tests/expected/ptbr/timing.expected
```

The inspector prints 500 and the line in the settings file. Try changing
the punctuation transition to 41 ms on a scratch branch. The inspector
will print 410. Running `zig build check-rules` will flag the difference
from the original 500. Restore 50 ms for identical speech.

The compiler checks that the layout specifies one integer result
with the expected unit. It computes the self-test vectors from the
rules. The comparison build requires exact agreement with the recorded
value. The pack stores a direct result at the original output number
and entry zero.

The 93 fixed outputs were transcribed from the existing Clarus timing
models at `3e41be0`. The measured values retain their `measured` origin
and references to the original corpus descriptions. The setting names,
unit conversion and direct execution are new. Document new measurements
in the file header before distributing a changed setting.

## Transition decisions

The `transitions` section follows any pause programs in `timing.rules`. Its conditions
use the local sound window, including `after` for the preceding sound,
`before` for the following one and `three-ahead` for the third following
sound. Use the same groups, ordered conditions and nested scopes as
[pause rules](PAUSES.md). Names such as `word-type=rise`,
`word-break=none` and `emphasis=none` use the language's own code tables.
Only features declared in the local timing model are available.

Each language has two decisions about the transition into a sound.

| Program | Allowed outcomes | Effect |
|---|---|---|
| `transition-parts` | `single`, `divided` | Choose one piece or request two pieces for the transition. |
| `transition-target` | `off`, `on` | Allow space for a pitch target 97 percent through an undivided vowel transition. |

The duration engine scales the measured lead for speech rate. A divided
lead longer than 1 ms puts the smaller half first for odd lengths. Each
piece is then raised to its own minimum. A request to divide a lead of
1 ms or less still takes the single-piece path.

For a single piece, first apply `minimum-transition`. With a pitch target
on a vowel, compute `floor(97 * length / 100)` in milliseconds and leave
at least `minimum-second-part` after that point. For example, a 40 ms
lead places the target at 38 ms. With a 3 ms minimum after the target,
the lead grows to 41 ms. The two flags themselves never undergo rate
or unit conversion.

In [Canadian French](../lang/frca/data/timing.rules) the target can be
enabled in two contexts, both requiring a head setting of at least 65.
The group `voiceless-or-pause` is defined earlier in the file.

```text
transition-target
  within head-size=at-least-65
    when after=w phrase-type=wh-question before=pause -> on
    when after=j two-back=p previous-stress!=none three-ahead!=voiceless-or-pause -> on
  end
  otherwise -> off
```

Inspect the first context with the original feature names.

```sh
zig-out/host/clarus-datac --explain timing/lead.target \
  lang/frca/data/phones.tsv lang/frca/data/mouth.tsv \
  lang/frca/data/codes-core.tsv lang/frca/data/codes.tsv \
  lang/frca/data/timing.rules lang/frca/data/timing.layout tests/expected/frca/timing.expected \
  v_head=65 snd_prev=w p_type=8 snd_next=0
```

This prints `transition pitch target on` and entry 8 of 17. Try a head
setting of 64. Changing the threshold to 64 then enables the target
while retaining entry 6 for that input. Use `zig build check-rules` to
detect the difference from the reference. For a second example,
[Korean](../lang/kokr/data/timing.rules) allows division only at a
syllable join. Its pitch target is always off, expressed as the fixed
setting `transition-target off` before the programs.

All 15 division programs and 11 conditional pitch-target programs were
derived from the existing Clarus timing measurements at `3e41be0`.
Four languages already had constant targets. The grouping, ordered
exceptions and shared defaults describe those measurements. The earlier
training history remains unverified. The timing arithmetic above comes
from the local [duration engine](../src/model/dur.c). The compiler
checks the scalar values and diagnostic entries against the timing
answer sheet. In English, `notyet` can affect both decisions. Preserve the
distinction between an unresolved neighbor and a known edge.

## Consonant releases

The final section in `timing.rules` is `pieces`. Its `release` program
chooses the length of a separate release at the end of a consonant.
An outcome of `none` leaves the span in one piece. Use a positive
length for a candidate release. As with a closing transition, the
compiler converts milliseconds to the model's resolution exactly.

Here is the complete [Japanese release](../lang/jajp/data/timing.rules).

```text
pieces

group oral-stops b d g k p t

release
  when sound=k before!=pause,S,f,k,p,s,t -> 15ms
  when before=oral-stops -> none
  when sound=b,d,p -> 5ms
  when sound=g before!=S,a,o,s -> 20ms
  when sound=g,t -> 10ms
  otherwise -> none
```

Order matters here. A k before b gets 15 ms because the first rule
wins. A t before b gets no separate release. Use `length` to name
recurring values at the top of a release program. The names `none`
and `punctuation` are reserved. Groups defined in earlier sections
are still available.

The release conditions use features declared with `uses dur` in the
timing model. The `sound` is the realized sound. `phoneme` tests its
source, as in [Polish](../lang/plpl/data/timing.rules).
`previous-accent` reads the word accent of the preceding segment,
which can belong to the same word. It uses the language's
`w_accent` codes.

The [duration engine](../src/model/dur.c) splits the span only when
the release is positive and shorter than the span. It subtracts the
release from the span, then scales closure and release separately
for speech rate. Both pieces must meet `minimum-interior`. For example,
a 60 ms span and 15 ms release start as 45 ms and 15 ms before
scaling. The transition into the consonant is counted separately.

Inspect the exception for a Brazilian Portuguese t before S.

```sh
zig-out/host/clarus-datac --explain timing/tail \
  lang/ptbr/data/phones.tsv lang/ptbr/data/mouth.tsv \
  lang/ptbr/data/codes-core.tsv lang/ptbr/data/codes.tsv \
  lang/ptbr/data/timing.rules lang/ptbr/data/timing.layout tests/expected/ptbr/timing.expected \
  snd=t snd_next=S
```

The inspector prints 50 ticks, or 5 ms, and entry 11 of 18.
Change `snd_next` to `a` for 100 ticks and entry 16. Use
`zig build check-rules` to compare all regions after editing.

The 15 programs come from local Clarus timing measurements at
`3e41be0`. The two Mandarin varieties share the same stop timings
but differ on `_A` in the ordinary context. The first rule in
[Mainland Mandarin](../lang/zhcn/data/timing.rules) gives it no
release. In [Taiwan Mandarin](../lang/zhtw/data/timing.rules) it
can reach the 10 ms fallback. The programs retain both results and
the original diagnostic IDs. The source groupings are new and the
earlier training history of the measurements remains unverified.

## Vowel reductions

A nucleus is the vowel or group of sounds at the center of a syllable.
The [US English rules](../lang/enus/data/timing.rules) shorten it in two
circumstances. Both can apply to the same vowel.

```text
scale-nucleus 1 90% accent unaccented carry before
scale-nucleus 2 90% same-syllable index-below 2 after p t k
```

The first rule applies to an unaccented word when the last syllable
before the word was still before its phrase's nuclear stress, or when
that state has reset. The second applies just after a syllable-initial
p, t or k. Try removing k and rerunning `zig build check-rules`. The
comparison shows the affected preceding sound and syllable position.

The number after `scale-nucleus` selects an existing stage from 1 through
4. Stages run in numerical order. Each uses its own percentage from 1%
to 255% if all its conditions hold, otherwise 100%. The engine rounds
down to whole milliseconds between stages and applies the speaking rate
afterwards. For example, 14 ms becomes 12 ms and then 10 ms after two
90% reductions. A single 81% factor would give 11 ms.

| Condition | How it matches |
|---|---|
| `accent unaccented`, `accent weak` | Word accent code 0 or −1 respectively. |
| `carry before`, `carry on`, `carry after-one`, `carry after-many` | The preceding syllable's position relative to nuclear stress. The last choice means two or more syllables after it. |
| `same-syllable` | The preceding sound belongs to this syllable. |
| `index-below 2` | The segment's zero-based position within its syllable is less than 2. Positive thresholds up to 32767 are supported. |
| `after p t k` | The preceding sound is in this list. Use sound symbols from the language inventory. Write this condition last. |
| `after edge` | There is no preceding sound in this stretch. |

Use one to four distinct conditions on a line. Each must have a
corresponding feature in the timing model. For an example of a different
choice of sounds, see [Taiwan Mandarin](../lang/zhtw/data/timing.rules).

```sh
zig-out/host/clarus-datac --explain timing/nucleus.scale2 \
  lang/enus/data/phones.tsv lang/enus/data/mouth.tsv \
  lang/enus/data/codes-core.tsv lang/enus/data/codes.tsv \
  lang/enus/data/timing.rules lang/enus/data/timing.layout tests/expected/enus/timing.expected \
  snd_prev=p same_syl_prev=1 seg_in_syl=1
```

This prints 90 and entry 1 of 5. Try b and f in place of p. Both return
100, with original entries 3 and 4 respectively. A test marked
`diagnostic only` preserves this distinction. Speech skips it. If a
deliberate edit removes distinctions needed for the original entry IDs,
the compiler can assign two entries for match and fallback. An exact
comparison still requires every original ID and result.

The 12 rules in German, British and US English, Spanish (Spain),
Canadian French, Italian, Polish and Taiwan Mandarin were inferred from
the Clarus timing models at `3e41be0`. The compiler checks the new
conditions against the original predicates by splitting each input
domain wherever either predicate could change. A threshold splits at
the threshold. A set member splits at that value and its successor.
One representative of each combination of intervals covers the full
signed 32-bit feature domain. The original programs yield 354 regions
in total across the 12 outputs. The checker verifies both the fast
and diagnostic paths of the compiled bytecode.

## Pitch settings

[British English](../lang/engb/data/pitch.rules) gives a good starting
point. Each accent can place several targets on a syllable. A target
specifies where the voice should be in its pitch range at a given time.
The first list below enables six kinds of targets. The second keeps four
of those kinds on the syllable that generated them, even if a target
falls outside its syllable. The other two use the syllable containing
the target time, with an [ownership rule](#pitch-ownership) for ambiguous cases.

```text
height-order backward
locate-syllable target-time

accent-targets opening stress-low stress-high optional-low-1 optional-stress-low ending
assign-to-emitter opening stress-high optional-low-1 optional-stress-low
count-from accent
ordinary-third-height 50%
```

Ask the inspector to decode a target list.

```sh
zig-out/host/clarus-datac --explain pitch/law.kinds \
  lang/engb/data/phones.tsv lang/engb/data/mouth.tsv \
  lang/engb/data/codes-core.tsv lang/engb/data/codes.tsv \
  lang/engb/data/pitch.rules lang/engb/data/pitch.layout tests/expected/engb/pitch.expected
```

The inspector prints 21601, entry zero, the source line and the names of
all six targets. With `--pack` it recovers the names from the stored
integer alone. Try removing `stress-low` from the first list. The value
changes to 21569. The second list stays at 5185. Restore the original
list before running `zig build check-rules`.

### Target names

Use each name at most once in a list. Order in these lists is immaterial.
The accent algorithm determines the order of targets in speech. Write
`none` for an empty list. Keep the second list within the first.

| Name | Where the accent algorithm can place the target |
|---|---|
| `opening`, `second-opening` | First syllable of a phrase starting with an unaccented word |
| `conditional-opening` | Second opening with exclusions for initial stress and onset |
| `prestress-opening` | Opening before the stress of an accented first word |
| `early-low` | Opening low when at least two syllables precede the first word's stress |
| `leading-low`, `stress-low` | Copy of the low before stress, or low on the stressed syllable itself |
| `stress-high`, `delayed-high` | High on stress, or one or two syllables later when there is room in the word |
| `fallback-low` | Low at a word boundary, according to stress, closure and the next onset |
| `following-low` | Low one syllable after stress within the word |
| `optional-low-1`, `optional-low-2` | Low one or two syllables after stress before the next accent |
| `optional-stress-low`, `optional-word-low` | Low on stress, or on the following syllable if available in the word |
| `ending` | Targets from the main stress to the phrase end |

### Choosing and placing targets

| Setting | Meaning |
|---|---|
| `height-order backward` | Compute the last target first so the next height is available. Use `forward` for rank order. Times always follow rank order. |
| `locate-syllable target-time` | Locate a target by time. Use `span-start` to locate it by the start of its span. |
| `count-from accent` | Use the accent rule's count where it applies. Use `model` to keep the count predictor. |
| `empty-accent fallback` | Consult the general predictor when the accent rule places no targets. Use `silent` to keep the empty result. |
| `first-count`, `last-count`, `pause-count` | Fixed target count from 0 to 8 for the indicated role. A nuclear or combined role has its own output. |
| `ordinary-third-height`, `nuclear-third-height` | Third target height for that role in whole percentages of the pitch window above the floor. A negative percentage places the target below the floor, subject to the voice minimum. |

### Pitch frame

| Setting | Example and effect |
|---|---|
| `phrase-drop 25 tenths-hz` | [Finnish](../lang/fifi/data/pitch.rules) requests a 2.5 Hz drop over the phrase. Zero selects 0.3 Hz per syllable. The voice limits the drop. |
| `frame-products wrap32` | [Korean](../lang/kokr/data/pitch.rules) wraps two intermediate products to signed 32 bits. Use `wide` to keep the full products. |
| `flat-floor on` | [Canadian French](../lang/frca/data/pitch.rules) keeps the pitch floor level. |
| `group-declination on` | [Japanese](../lang/jajp/data/pitch.rules) computes declination over a pause group. |
| `tonal-frame on` | [Mandarin](../lang/zhcn/data/pitch.rules) uses the tonal frame. |

Use `off` to disable any of the three switches. These settings apply
only to outputs present as fixed integers in the model. Deleting a
setting restores the original output. Enabling a new target kind does
not create a measured height or timing table for it. Inspect the
available predictions and test edited speech before distributing a pack.

The 69 settings come from the corresponding Clarus `pitch.clm` files at
`3e41be0`. The names describe the operations in [pitch.c](../src/model/pitch.c)
and [pitch_law.c](../src/model/pitch_law.c). The compiler uses the same
direct results and independent reference checks as fixed durations.
See [Editing accent rules](ACCENTS.md) to change a target height or
time in context and inspect which rule wins.

## Pitch target counts

The [count guide](COUNTS.md) explains how to change the number of
points in a contour, follow a named rule and check the result against
the original. For example, [Mandarin](../lang/zhcn/data/counts.rules)
uses three points for tones two and three at the end of a phrase.
Before another third tone it also takes word position into account.
When `count-from accent` applies, the accent rules can override the
count. The chosen value becomes `item_count` for height and timing.

## Pitch ownership

The pitch floor can drop from one syllable to the next. A target in
the lead of a vowel can use either floor. Changing the owner can change
the pitch while leaving the target time and the height above the floor
alone. In [German](../lang/dede/data/pitch.rules), a nuclear syllable
after a vowel first uses the preceding floor at 108 ms.

```text
ownership

nuclear
when previous-class=vowel,glide,liquid,nasal,fricative,stop syllable-duration=at-least-108ms -> previous
otherwise -> current
```

Try the following commands after `zig build host`.

```sh
dir=lang/dede/data
for length in 107 108; do
  zig-out/host/clarus-datac --explain pitch/d-n \
    "$dir/phones.tsv" "$dir/mouth.tsv" "$dir/pitch.layout" tests/expected/dede/pitch.expected "$dir/pitch.rules" \
    prev_cls=1 syl_dur="$length"
done
```

The first query prints `current syllable` and the second prints
`previous syllable`. Change `108ms` to `109ms` and both select the current
syllable. The reference entry for 108 ms remains 1. Run `zig build check-rules`
to locate the disagreement, then restore the threshold. To hear an edit,
rebuild with `zig build`.

### Change one target in speech

In [British English](../lang/engb/data/pitch.rules) find
`when nucleus-duration=under-176ms -> current`. With the original
line in place, run the following in a scratch checkout.

```sh
zig build install -Doptimize=ReleaseSmall
zig-out/tools/clarus-stage -L engb --emit L5=before.tsv \
  -w before.wav -o before.events -- 'That was eight.'
```

Replace `current` with `previous` on that line only. Rebuild and compare.

```sh
zig build install -Doptimize=ReleaseSmall
zig-out/tools/clarus-stage -L engb --emit L5=after.tsv \
  -w after.wav -o after.events -- 'That was eight.'
cmp before.events after.events
diff -u before.tsv after.tsv
```

The nucleus of “eight” lasts 167 ms in this example. At 402 ms, one
`F0` value changes from 1290 to 1293 in tenths of a hertz. The two
event files match. The effect is small enough to miss by ear. Restore
`current` and rebuild to return to the reference speech.

### When ownership applies

[The pitch engine](../src/model/pitch.c) first checks the position of
the target relative to the syllable start, lead and any known fold.
`assign-to-emitter` can settle the choice immediately. The following
rules cover the remaining ambiguous cases. A missing output defaults to
the previous syllable. The floor index is clamped at the start of the group.

Put `ownership` after the fixed settings. Write a block only for a role
with a corresponding output. Nuclear means primary stress in a word
reaching the language's nuclear accent level.

| Role | Output | Used in |
|---|---|---|
| `ordinary` | `d-o` | [US English](../lang/enus/data/pitch.rules) and [Brazilian Portuguese](../lang/ptbr/data/pitch.rules) |
| `nuclear` | `d-n` | [German](../lang/dede/data/pitch.rules) before the end of the phrase |
| `nuclear-final` | `d-nl` | [British](../lang/engb/data/pitch.rules) and US English on the final syllable |

The first matching answer wins. Conditions on one line must all hold.
`within` and `end` share conditions across several lines. An inner
`otherwise` ends its group. Finish each role with `otherwise -> current`
or `otherwise -> previous`. A list such as `coda-class=glide,liquid`
accepts either class. Use `!=` to exclude a list. For language codes,
pass `codes-core.tsv` and `codes.tsv` as in the British English example
above. Names and signed numeric codes are accepted.

### Ownership conditions

Use `under-` for a strict upper bound and `at-least-` for an inclusive
lower bound. Durations use whole milliseconds normalized to speed 50.
The [feature builder](../src/model/feat.c) uses zero-based positions.

| Condition | Meaning |
|---|---|
| `syllable-duration`, `nucleus-duration` | Length of the syllable or its nucleus, for example `under-241ms` |
| `target-gap` | Time from the previous target to the start of the syllable, clamped to zero for an overlap |
| `last-height`, `last-high` | Previous height or the most recent high in this phrase, for example `under-20%`. Negative heights map to zero. Missing values use −1. |
| `last-class` | Previous target's role and rank code. `under-1` includes the first ordinary target and missing history. |
| `previous-class`, `coda-class` | Class just before the syllable or immediately after the nucleus within it. Use `edge` when absent. |
| `stress`, `syllable-size` | Stress category or segment count |
| `word-class` | Ordered word class. The cut points `content` and `verb` stand for 2 and 3. |
| `word-accent`, `previous-accent`, `word-type` | Current or preceding word's accent level, or current word's type |
| `accent-two-ahead`, `accent-three-ahead` | Accent level two or three syllables ahead if primary-stressed in this phrase. Otherwise no level matches. |
| `syllables-to-accent`, `accents-so-far` | Distance to the next accented syllable (zero if none) or accents counted so far |
| `phrase-syllables`, `phrase-words`, `words-left` | Phrase size or words after the current word |
| `phrase-index`, `syllable-in-phrase`, `word-in-phrase` | Phrase position or position within the phrase |
| `phrase-type`, `break`, `boundary-tone` | Language codes from `p_type`, `p_break` and `p_boundary` |

These five programs were inferred from the corresponding Clarus
`pitch.clm` files at `3e41be0`. The timing cutoffs and exceptions are
empirical. The shared six-class condition, German length threshold and
Portuguese pitch-history checks describe observed behavior. The compiler
uses the [flag program](FORMATS.md) for synthesis and keeps the original
entry numbers for diagnostics. With `--check` it partitions the inputs
at both sets of conditions and compares the answers and entry numbers.

## Inspect one segment decision

```sh
zig build host
zig-out/host/clarus-datac --explain segments/seg \
  lang/jajp/data/phones.tsv lang/jajp/data/mouth.tsv lang/jajp/data/realise.rules \
  phone=a previous=h
```

The inspector prints source locations for the base spelling and selected
action, followed by the clause, emitted sounds and raw record. In this
example the first guard for h fails because the current
phone is a. Clause 2 supplies the aspirated onset. Swapping the two phones
and asking for `phone=h next=a` selects clause 1, which emits nothing.
To inspect a saved program, replace the three input filenames with
`--pack FILE.pack`. Generate that file with `clarus-datac -o FILE.pack`
and the same three inputs. Saved programs omit source locations.
See [contextual spellings](SEGMENTS.md) for an example with nested conditions.

For an English flap, run the following command twice, changing
`stress=primary` to `stress=secondary` on the second run.

```sh
zig-out/host/clarus-datac --explain segments/seg \
  lang/enus/data/phones.tsv lang/enus/data/mouth.tsv lang/enus/data/realise.rules \
  phone=F previous=i stress=primary
```

Both runs emit F. The primary stress selects t as its source and the
secondary stress selects d. This distinction is visible in the segment
record even when listening alone would miss it.

## Write a program

Give the file the ordinary Clarus header. Use `#: kind segments`, the
language tag and a specific `#: source` identifying the evidence used to
write the rules. Use `#: origin authored` for newly written rules.
For rules derived from measurements, use `#: origin measured` with
a `#: corpus` line identifying those measurements. Segment statements select existing
sounds from the inventory. They contain no acoustic coefficients.
Use one statement per line. Separate words with spaces or tabs. Begin
comment lines with `#`. Names are case-sensitive.

Every phoneme must have exactly one spelling. Names are the symbols in
`phones.tsv`, with no apostrophes.

| Statement | Meaning |
|---|---|
| `copy a i u` | Each listed phoneme produces the sound of the same name. |
| `prefix _ a i u` | Each produces its name with the prefix attached, such as `_a`. |
| `spell tS t S` | One input produces one or two named sounds, in order. |
| `trace ch t S` | Like spell, with the input phoneme recorded as the source of each sound. |
| `silent h` | This phoneme contributes no sound of its own. |
| `group open a e o` | Name a set of phonemes. Refer to it later as `$open`. |

A group may also contain earlier groups. Use `edge` for an absent neighbour.
After the spellings and groups choose either [per-phone contexts](SEGMENTS.md)
or the shared onset rules described below.
In per-phone contexts, use [patterns](SEGMENTS.md#sharing-a-decision)
to share part of an ordered decision between several phone blocks.
The viewer can preview an edit across every use or just one of them.

For example, the following statements fold h into the onset of a vowel.

```text
group open a A e E o O
when phone h next $open -> mute
when phone $open previous h -> aspirate
otherwise plain
```

The first matching clause wins. All the field and value pairs on one line
must match. Each field can occur once per clause. End the program with one
`otherwise ACTION`.

| Field | Values |
|---|---|
| `phone` | Current phoneme or group. Required for inspection. |
| `previous`, `next` | Phoneme, group or `edge`. The inspector defaults to `edge`. |
| `boundary` | `none`, `syllable`, `word`, `phrase`, `pause` or `edge` before the current phone. The inspector defaults to `none`. |
| `stress` | Current syllable's stress, one of `none`, `primary`, `secondary` or `mandarin` (level 3). The default is `none`. |
| `next-class` | Manner class of the next phoneme, such as `liquid` or `stop`. The inspector defaults to `edge` even if `next` is set. |

The actions `plain`, `aspirate`, `glottal` and `double-h` select the onset
on the first sound. The second sound always has a plain onset. The action
`mute` suppresses the entire spelling. Use `from PHONEME` to set the source
of the first sound and give it a plain onset. The second sound keeps its
original source. All actions leave silent spellings silent.
The interpreter reads the original input phones on both sides, even
if another clause suppresses the sound of one of them.

## Bytecode and limits

The `rules/seg` section uses version 1 for shared onset rules and
[version 2](SEGMENTS.md#packed-program) for per-phone contexts.
Its count is the phoneme count. For version 1 the layout is as follows.
The first two bytes per phoneme specify sound IDs in the low seven bits
and the trace flag in bit 7. A zero byte marks a missing sound. The
remaining bytes form a bounded first-match program.

- One byte gives the number of eight-byte masks. The masks follow. Bit
  zero of byte zero represents value zero and bit 63 denotes an absent
  neighbour. A boundary uses its own six values.
- Each clause starts with a guard count and an action. Each guard gives an
  input slot and mask index, one byte each. A failed membership test skips
  the remaining guards in that clause. An empty clause returns the default.
- Action IDs 0 through 4 select plain, aspirate, glottal, double-h and mute.
  An action ID of 5 plus a phoneme index selects that phoneme as the source.
- The loader verifies all operand ranges, spelling IDs, instruction lengths
  and the final unconditional return. It rejects ambiguous packs containing
  two realisers. The interpreter needs no heap, recursion or backward jumps.
- This format allows 63 phonemes, 127 non-pause sound IDs, 255 masks and
  4,096 program bytes excluding spellings. The compiler accepts up to 80
  words on each line. Version 2 supports longer spellings and additional
  input fields.

## Provenance and migration status

The five shared onset programs below were written by examining the existing Clarus
inventories and the output of the corresponding Clarus models at
`3e41be0`. The rule organization and interpreter are new. The spellings
and exceptions are constrained by the reference behavior. This work does
not independently establish the origin or licensing of earlier data.

| Locale | Reference | What the rules express | Contexts checked |
|---|---|---|---:|
| [zhcn](../lang/zhcn/data/realise.rules) | [seg](../tests/expected/zhcn/realise.expected) | Prefixed sounds and six split affricates | 571,320 |
| [zhtw](../lang/zhtw/data/realise.rules) | [seg](../tests/expected/zhtw/realise.expected) | The same spellings in this locale's inventory | 571,320 |
| [jajp](../lang/jajp/data/realise.rules) | [seg](../tests/expected/jajp/realise.expected) | Case variants, affricates, h folding and the Q fallback | 190,464 |
| [kokr](../lang/kokr/data/realise.rules) | [seg](../tests/expected/kokr/realise.expected) | Glide spellings, source marks and boundary-sensitive onset selection | 534,600 |
| [enus](../lang/enus/data/realise.rules) | [seg and flap](../tests/expected/enus/realise.expected) | Vowel and syllabic onsets, glide spellings and the source of a flap | 34,142,304 |

The [other ten programs](SEGMENTS.md#language-notes) use per-phone
contexts. Together these 15 programs cover all 16 segment trees, including
the separate US English flap source. The original reference files remain
available for comparison and for looking up original leaf numbers. The
inspector reports clause numbers for shared onset programs and instruction
offsets for per-phone programs. Both can change after an edit.
