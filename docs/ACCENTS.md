# Editing accent rules

Start with [US Spanish](../lang/esus/data/accents.rules). In this language
a low target can move by half the pitch window when two stresses meet.
For a later accent with one word left, the following rules give 60% in
a clash and 10% otherwise.

```text
height fallback-low stress-low
  if clash=yes
    when first-accent=no words-left=1 -> 60%
    when first-accent=no words-left=2 -> 90%
    when first-accent=yes words-left=1 -> 70%
    when first-accent=yes words-left=2 -> 130%
  end
  when first-accent=no words-left=1 -> 10%
  when first-accent=yes words-left=1 -> 20%
  when first-accent=yes -> 80%
  otherwise -> 40%
```

The two names on this heading share the same eight rules. Both targets
will change if you edit one answer. A height is a signed whole percentage
of the pitch window measured upward from the floor. The engine applies
the voice minimum afterwards. A time is a percentage from 0 through 100
of a named interval. For example, the same language places a high
target 30% into the transition after its syllable if the coda code is
zero. Either other coda code delegates timing to the general predictor.

```text
time accent-high
  when coda=1 -> model
  when coda=2 -> model
  otherwise -> 30% of here.following-lead
```

## Edit and listen

To find an accent by listening, use the [pitch point
inspector](HEIGHTS.md#finding-pitch-points-in-a-recording). With
`--point` it replays the accent inputs from the selected syllable and
shows the enclosing conditions of the matching line.

Build from the checkout root. The following commands inspect the first
example and render a sentence.

```sh
zig build -Doptimize=ReleaseSmall
zig-out/host/clarus-datac --explain pitch/law-l \
  lang/esus/data/phones.tsv lang/esus/data/mouth.tsv \
  lang/esus/data/pitch.layout tests/expected/esus/pitch.expected lang/esus/data/accents.rules \
  first-accent=no words-left=1 clash=yes
zig-out/bin/clarus -L es-US -o sample.wav 'Mi casa tiene dos ventanas.'
```

Expect 60%, rule 1 and the file and line that supplied it. Change
`clash=yes` to `clash=no` on the command line to see 10% from rule 5.
The inspector assumes zero for omitted fields. You can also use
`--pack FILE` in place of the source files. A pack retains the
conditions and rule order. Line numbers require source files.

Try changing the first 60% to 65%. Repeat the commands above. The
inspector can exercise the exact context even if the spoken sentence
does not contain it. Run `zig build check-rules` to see the first
difference from the original measurements. Restore 60% to make that
comparison pass. Document new measurements in the header when making
a permanent change.

## How a block works

A heading starts a target definition and ends the previous one. There
is one file of kind `accents` per participating language, alongside
[`pitch.rules`](RULES.md#pitch-settings) and `pitch.layout`.
The compiler checks the names and fields against that layout.

* Read from top to bottom. **The first matching answer wins.** All
  conditions on a line must hold. Omit a field to accept any value.
* `if` opens a group whose conditions apply to every enclosed answer.
  A failed test skips to the line after the matching `end`. If a group
  matches and gives no answer, scanning continues after its `end` too.
* `when` tests one or more conditions and gives an answer after `->`.
  Each field can occur once along a path. Whole lines starting with
  `#` are comments. Indentation is for readability.
* `otherwise` answers unconditionally within the current group. It
  must be last there. End every target definition with a top-level
  `otherwise`. Only `if` takes an `end`.
* `model` stops the search and requests the general height or time
  predictor. A missing sound interval also defers to the predictor.
  For an existing interval from A to B the time is
  `A + floor((B - A) * share / 100)` in milliseconds.

| Heading name | Height output | Time output | Applies to |
|---|---|---|---|
| `opening` | `law-i0` | `time-i0` | First opening and prestress opening |
| `second-opening` | `law-i1` | `time-i1` | Second and conditional openings |
| `leading-low` | `law-lc` | `time-lc` | Copy before the stress |
| `stress-low` | `law-l` | `time-l` | Low at the stress |
| `fallback-low` | `law-fb` | `time-fb` | Word boundary low |
| `accent-high` | `law-h` | `time-h` | Both high placements |
| `following-low` | `law-pl` | `time-pl` | All five low placements after a high |
| `ending` | `law-end` | `time-end` | From the main stress to the phrase end |

Only definitions selected by this language's model appear in the file.
To find the output for the inspector, use the middle columns prefixed
with `pitch/`. Selecting the active target kinds and attributing each
target to a syllable are separate [pitch settings](RULES.md#target-names).

### When a ranked height still matters

An accent replaces the height used for the spoken point. The
`h_next` input to an earlier rank always comes from the next
**ranked** prediction, before any replacement. This distinction
matters when editing the [height rules](HEIGHTS.md).

For example, suppose a syllable has three points and the language
predicts heights backwards. Rank 2 gives 13, rank 1 reads 13 and
gives 12, and rank 0 reads 12 and gives 11. If the last two points
have accents of 70, the three heights used for speech are 11, 70,
70. A change to the ranked answer of 13 can still affect the first
point. Changing the accent of 70 cannot change what rank 1 reads.

Ordinary playback skips a ranked prediction only if an accent
supplies the height, the prediction cannot fail and no earlier
prediction needs it. A [height trace](LEVELS.md#height-inputs-for-a-recorded-f0-point)
shows both answers. The example uses the synthetic dependency test
in [t_pitch_law.c](../tests/unit/t_pitch_law.c).

## Reading conditions

Flags take `yes` or `no`. For `slot` choose `main`, `next`, `later`,
`final` or `main-final`. Other fields accept signed integers from
−128 to 127. The tables below describe the codes that the engine
actually produces. Language-specific codes come from the language's
inventory and code tables. Inspect the complete field lists in
[kind_accents.c](../tools/datac/kind_accents.c) and their definitions
in [pitch_law.c](../src/model/pitch_law.c). Layouts vary per target.
The compiler rejects fields outside the selected layout.

### Heights

| Conditions | Interpretation |
|---|---|
| `first-accent`, `series` | First accent flag in the short layout. In the longer layout, series starts at zero and alternates 3 and 4 after the fifth accent. |
| `words-left`, `clash` | Count of following words at level zero or above, capped at two. Clash means primary stress on the immediately preceding syllable. |
| `first-phrase`, `phrase-type`, `level`, `break` | Stretch-initial phrase flag, phrase type, word accent level and break code. |
| `gap`, `previous-minimum` | Inter-accent distance class from 0 to 3, or 4 without a preceding accent. The flag tests the previous accent against the language's accent threshold for equality. |
| `initial-us-low`, `initial-de-low` | Does the first low land on the phrase's first sound under the US or German sound selection rule? |
| `verb`, `before-main` | 0 for other words. Verb positions are 1 at stretch start, 2 at later phrase start, 3 after a function word and 4 elsewhere. The flag means immediately before the main word. |
| `sole-accent`, `start-length`, `accent-onset`, `initial-stress`, `late-start` | Opening context. Number of syllables before the first accented word capped at two, its onset class and two stress flags. |
| `slot`, `rank`, `count` | Ending position, zero-based target rank and total targets on the item. |
| `nuclear`, `tone`, `boundary`, `next-nuclear` | Phrase codes. A missing next phrase gives −1. |
| `after-main`, `prestress`, `onset-size` | Syllables after the main stress capped at three, syllables before it in the main word capped at two, and preceding sounds in the stressed syllable capped at two. |
| `preceding-accent`, `word-after-main`, `vowel-start` | Prior accent status, presence of a following word and initial stressed vowel onset code. |

Longer layouts can inspect neighboring word classes and levels, the
intervening separator, the distance in vowel syllables to the next
audible word, its neighbors, and the previous phrase type. In these
layouts `stress-position` counts from one up to three and `word-tail`
counts trailing syllables up to two. Two rules explicitly check unused
fields for zero. Their `paddingN=0` tests retain the complete original
condition, including on artificial diagnostic inputs.

### Times

The reference syllable is the syllable from which the accent algorithm
measures time. It can differ from the one that receives the target.

| Conditions | Interpretation |
|---|---|
| `rank`, `count`, `slot`, `nuclear`, `phrase-type` | Ending target position and phrase codes. |
| `closed`, `word-final`, `phrase-final`, `start-closed`, `end-closed` | Syllable position and closure. End closure can refer to the end of the word or phrase, depending on target kind. |
| `after`, `before`, `onset-size` | Remaining and preceding syllables in the word and sounds before the vowel, capped at two. For endings, `after` counts to the phrase end up to three. |
| `previous-onset`, `previous-glide`, `onset-flag` | Prior onset class (6 if absent), a glide or lateral just before its vowel, and the target's initial stress or next-word vowel test. |
| `coda`, `next-onset`, `glide-two-ahead` | Coda 0 is empty, 1 has other sounds, 2 includes an obstruent. Next onset 0 is absent, 1 is a vowel, 2 a nasal, 3 another sound. |
| `main-position`, `de-low`, `us-low`, `opening-vowel`, `clash` | Main word position flags, low-sound classes, phrase-initial vowel onset and preceding stress. |
| `word-tail`, `intervening`, `post-low-offset`, `post-low-glide`, `accents-before` | Trailing syllables, syllables in intervening unaccented words, post-high placement and its onset, and preceding accents. |
| `next-stress`, `previous-target`, `oral-closure` | Following accented stress, a target on the preceding syllable of this word and closure ignoring a nasal after a nasalized vowel. |

### Timing spans

Choose an anchor and a part, for example `next.vowel` or
`phrase-end.first-lead`. Anchors are `here`, `previous`, `next`,
`next2`, `phrase-start`, `phrase-end`, `word-end` and `next-word`.
An interior excludes the transition into a sound. A total includes it.

* Vowel choices are `vowel`, `vowel-total`, `vowel-only`, `vowel-nasal`
  and `vowel-extended`. The two nucleus rules are `de-nucleus` and
  `en-nucleus`.
* Other parts are `first-interior`, `first-total`, `first-lead`,
  `first-whole-lead`, `final-consonant`, `before-vowel`,
  `before-vowel-total` and `following-lead`.
* Standalone spans include `de-low`, `us-low`, their `-total` versions,
  `following-obstruent` and `final-interior`.
* To select a sound before the vowel, use a search window of `syllable`,
  `word`, `phrase` or `cluster`, followed by `.first` or `.last`.
  The cluster window extends to the phrase start if two or more sounds
  precede the vowel. Append `-skip-lg` to pass liquids and glides or
  `-skip-nlg` to pass nasals too. Add `-reset` to take the first sound
  of the syllable when every candidate was skipped. For instance,
  `word.first-skip-lg-reset` occurs in the US Spanish low timing rule.

## Provenance and verification

The files express the ordered measurements already in Clarus at
`3e41be0`. We recovered the attribute and span names from Clarus's own
pitch computation. The conversion grouped contiguous rows that shared
conditions. Within each group it repeated that process on the remaining
conditions, always preserving the original row order. This removed
26,074 repeated tests across 90 outputs. The two shared selectors count
twice in these totals. These are measured decisions. The new names,
grouping, compiler and VM do not establish the upstream rights to the
older measurements.

During `zig build check-rules` the compiler opens the serialized program
with the engine's loader, expands every block back to full ordered rows
and checks every constraint, wildcard, result and explicit fallback.
Equal rows in equal order give the same first matching answer for every
attribute vector. The checker also executes one example per row against
a separate scan of the original table. Some examples match an earlier
row. The complete comparison includes those shadowed rows.
`--eval pitch` expands the measured record and retains entry zero.

## Packed program

A `CLM_O_MATCH` output stores the pooled record index, the byte length
before padding and the original entry count of one. The first two bytes
of the record give the attribute count and the height (0) or time (1)
mode. Each instruction carries a byte counting the condition bytes, the
conditions themselves and a little-endian 16-bit operand. Bit 7 of the
count identifies a group. Its operand gives the forward distance from
the end of this instruction to the end of the group. A successful group
continues into the next instruction. A failed answer continues after its
operand.

Each condition uses the upper five bits for a field index and the low
three for an equality value from 0 to 6. Code 7 introduces a signed
byte. Answer operands encode the signed height or the span number in
the low byte and the percentage in the high byte. The value −32767
requests the general predictor. A program occupies at most 65,535 bytes,
with one zero pad byte for odd lengths. The loader checks lengths,
attribute bounds, repeated tests, nesting and jump destinations. Each
group adds at least one test, limiting depth to 32. The interpreter
advances without allocating memory or using a runtime stack for groups.
