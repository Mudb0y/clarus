# Editing sound lengths

Choose the language's `data` directory. Each file
defines a duration before speaking rate, minimum lengths and neighboring
segments affect the final timing.

| File | Program | Inspector output | What it controls |
|---|---|---|---|
| [transition.rules](../lang/kokr/data/transition.rules) | `transition` | `timing/lead` | Transition into a segment |
| [consonant.rules](../lang/kokr/data/consonant.rules) | `consonant` | `timing/span` | Consonant span |
| [nucleus.rules](../lang/kokr/data/nucleus.rules) | `nucleus` | `timing/nucleus` | Syllable nucleus |

For the decision to split a transition, consonant releases, minimum
lengths or vowel reductions, see [timing.rules](RULES.md#duration-settings).
For silence see [pause rules](PAUSES.md).

## Finding a rule by ear

Start with a short phrase in the language you want to edit. Run these
commands from the checkout with Python 3.10 or later.

```sh
zig build -Doptimize=ReleaseSmall
python3 tools/dev/rule_view.py kokr segments --text '통신합니다.' --wav korean.wav
```

Listen to `korean.wav` and locate the sound in the table. The first
four rows are shown here.

```text
  seg  sound    start_ms  dur_ms lead_ms  duration   transition
    0  th             0      20       0  consonant  -
    1  _o            20     101      45  nucleus    yes
    2  ng           121      89      30  consonant  yes
    3  S            210      97      20  consonant  yes
```

The `S` starts at 210 ms. Its total duration of 97 ms includes 20 ms of
transition. Use `--segment 3` to inspect each part or look up a formant
at the same sound. Keep the text, including punctuation, unchanged.

```sh
python3 tools/dev/rule_view.py kokr consonant --text '통신합니다.' --segment 3
python3 tools/dev/rule_view.py kokr transition --text '통신합니다.' --segment 3
python3 tools/dev/rule_view.py kokr F2 --text '통신합니다.' --segment 3
```

The first command leads to the [77 ms rule](#timing-a-korean-consonant-after-ng),
the second to the 20 ms transition and the third to the 1750 and 1850 Hz
levels and their release timing. A `>` marks each selected line. Use the
duration column to choose `consonant` or `nucleus`. Only the first vowel
or diphthong in a syllable takes the nucleus rule. A dash in the last
column means there was no ordinary transition query for this sound.
Silence has its own [pause rules](PAUSES.md).

The inspector uses the installed `clarus-stage` to render the phrase
and collect the inputs. It uses `clarus-datac` to evaluate the current
source with those inputs. **Rebuild after editing** so the recording,
inputs and source agree. Use `--prefix` on each command if the build
is outside `zig-out`. The optional `--wav` writes a new file and refuses
to overwrite an existing one.

If you see `# Stretch` headings, the start times below each heading
count from the start of that stretch. Segment numbers continue across
stretches.

Use plain text without inline commands. The session uses the default
voice and the language's native text encoding. A character outside
that encoding causes an error. The viewer keeps the last transition
estimate when the engine revisits a sound. Acoustic tracks use the
later input paired with the sound's time anchors. The selected rule
gives the model result before scheduling and voice adjustments.
For a `.voice` track, the query shows the code for this input even
when the voice uses a shared adjustment. The [default Polish voice](polish.md)
also runs a US English model. The viewer shows its Polish inputs only.

For pitch, [list the targets in the same phrase](HEIGHTS.md#finding-pitch-points-in-a-recording)
and select one with `--point`. A single syllable can have several targets.

## Lengthening a Korean transition

In the [Korean transition program](../lang/kokr/data/transition.rules),
the line `length sound-_a 40ms` sets a shared length for several contexts
of `_a`. One of those contexts uses `sound-_a-4ms`. Set the shared length
to `42ms` to change this result from 36 to 38 ms and shift the other
references by the same amount. To change only this case, replace the
expression on the matching line with a literal such as `38ms`.

Run the following in Bash from the checkout. The result gives the
matching line, the duration and a diagnostic entry number.

```bash
zig build host -Doptimize=ReleaseSmall
dc=zig-out/host/clarus-datac
ko=(lang/kokr/data/{phones.tsv,phones-features.tsv,groups.rules,mouth.tsv,codes-core.tsv,codes.tsv,timing.rules,transition.rules,consonant.rules,nucleus.rules})
"$dc" --explain timing/lead snd=8 onset=1 "${ko[@]}" lang/kokr/data/timing.layout
# This optional comparison needs the reference.
"$dc" --check "${ko[@]}" lang/kokr/data/timing.layout tests/expected/kokr/timing.expected
```

The unedited result is 360 ticks, or 36.0 ms, at entry 192 of 620.
After the edit it is 380 ticks at the same entry. `--check` reports a
difference against the reference after an intentional edit. Rebuild
with `zig build` to hear it. The raw duration difference can
change during subsequent scheduling in [dur.c](../src/model/dur.c).

For an audible example, try a larger change from 40 to 80 ms. In
`하나 둘 셋 넷.` at the default voice settings, the first `_a`
transition goes from 36 to 76 ms. In `안녕하세요.` the same
edit leaves the waveform unchanged. Restore the 40 ms setting
to return to the reference speech.

## Timing a Korean consonant after ng

In [consonant.rules](../lang/kokr/data/consonant.rules), the following
lines are part of a longer, ordered program.

```text
within after=nasals,_A,_e,_i
  within after=n,ng
    when after=ng sound=voiceless-obstruents -> 77ms
    within after=n
      when sound=coronals -> 47ms
      when sound=voiceless-obstruents -> 107ms
    end
    otherwise -> 42ms
  end
```

Here `after` tests the previous sound. The outer rule admits several
sounds, then the inner rule restricts that choice to `n` and `ng`.
A former test for `g,k,kh,kk,ng` can only select `ng` here. The other
branch handles `n`, with the coronal rule taking priority. Earlier
conditions outside this excerpt still matter.

```sh
zig build -Dlangs=kokr -Doptimize=ReleaseSmall
python3 tools/dev/rule_view.py kokr consonant --entry 1271
zig-out/bin/clarus -L ko-KR -o original.wav '통신합니다.'
```

Entry 1271 selects `S` after `ng` with 770 ticks of consonant span.
To hear a change, edit the 77 ms result on the `after=ng` line to
`107ms`. Rebuild and repeat the query. The entry stays 1271 and the
span becomes 1070 ticks. In this phrase the `S` starts at 210 ms.
Its transition still lasts 20 ms, so the complete sound grows from
97 to 127 ms. The same edit leaves `안녕하세요.` unchanged.
Restore `77ms` and rebuild to reproduce the original timing.

## Finding and previewing an edit

The [source viewer](../tools/dev/rule_view.py) works with Python 3.10
or later. Use `--uses` to find all the lines that mention a length.
For a particular input, the compiler first selects the matching rule.
The viewer then shows its surrounding conditions, group definitions
and named lengths. An earlier alternative can take priority even
when the displayed conditions hold.

```sh
python3 tools/dev/rule_view.py kokr transition --uses sound-_a --limit 30
python3 tools/dev/rule_view.py kokr transition snd=8 onset=1
python3 tools/dev/rule_view.py kokr transition --entry 192
python3 tools/dev/rule_view.py kokr transition --try sound-_a=42ms
```

The first command finds 20 source lines. The last one compiles both
versions in memory, leaving the checkout alone. It evaluates one input
per reachable reference entry and checks that the diagnostic numbers
stay the same. In the example, 28 of 620 inputs change. Seven move
from 36 to 38 ms. A reference entry can cover several contexts, so the
preview is a sample. Use `check-rules` to compare whole regions.
`--prefix` selects a host build outside `zig-out`.

## Adjusting a vowel in a short word

The [Spanish nucleus program](../lang/eses/data/nucleus.rules) has
this shared answer for entries 11577 and 11578.

```text
otherwise -> 99ms +6ms if word-size=under-6
```

In this part of the program, a preceding choice has already handled
words shorter than five syllables. A five-syllable word gets 105 ms.
A word with six or more syllables gets 99 ms. Try both inputs and
preview a change to each part of the answer.

```sh
python3 tools/dev/rule_view.py eses nucleus --scope entry:11577
python3 tools/dev/rule_view.py eses nucleus --entry 11577
python3 tools/dev/rule_view.py eses nucleus --entry 11578
python3 tools/dev/rule_view.py eses nucleus --try entry:11577=95ms
python3 tools/dev/rule_view.py eses nucleus --try entry:11577=+4ms
```

| Edit | Five syllables, entry 11577 | Six syllables, entry 11578 |
|---|---:|---:|
| Original | 105 ms | 99 ms |
| Base set to 95 ms | 101 ms | 95 ms |
| Adjustment set to +4 ms | 103 ms | 99 ms |

Use an unsigned value to preview a literal base. Give a sign to
change the conditional adjustment. For a base that refers to a named
length, use `--try NAME=NUMBERms` to change the declaration.
`--scope` accepts a name, an answer line or `entry:NUMBER`. It reports the possible
sounds and stresses and counts partial entries as explained in the
[coverage guide](ADJUSTMENTS.md). To follow a rule as the file changes,
use `entry:NUMBER` in place of a line number. The viewer finds the
line selected by the same input as `--entry NUMBER`. Other inputs for
the same entry may select a different line. The preview changes the
whole selected line, including the other entries that use it.

To hear another example, synthesize “Es informático de profesión.”
with the default Spanish voice. The stressed vowel in `informático`
is segment 8.

```sh
zig build -Dlangs=eses -Doptimize=ReleaseSmall
python3 tools/dev/rule_view.py eses nucleus --text 'Es informático de profesión.' --segment 8
python3 tools/dev/rule_view.py eses nucleus --try entry:11092=+45ms
```

The winning line for entry 11092 is
`when two-ahead=vowels-or-pause -> long-a-1ms +5ms if word-size=under-6`.
The shared length is 82 ms. Subtracting 1 ms gives the base, and the
five-syllable word qualifies for 5 ms more. The raw timing result is
86 ms. After scheduling, the vowel starts at 541 ms and lasts 56 ms.
Changing only `+5ms` to `+45ms` on this line and rebuilding makes it
last 96 ms. The other 24 segments retain their durations. Restore
`+5ms` and rebuild to reproduce the original speech.

## Sharing a timing adjustment

The [Japanese vowel program](../lang/jajp/data/nucleus.rules) has
several pairs of lengths that differ by the same proportion. For
example, the following answer applies in one context for `e`
between `r` and `a`.

```text
adjustment unstressed *5/6 if stress=none

within before=a
  # Earlier exceptions omitted here.
  otherwise -> 170ms with unstressed
end
```

Declare the adjustment at the start of the program. The answer
uses 170 ms as its base. With no stress, multiply by five and divide
by six to get 142 ms after rounding. The same adjustment takes a
182 ms base to 152 ms elsewhere. Only answers that explicitly use
`with unstressed` share this behaviour.

```sh
python3 tools/dev/rule_view.py jajp nucleus --uses unstressed
python3 tools/dev/rule_view.py jajp nucleus --scope unstressed
python3 tools/dev/rule_view.py jajp nucleus --entry 33503
python3 tools/dev/rule_view.py jajp nucleus --try 'unstressed=*4/5'
```

The 30 uses cover 60 diagnostic entries. The preview changes 30
of 95,143 samples. Entry 33503 goes from 142 to 136 ms. The
stressed length stays at 170 ms. To vary just the base on that
answer, try `--try entry:33503=180ms`.

We compared adjacent duration choices with a single extra test at
`eb2792f`. Of 69 Japanese pairs testing `stress=none` with literal
lengths, 30 agreed with this ratio across ten different bases.
The other pairs keep their own values. This is a local expression
of those measurements. The ratio need not hold for other vowels
or even for the same vowel in a different context.

An adjustment can also specify a fixed amount. In [Brazilian
Portuguese transitions](../lang/ptbr/data/transition.rules),
`adjustment trim-fricative -5ms if sound=fricatives` shortens six
selected answers by the same amount. The [Finnish vowel
program](../lang/fifi/data/nucleus.rules) adds 7 ms to eleven
answers outside the first word. Across seven languages, 183
answers use 18 shared adjustments. The compiler expands them
before comparing the duration rules with the diagnostic layouts.

## Writing a program

Keep the measured source header. Use [shared sound groups](GROUPS.md)
or declare local lists before the program. Declare lengths just after its name. For example, this is a
complete replacement body for a Korean nucleus program.

```text
group open _a _A

nucleus
length short-open 72.5ms
length long-open 128ms

within sound=open
  when before=pause -> by-head(long-open+1ms,long-open)
  otherwise -> short-open-2.5ms
end
otherwise -> 80ms
```

- Evaluate in file order. The first matching result wins. Every test
  on a line must hold. A `within` block adds tests to all enclosed
  lines. Its `otherwise` is local. Finish with a global `otherwise`.
- `sound` is the current segment. `after=k` means the previous sound
  was `k`. `before=k` tests the next sound. A comma list accepts
  any member, including sounds from [groups](GROUPS.md#combine-classes-and-sounds).
  For example, `before=vowels,pause` accepts any vowel or silence.
  `!=` excludes the list.
  `pause` denotes a silence and `edge` denotes a missing neighbor.
  See [transition conditions](RULES.md#transition-decisions) for
  additional vocabulary. Transition decisions use local features,
  whereas consonants and nuclei use the duration feature set.
- `two-back` and `two-ahead` count segments. For consonants and
  nuclei, `stress-two-back` and `stress-two-ahead` count syllables.
  `previous-accent` reads the word accent of the preceding segment,
  even when that segment belongs to the current word. Use
  `previous-accent=edge` for the missing value.
- `previous-tone`, `tone` and `next-tone` refer to adjacent and
  current syllables. Numeric ranges include both ends. For example,
  `tone=2..3` covers 2 and 3. `previous-tone=under-65535` excludes
  the missing syllable sentinel. The [feature builder](../src/model/feat.c)
  supplies these values.
- Write the exact count when only one value is possible. Inside
  `within word-size=under-5`, the test `word-size=4` reuses the
  upper bound and adds just the lower bound. This also works for
  intervals on an adjustment. A repeated condition with no new
  bound is an error.
- A literal is an unsigned number of milliseconds with an optional
  single decimal digit. The compiler requires an exact number of
  ticks. Finnish, Brazilian Portuguese, Korean and both Chinese
  language packs use ten ticks per ms. The others use one. The
  resolution comes from `units-per-ms` in `timing.rules`.
- A named length is positive. Names begin with a lowercase ASCII
  letter, followed by letters or characters from `-_@~:`. A name
  can have a single signed offset in ms. The final result must fit
  in 0 through 2,147,483,647 ticks. Offsets are resolved at build time.
- Write `BASE +Nms if TEST` or `BASE -Nms if TEST` for one contextual
  adjustment. Leave spaces around the signed amount. The base can be
  a literal or a named length with its own offset. A match changes
  that base by the signed amount. A miss returns the base immediately.
  Put conditions shared by both cases before the arrow or in a
  surrounding `within` block. Use the same tests as in `when`, including
  sound groups, exclusions and ranges. Both values must fit exactly
  in the allowed ticks. Use separate rules for independent values.
- Write `BASE *NUM/DEN if TEST` to scale a duration. Both terms are
  positive decimal integers up to 2,147,483,647. Start with the
  base in ticks including any named offset. Round the result once
  to the nearest tick, rounding halves up.
- To reuse an adjustment, declare `adjustment NAME AMOUNT if TEST`
  alongside the lengths and write `BASE with NAME` in each answer.
  The amount can be a signed offset or a ratio. Use lowercase letters
  and hyphens, beginning with a letter. Names must be distinct from
  lengths. A named adjustment and its inline form produce the same
  two choices.
- `by-head(small,large)` chooses the first expression for a head size
  below 65 and the second for 65 or above. Either argument can be a
  literal, name or name with offset. Keep the arguments together
  without spaces. The compiler emits an ordinary test and fallback.
  The two measured lengths can differ in either direction.

## How the shared lengths were chosen

All 45 programs use the existing Clarus measurements in the corresponding
`timing.clm` at `3e41be0`. The source headers describe that input. The
groupings, controls and spelling of the rules were developed here.
This identifies the input to this work. The earlier origin of the
measurements remains unverified.

For each result, the compiler's comparison partitions identify every
reference entry it can select. A shared sound length was introduced
only where all those entries restrict the current sound to the same
inventory symbol. Repeated lengths within 5 ms of a representative
value share a name and keep their exact offsets. Where several groups
exist for one sound, `short`, `middle` and `long` sort their reference
lengths. These names do not assert phonemic vowel length or stress.
They affect only the expressions that mention them. Check the contexts
again if changing the surrounding conditions.

The contextual sound tests were simplified from the local Clarus
programs at `eda52f6`. Intersect explicit sound lists with the
restrictions enclosing them. In a duration program a preceding
unconditional result for one set also excludes that set from subsequent
rules in the same scope. The Korean example above uses only the enclosing
restriction. Keep shared groups symbolic so editing a group still changes
its callers. A shorter test is equivalent inside its original context.
Recheck its meaning when moving it outside that context. This method
also applies to the [acoustic programs](ADJUSTMENTS.md).

The head-size boundary occurs throughout the duration data. Directly
adjacent alternatives with identical other conditions yield 602
`by-head` expressions. This is a separate answer form. It cannot
take a conditional adjustment.

We identified 9,984 pairs in the local Clarus programs at `0cb93f6`
where the first answer adds one test to the next answer's conditions.
The second value supplies the base. Subtracting it from the first
value gives the exact adjustment. Both branches retain the original
priority and diagnostic numbers. This covers 6,084 nucleus, 1,311
consonant and 2,589 transition pairs. We linked 2,678 pairs that
already used the same named length, 702 further literal pairs with
a word-size threshold and 6,604 other literal pairs within 5 ms.
The 5 ms limit is an authoring choice. The compiler imposes no such
limit on edits.

Of the 820 pairs testing whether the word has fewer than a specified
number of syllables, 475 of 506 nucleus pairs and 89 of 95 consonant
pairs lengthen the sound in a shorter word. Of 219 transition pairs,
138 lengthen it and 81 shorten it. We kept each local amount and sign.
These counts describe the selected answers. Frequencies in actual
speech depend on the input.
The measured timings do not establish a universal ratio.
Many exceptions remain. The VM build takes diagnostic numbering
from [timing layouts](LAYOUTS.md). Use `zig build check-rules` to compare
the definitions and audit the resulting packs.
