# How many pitch targets does a syllable need?

A pitch target is a point in time with a pitch height. In the editable
build, each language's `data/counts.rules` supplies the variable target
counts for syllables. Start with [Mandarin](../lang/zhcn/data/counts.rules).
Both final roles have the same rule.

```text
final nuclear-final
when tone=2..3 -> 3
otherwise -> 2
```

A rising or third tone gets three points. Other tones get two. In the
interior of the phrase, the next tone can matter too. Two consecutive
third tones use a shorter contour before the end of the word. At the end,
the model also distinguishes coda type, accent and the duration of the
nucleus. [Taiwan Mandarin](../lang/zhtw/data/counts.rules) makes a further
distinction between ordinary and nuclear syllables in that context.

## Try one decision

Run from the checkout root. The inspector takes the feature names in the
right column of the tables below.

```sh
zig build host -Drule-vm -Doptimize=ReleaseSmall
dir=lang/zhcn/data
dc=zig-out/host/clarus-datac
set -- "$dir/phones.tsv" "$dir/mouth.tsv" "$dir/codes-core.tsv" \
       "$dir/codes.tsv" "$dir/pitch.clm" "$dir/counts.rules"
"$dc" --explain pitch/count-o "$@" tone=3 tone_next=3 syl_from_end=0 \
    coda_cls=5 nuc_dur=50 tone_prev=65534
"$dc" --check "$@"
```

The example selects three targets and diagnostic entry 3. Change
`tone_prev` to 65535 to get two targets and entry 4. The value 65535
marks an absent neighbor. The strict comparison also preserves the
reference result for inputs above 65535 and for negative inputs.

To try an edit, change the final rule above to `when tone=2..3 -> 2`
in a local copy. Run the same check with the copy in place of
`counts.rules`. It reports a difference for both `count-l` and `count-nl`,
including the rule line and a concrete input. A normal build accepts
intentional changes. Restore the original to pass the fidelity check.
Use `zig build -Drule-vm` to hear a change and `zig build check-rules`
to compare all the language programs. The default build uses the
original models.

For a listening test, build before and after the edit. Use a different
file name for each run.

```sh
zig build -Drule-vm -Doptimize=ReleaseSmall
zig-out/tools/clarus-stage --session tests/corpus/zhcn-plain.cls \
    --emit L5=before.tsv -w before.wav
awk '$5 == "F0"' before.tsv
```

In the original session, “你好，世界。” has nine pitch points. The edit
leaves eight. Compare the times and heights as well as the number of
points. The height and time decisions can see the new count.

## Roles and precedence

[The pitch engine](../src/model/pitch.c) chooses a role before it asks
for a count. Primary stress on a word at or above the language's nuclear
accent threshold takes priority over phrase position.

| Heading | Output | Applies to |
|---|---|---|
| `nuclear-final` | `count-nl` | Nuclear syllable ending a phrase |
| `nuclear` | `count-n` | Other nuclear syllable |
| `only` | `count-fl` | Sole non-nuclear syllable in a one-syllable phrase |
| `first` | `count-f` | Non-nuclear first syllable in a longer phrase |
| `final` | `count-l` | Non-nuclear last syllable in a longer phrase |
| `ordinary` | `count-o` | Remaining syllable |

Use only the roles present in that language's model. Fixed counts stay
in the fixed settings where applicable. A missing output starts at zero.
With [`count-from accent`](RULES.md#pitch-settings), successful alignment
of the accent targets can replace the predicted count. The engine puts
the resolved count in `item_count` before choosing heights and
[placing each point in time](PLACEMENT.md).
Adding a target does not supply a new height or timing rule for it.

## Writing rules

- A heading can bind up to four roles to one block. The first matching
  line wins. Conditions on the same line must all hold. The result is a
  whole number from 0 to 8. Zero places no points through this decision.
- `within` shares conditions until the matching `end`. An inner
  `otherwise` finishes just that group. A miss without a local default
  continues after `end`. Finish every role with a default.
- Put named groups and patterns between roles, before use. A `classes`
  list applies to segment classes. A `levels` list applies to accent
  levels. Separate names with commas and no spaces. Prefix a group with
  `$` when using it. Use `!=` to exclude a category or list.
- A `pattern` is a named sequence of rules ending with `end`. Use
  `apply` inside a role, including inside a `within` group. A pattern
  can fall through or finish the surrounding group with a default.
  Patterns cannot invoke other patterns. The compiler expands them
  before the VM runs.

For example, the following illustration gives a point to a weakly
accented syllable with a sonorant onset. Replace the level names with
ones from the language's code table when necessary.

```text
classes sonorants glide,liquid,nasal
levels low weak,unaccented
pattern light-onset
  when onset-class=$sonorants word-accent=$low -> 1
end

ordinary
apply light-onset
otherwise -> 2
```

For a larger example, follow `apply strong-opening` to its definition in
[French](../lang/frfr/data/counts.rules). The inspector identifies the
winning row in source mode. For an already compiled pack, use
`--explain pitch/count-o --pack FILE` with the same feature inputs.
The pack retains rule and diagnostic numbers. File locations belong to
the compiler.

## Conditions

Use `under-` for a strict upper bound and `at-least-` for an inclusive
lower bound. Exact numbers and inclusive ranges also work. For example,
`nucleus-duration=60..79ms` tests 60 through 79 milliseconds, and
`last-height=under-22%` includes 21. Give the unit once, at the end.
Numeric thresholds are 0 through 32767. Exact numbers and range ends go
through 32766 so their exclusive upper bound fits. The special cut
`previous-tone=under-edge` uses 65535. `word-class` also accepts
`content` and `verb` as cut points.

| Quantity | Meaning | Inspector inputs, in order |
|---|---|---|
| `syllable-duration`, `nucleus-duration`, `pre-nucleus` | Total, nucleus and pre-nuclear duration in ms | `syl_dur`, `nuc_dur`, `pre_dur` |
| `target-gap`, `pause-length` | Time from the previous point to syllable start, nominal following pause in ms | `last_dt`, `pause_ms` |
| `last-height`, `last-high` | Most recent height and most recent second point of an ordinary or first syllable in this phrase, in percent of the pitch window | `last_h`, `last_high` |
| `last-class` | Previous role number times four plus its zero-based point rank capped at three | `last_class` |
| `tone`, `previous-tone`, `next-tone` | Syllable tones | `tone`, `tone_prev`, `tone_next` |
| `syllable-size`, `onset-size`, `word-size` | Segments, onset segments, syllables | `nseg`, `onset_n`, `w_nsyl` |
| `syllable-in-word`, `syllable-from-end`, `word-class` | Syllable index from each end, word class code | `syl_in_word`, `syl_from_end`, `w_class` |
| `phrase-index`, `phrase-syllables`, `phrase-words` | Phrase index and totals | `p_index`, `p_nsyl`, `p_nword` |
| `syllable-in-phrase`, `word-in-phrase`, `syllables-left`, `words-left` | Position and remaining distance | `syl_in_phrase`, `w_in_phrase`, `syl_to_end`, `w_to_end` |
| `syllables-to-accent`, `syllables-to-stress` | Distances to upcoming accent and stress | `syl_to_accent`, `syl_to_stress` |
| `accents-so-far`, `accents-left` | Earlier and upcoming accents | `accents_so_far`, `acc_to_come` |

Positions start at zero. The [feature builder](../src/model/feat.c) and
pitch engine normalize positive durations and gaps to speed 50. The
nominal pause is already unscaled. A missing numeric history value can be
negative. Comparisons use the signed input directly. For `last-class`,
roles in numeric order starting at zero are ordinary, first, nuclear,
final, nuclear-final, only and pause.

For coded fields, use names from `codes-core.tsv` and `codes.tsv` or
signed 16-bit integers. The stress, class, position and yes/no fields
below have fixed vocabularies instead.

| Category | Values | Inspector inputs, in order |
|---|---|---|
| `stress`, `previous-stress`, `next-stress` | `none primary secondary mandarin edge` | `stress`, `stress_prev`, `stress_next` |
| `previous-class`, `onset-class`, `coda-class`, `next-class` | `none vowel diphthong glide liquid nasal fricative affricate stop flap glottal syllabic pause edge` | `prev_cls`, `onset_cls`, `coda_cls`, `next_cls` |
| `word-position` | `only first mid last` | `pos_word` |
| `first-word`, `last-word`, `final-phrase`, `same-phrase` | `no yes` | `w_first`, `w_last`, `p_last`, `same_phrase` |
| `word-accent`, `previous-accent`, `next-accent` | Current and adjacent word accent codes | `w_accent`, `accent_prev`, `accent_next` |
| `accent-one-ahead`, `accent-two-ahead`, `accent-three-ahead` | Word accent at the following syllables | `acc_syl1`, `acc_syl2`, `acc_syl3` |
| `word-type`, `word-step`, `word-break` | Word codes | `w_type`, `w_step`, `w_break` |
| `phrase-type`, `break`, `boundary-tone`, `nuclear-tone`, `phrase-tone` | Phrase codes | `p_type`, `p_break`, `p_boundary`, `p_nuclear`, `p_phrase` |

## What was recovered

The 68 variable count programs come from the behavior of the 15 Clarus
`pitch.clm` files at `3e41be0`. Shared decisions were factored by
comparing the outputs on both sides of each measured cut. For example,
[Spain Spanish](../lang/eses/data/counts.rules) and
[US Spanish](../lang/esus/data/counts.rules) use the same final contour
rule. Flat, final and exclamatory nuclear tones take two points. For the
other tones the third point starts at 234 ms in Spain and 228 ms in the
US. [Italian](../lang/itit/data/counts.rules) adds the third point at
170 ms of nucleus duration, with earlier exceptions for coda and tone.

The numeric thresholds describe these models. Many conditions, especially
the French pitch-history exceptions, still lack a general linguistic
explanation. The files retain the measured origin of the data. The new
syntax, compiler and [execution format](FORMATS.md) were developed here.
This work does not establish how the original training measurements
were obtained or what rights apply to them.

The compiler partitions ordered inputs into signed intervals and groups
categorical values by which tests distinguish them. It checks each
reachable region against the reference output and preserves the original
diagnostic number even where neighboring regions give the same count.
The 68 programs at migration covered 12,728 regions and 12,727 diagnostic
entries. The [pitch layouts](LAYOUTS.md) preserve these numbers.
Use `pitch.clm` for comparisons with the original measurements.
