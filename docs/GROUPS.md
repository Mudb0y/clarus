# Editing shared sound groups

Look in a language's `data/groups.rules` for the sound classes that
its duration and acoustic rules share. In [Japanese](../lang/jajp/data/groups.rules)
the following definitions control the [release of a stop](FRICATION.md)
and [how long its bandwidths are held](BANDS.md).

```text
group stops where class=stop
group velars where place=velar
```

`stops` selects `b d g k p t`. `velars` selects `g k`. The compiler
looks up each sound in [phones-features.tsv](../lang/jajp/data/phones-features.tsv).
The rules still test the sound ID. For example, `before=stops` asks
whether the next sound is one of those six. The separate `next-class`
input can be missing or inconsistent with the sound in a diagnostic
query. A test on `before` keeps its meaning even then.

## Find the affected rules

Run the following from the checkout with Python 3.10 or later.

```sh
python3 tools/dev/rule_view.py jajp groups
python3 tools/dev/rule_view.py jajp groups --uses unvoiced-or-pause --limit 5
```

The first command lists the definitions and counts their direct uses.
The second shows examples. These counts describe the source. A test
inside a shared block can influence many answers.

For a concrete example, Japanese `unvoiced-or-pause` selects
`pause S f k p s t`. It occurs in 6,049 tests across five files,
including tests that combine it with other sounds. The silence at a phrase boundary
lacks the `voiced` flag. To see how that distinction matters, first
preview the effect of excluding silence from the set.

```sh
zig build host -Doptimize=ReleaseSmall
python3 tools/dev/rule_view.py jajp nucleus --try-group 'unvoiced-or-pause=!voiced except pause'
python3 tools/dev/rule_view.py jajp nucleus --entry 11142
```

The preview changes 9,716 of 95,143 sample contexts on this track.
Entry 11142 changes from 72 to 81 ms before rate scaling. These
are [reference entry samples](RULES.md#comparing-every-reachable-entry),
so other contexts within an entry can behave differently. The second
query shows the unedited input and its winning source line.

The same change makes 71 nucleus clauses, 18 consonant clauses and
one transition clause unreachable. The preview reports the first
location in each output. The viewer edits a temporary copy
and removes it afterward. A normal build rejects the edit
until the overlapping conditions have been resolved. When only
one passage should change, use a local name and change its tests.

The viewer can preview a group on a single formant too.

```sh
python3 tools/dev/rule_view.py jajp F1 --try-group 'vowels-or-pause=class=vowel'
```

Each result names the time shape followed by the frequencies in Hz.
The reported changes concern the selected track. Compiler warnings
cover all programs in the same stage. Use `--prefix DIR` to choose
another host installation. The compiler permits unreachable selector
clauses only in source evaluation with `--preview`. All other errors
still stop the preview.

## Hear an edit in Korean

The [Korean group](../lang/kokr/data/groups.rules) `rounded` contains
`_o`, `_u` and `w`. The [second formant](../lang/kokr/data/formant-2.rules)
uses this set to check for lip rounding on the following sound.
Try excluding `_o` from this test while leaving its inventory features
intact.

```sh
python3 tools/dev/rule_view.py kokr F2 --try-group 'rounded=rounded except _o'
python3 tools/dev/rule_view.py kokr F2 --entry 54
```

The preview changes 48 of 3,329 sampled entries. At entry 54, with
`Z` before `_o`, the single target at 1,650 Hz becomes a pair at
1,750 Hz. To hear a change, build the original version first.

```sh
zig build install -Dlangs=kokr -Doptimize=ReleaseSmall
zig-out/bin/clarus -L ko-KR -o original.wav '오늘 날씨가 참 좋아요.'
```

In `lang/kokr/data/groups.rules` replace `group rounded where rounded`
with `group rounded where rounded except _o`. Then rebuild.

```sh
zig build install -Dlangs=kokr -Doptimize=ReleaseSmall
zig-out/bin/clarus -L ko-KR -o edited.wav '오늘 날씨가 참 좋아요.'
```

In that sentence, F2 for `S` before `_o` rises from 1,650 to 1,750 Hz
at 1,528 ms with the default voice. The segment timings and events
stay identical. Restore the original group and rebuild after listening.
This is an example of a deliberate sound change, so the reference
comparison will flag it until the original definition is restored.

## Change one of two sounds

The [German F1 program](../lang/dede/data/formant-1.rules) has a
single rule for two following sounds. Inside its enclosing conditions,
a noncoronal before `j` or `z` takes the same pair of targets.

```text
when before=j,z sound!=coronals -> release-high,release-base
```

Run these queries after building the host tools.

```sh
python3 tools/dev/rule_view.py dede F1 --entry 138
python3 tools/dev/rule_view.py dede F1 --entry 140
```

Both queries select that line and give 500 and 300 Hz. To change
the first frequency to 490 Hz only before `j`, replace that line
with the two below, keeping the surrounding `within` blocks.

```text
when before=j sound!=coronals -> 490Hz,release-base
when before=z sound!=coronals -> release-high,release-base
```

Repeat the queries. Entry 138 now gives 490 and 300 Hz. Entry 140
still gives 500 and 300 Hz. Editing the combined line instead affects
both. These were the only two changes among 605 German F1 entry
samples when we tried the combined edit. The samples cover one input
per diagnostic entry. Restore the original line for reference speech.

## Combine classes and sounds

In [French](../lang/frfr/data/groups.rules), two groups distinguish
silence from a glottal stop and an unspecified nasal from other nasals.

```text
group unvoiced-except-glottal where class=stop !voiced or class=fricative !voiced plus pause
group vowels-and-N where class=vowel or class=nasal place=none
```

The first group contains `pause S f k p s t`. The glottal stop `?`
lacks the voiced flag too, but its class is `glottal`. The second group
selects vowels and the nasal `N` with no specified place of articulation.
A [transition rule](../lang/frfr/data/transition.rules) reads

```text
when stress!=primary before=vowels-and-N,pause -> 15ms
```

In its enclosing context, this selects 15 ms before any vowel, `N`
or silence unless the stress is primary. A file can use `vowels-and-N`
elsewhere without also including silence. To see the exact membership
and some of the lines that use the group, ask the compiler through the
viewer. Omitting `--uses` shows all shared groups in that inventory.

```sh
zig build host -Doptimize=ReleaseSmall
python3 tools/dev/rule_view.py frfr groups --members --uses vowels-and-N --limit 3
python3 tools/dev/rule_view.py enus groups --members --uses alveolars-except-L --limit 3
```

## Lengthen the end of “little” before “things”

In [US English](../lang/enus/data/groups.rules), `unvoiced-except-glottal`
includes `T`, the voiceless dental fricative at the start of “things”.
In “Little things mean a lot.” the syllabic `L` at the end of “little”
lasts 100 ms. Its transition accounts for 50 ms. The [consonant
program](../lang/enus/data/consonant.rules) supplies another 50 ms.
The following example changes how that program treats `T` as a neighbor.

First record the original and preview an edit in a temporary pack.

```sh
zig build install -Dlangs=enus -Doptimize=ReleaseSmall
zig-out/bin/clarus -L en-US -o before.wav 'Little things mean a lot.'
python3 tools/dev/rule_view.py enus consonant --try-group 'unvoiced-except-glottal=class=stop !voiced or class=fricative !voiced or class=pause except T'
python3 tools/dev/rule_view.py enus consonant --entry 3087
```

This preview changes eight of 3,128 reachable entry samples, including
a 50 to 71 ms change at entry 3087. The group is also used in the other
two timing files. The nucleus preview changes seven of 5,549 samples.
The transition preview changes none of its 1,111 samples. Individual
samples do not cover every context.

To hear the change, save the original line in `lang/enus/data/groups.rules`
and replace it with this one.

```text
group unvoiced-except-glottal where class=stop !voiced or class=fricative !voiced or class=pause except T
```

```sh
zig build install -Dlangs=enus -Doptimize=ReleaseSmall
zig-out/bin/clarus -L en-US -o after.wav 'Little things mean a lot.'
```

In the second recording `L` begins at 172 ms as before, lasts 121 ms
and delays the start of `T` from 272 to 293 ms. The other segment lengths
stay the same. Restore the original line and rebuild after listening.

## Define a group

Start the file with the [standard header](FORMATS.md) using
`#: kind groups`. Each declaration takes one line.

```text
group NAME where TESTS [or TESTS ...] [plus SOUND ...]
group NAME where TESTS [or TESTS ...] [except SOUND ...]
```

- Each `TESTS` is one or more space-separated features. All must
  match the same sound. Each attribute can occur once per alternative. Use
  `class=`, `place=`, `height=1` through `height=5` or `back=` with
  the spellings in `phones-features.tsv`. Classes describe manner.
  The height scale runs from close to open.
- Boolean features are `voiced`, `rounded`, `nasalised`, `long`,
  `rhotic`, `reduced`, `lateral` and `sibilant`. Prefix a flag with
  `!` to select its absence. For example, `class=stop !voiced`
  excludes silence while selecting voiceless stops.
- `or` combines the matches from all alternatives. A sound that
  matches more than one alternative enters the group once.
- `plus` adds listed inventory sounds. `except` removes them.
  Apply the operation once to the combined result.
  Each must change membership. Use `pause` for silence. The group
  must be nonempty and its name must be unique within the language's
  shared definitions. `edge`, `notyet` and `unlisted` are outside
  the inventory.
- Use names and individual sounds in `sound`, `after`, `before`,
  `two-back`, `two-ahead` or `three-ahead`. Separate alternatives with
  commas and no spaces. List each sound once after expanding the groups.
  For example, `before=vowels,a` fails when `a` is already a vowel.
  The operators `=` and `!=` test the entire list and its complement.
  Negation includes IDs outside the inventory unless excluded by the
  [special values](ADJUSTMENTS.md) in the list.
- A [local sound list](ADJUSTMENTS.md) in a rule file takes precedence.
  US English [voice adjustments](../lang/enus/data/targets.rules)
  use a narrower list of vowels that excludes `X` and `x`.
  Use an explicit local list for a file-specific exception. Pitch and
  segment programs have separate vocabularies.

When compiling an individual duration or acoustic file with
`clarus-datac`, include `phones.tsv`, `phones-features.tsv` and
`groups.rules` for its language alongside its other inputs.
[The standalone timing example](LAYOUTS.md) shows a full command.
The regular `zig build` supplies these files automatically.
Run `zig build check-rules` to compare an edit with the
original measurements.

## Evidence for these definitions

The shared predicates were written from the local feature inventories
and checked against the exact sets in Clarus at `b8bbd10`. A list
containing `unlisted` and `edge` can identify the complement of an
inventory group. Reversing the membership operator preserves these
two special cases as well as all signed out-of-range values. A shared
definition was used only when it gave the exact set for that language.

At migration 448 shared definitions replaced 2,498 local declarations,
49,911 inline lists and 7,321 complement lists in 236 files. The
compiled timing, pitch, acoustic and segment sections in all 15
languages were byte-identical to their predecessors.

The next pass used Clarus at `446fc30` and the same feature inventories.
It added 90 shared definitions and rewrote 35,964 tests in 223 files.
Of these, 14,744 use one group and 21,220 combine groups or include
individual sounds. We checked membership at every inventory ID, the
edge and the remaining unlisted values, including the 2,286 tests that
changed polarity. All program sections again stayed byte-identical.
The new controls intentionally let a group edit reach additional
contexts. Always check uses and preview the edit.

The sound lists above also use a simplification of the local rules
at `a2cb808`. Within one uninterrupted run of identical answers, we
combined alternatives that differed on just one sound input. All
other conditions had to agree. For example, `before=j` and `before=z`
become `before=j,z`. We kept named groups out of the union because
their membership is editable. Combining two exclusions keeps only
the sounds excluded by both. We checked the resulting tests on the
listed sounds and on values outside both lists.

Across the 15 languages this removed 174 repeated duration alternatives
and 2,009 acoustic alternatives. The [layouts](LAYOUTS.md) still
distinguish the original entries. The spelling of the combined rules
is new. The measured answers and the uncertainty about their earlier
provenance are unchanged.

An exact match on today's inventory does not establish how the original data was
trained or how a new sound should behave. Review membership and test
new sounds when expanding an inventory.
