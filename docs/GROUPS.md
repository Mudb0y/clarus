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
`pause S f k p s t`. It occurs in 5,735 tests across the transition,
consonant and nucleus programs. The silence at a phrase boundary
lacks the `voiced` flag. To see how that distinction matters, first
preview the effect of excluding silence from the set.

```sh
zig build host -Drule-vm -Doptimize=ReleaseSmall
python3 tools/dev/rule_view.py jajp nucleus --try-group 'unvoiced-or-pause=!voiced except pause'
python3 tools/dev/rule_view.py jajp nucleus --entry 11142
```

The preview changes 9,631 of 95,143 sample contexts on this track.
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
zig build install -Drule-vm -Dlangs=kokr -Doptimize=ReleaseSmall
zig-out/bin/clarus -L ko-KR -o original.wav '오늘 날씨가 참 좋아요.'
```

In `lang/kokr/data/groups.rules` replace `group rounded where rounded`
with `group rounded where rounded except _o`. Then rebuild.

```sh
zig build install -Drule-vm -Dlangs=kokr -Doptimize=ReleaseSmall
zig-out/bin/clarus -L ko-KR -o edited.wav '오늘 날씨가 참 좋아요.'
```

In that sentence, F2 for `S` before `_o` rises from 1,650 to 1,750 Hz
at 1,528 ms with the default voice. The segment timings and events
stay identical. Restore the original group and rebuild after listening.
This is an example of a deliberate sound change, so the reference
comparison will flag it until the original definition is restored.

## Define a group

Start the file with the [standard header](FORMATS.md) using
`#: kind groups`. Each declaration takes one line.

```text
group NAME where FEATURE [FEATURE ...] [plus SOUND ...]
group NAME where FEATURE [FEATURE ...] [except SOUND ...]
```

- Match every feature. Each attribute can occur once. Use
  `class=`, `place=`, `height=1` through `height=5` or `back=` with
  the spellings in `phones-features.tsv`. Classes describe manner.
  The height scale runs from close to open.
- Boolean features are `voiced`, `rounded`, `nasalised`, `long`,
  `rhotic`, `reduced`, `lateral` and `sibilant`. Prefix a flag with
  `!` to select its absence. For example, `class=stop !voiced`
  excludes silence while selecting voiceless stops.
- `plus` adds listed inventory sounds. `except` removes them.
  Each must change membership. Use `pause` for silence. The group
  must be nonempty and its name must be unique within the language's
  shared definitions. `edge`, `notyet` and `unlisted` are outside
  the inventory.
- Use the name as the whole right side of `sound`, `after`, `before`,
  `two-back`, `two-ahead` or `three-ahead`. The operators `=` and `!=`
  test membership and its complement. Negation includes IDs outside
  the inventory.
- A [local sound list](ADJUSTMENTS.md) in a rule file takes precedence.
  US English [voice adjustments](../lang/enus/data/targets.rules)
  use a narrower list of vowels that excludes `X` and `x`.
  Use an explicit local list for a file-specific exception. Pitch and
  segment programs have separate vocabularies.

When compiling an individual duration or acoustic file with
`clarus-datac`, include `phones.tsv`, `phones-features.tsv` and
`groups.rules` for its language alongside its other inputs.
[The standalone timing example](LAYOUTS.md) shows a full command.
The regular `zig build -Drule-vm` supplies these files automatically.
Run `zig build check-rules -Drule-vm` to compare an edit with the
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
languages were byte-identical to their predecessors. An exact match
on today's inventory does not establish how the original data was
trained or how a new sound should behave. Review membership and test
new sounds when expanding an inventory.
