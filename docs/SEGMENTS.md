# Editing a phoneme in context

The files below specify the sounds contributed by one phoneme at a time.
Each file starts with [default spellings and groups](RULES.md#write-a-program).
The `contexts` line introduces the exceptions. Every symbol is local to
the language's `phones.tsv`. An uppercase letter can be a different
phoneme, a different sound or both.

## From speech to the source

Build the default engine and its developer tools. Ask for the input
phones and the sounds they produced in one rendition.

```sh
zig build -Doptimize=ReleaseSmall
python3 tools/dev/rule_view.py enus phones --text 'A bottle of water.' --wav water.wav
python3 tools/dev/rule_view.py enus phones --text 'A bottle of water.' --segment 3 --try-action 'from d'
```

The first column numbers the input phones from zero. The segment
column uses the same sound numbers as `rule_view.py enus segments`.
Times restart at each stretch. You can select either `--phone N`
or `--segment N`. Pauses have no input phone.

The flaps in “bottle” and “water” are phones 3 and 9. Both read
`F=t`. The sound is `F` and its recorded source is `t`. The preview
changes both sources to `d` while retaining `F`. We rebuilt a copy
with the winning `when phone F -> from t` changed to `from d` in
[US English](../lang/enus/data/realise.rules). In this sentence
only the segment plan changed. The point, frame, event and audio
files matched byte for byte.

Some phones contribute no segment of their own. In this Japanese
example, phone 5 is silent. The following `a` has an aspirated onset
and produces segment 5.

```sh
python3 tools/dev/rule_view.py jajp phones --text '今日は晴れです。' --phone 5 --try-action plain
python3 tools/dev/rule_view.py jajp phones --text '今日は晴れです。' --segment 5
```

An action changes the result of a context test. A spelling changes
the sounds available to every rule that uses that phone's base.
For a split sound, selecting either segment leads to the same phone.
Here segment 6 is the second half of phone 4, `j`. The preview
replaces `_j _X` with `_X` on both occurrences.

```sh
python3 tools/dev/rule_view.py zhcn phones --text '你好，今天北京的天气很好。' --segment 6 --try-spelling _X
```

* `--try-action` accepts the whole answer, including `plain`, `mute`,
  `from t` or `emit m=n`. An implicit plain spelling has no action
  line to change.
* `--try-spelling` accepts one or two sound names or `silent`. It
  retains the source marks of a `trace` spelling. For a shared `copy`
  or `prefix` declaration, it separates just the selected phoneme.
* The viewer checks the recorded sounds, sources and onsets against
  the segment plan. For an inspected phone it also requires the
  compiler to reproduce the recorded clause or instruction and the
  complete answer, including link flags. Rebuild after source edits.
* Previews recompile a temporary copy and show the affected phone
  decisions in the supplied text. Timing and later synthesis can
  also change. `--wav` always records the installed voice. In Polish
  the trace describes the Polish side of the blended voice.

## A first edit

In [Spanish for the United States](../lang/esus/data/realise.rules),
`n` before `b` sounds like `m`. It keeps `n` as its source. At a pause
the same input yields `ng`. The group is declared before `contexts`.

```text
group labial-context p b f m v

contexts

on n
  when after pause -> emit ng
  when next k,g,j,edge -> emit ng
  when next $labial-context -> emit m=n
  otherwise plain
end
```

From the checkout root, build the compiler and try both contexts.

```sh
zig build host -Doptimize=ReleaseSmall
dir=lang/esus/data
zig-out/host/clarus-datac -o /tmp/esus.pack \
  "$dir/phones.tsv" "$dir/mouth.tsv" "$dir/realise.rules"
zig-out/host/clarus-datac --explain segments/seg --pack /tmp/esus.pack phone=n next=b
zig-out/host/clarus-datac --explain segments/seg --pack /tmp/esus.pack phone=n next=b after=pause
```

Remove `b` from `labial-context`, recompile the pack and repeat the two
queries. The first now emits `n`, while the pause still selects `ng`.
Restore `b` for the reference pronunciation. The final `record` line gives
a segment count and one triple per sound. Each triple contains the sound
number, the source phoneme number and the onset and link flags.

Try this edit in speech. The three instances of `un` change from
`m=n` to `n` when the context action changes to `plain`. With the
second command, all four `n` inputs keep their original results.
Their winning actions specify the output explicitly.

```sh
python3 tools/dev/rule_view.py esus phones --text 'Un barco, un barco. En casa un vaso.' --phone 1 --try-action plain
python3 tools/dev/rule_view.py esus phones --text 'Un barco, un barco. En casa un vaso.' --phone 1 --try-spelling m
```

## Linking the following consonant

The two French programs share a pattern. At a word join, a vowel
can append a linked consonant whose sound has the same name as
the next input phone. Try both [Canadian French](../lang/frca/data/realise.rules)
and [French from France](../lang/frfr/data/realise.rules).

```sh
python3 tools/dev/rule_view.py frca phones --text 'Un homme arrive avec une bonne idée.' --phone 2 --try-action 'link m'
python3 tools/dev/rule_view.py frfr phones --text 'Un homme arrive avec une bonne idée.' --phone 15 --try-action 'link m'
```

Both vowels select the same line in the `on c` block of their language.

```text
when next m,r,n -> link-next
```

| Input | Original result | With `link m` |
|---|---|---|
| Phone 2 in homme | `c m/linked` | `c m/linked` |
| Phone 15 in bonne | `c n/linked` | `c m/linked` |

We tested the shared `link m` edit in separate builds of both voices.
Of the input phone decisions in each sentence, only phone 15 gave a
different sound record. The edit also changed later stages, including
the event and audio files.

The displayed sound `c` is a local sound symbol. The next input is
still processed by its own rule. To give just `n` a special result,
split the line in place. Keep `m,r` together and follow them with
`when next n -> link m`. Earlier conditions and the word join
still limit both answers.

Use `link-next` only in a `when` with a positive `next` test. List
distinct phonemes with matching sound names. The compiler expands
the list in order, copying all other tests into each alternative.
An edge, negation or group does not supply a literal spelling here.
Use `link SOUND` for a fixed sound, including an exception to the
following consonant's spelling.

## Writing a block

Use `on` followed by one or more individual input phonemes. Each may
appear in only one such heading. Phones omitted from all headings use
their ordinary spelling. Finish every block with `otherwise ACTION`
and `end`. The first matching action returns immediately.

```text
on i~ e~ a~ o~ u~ L
  when next $nasal-coda -> add M
  when phone a~ next L -> add M
  when after pause phone i~,e~,a~,o~ -> add M
  otherwise plain
end
```

This [Brazilian Portuguese](../lang/ptbr/data/realise.rules) block shares
the nasal ending across six inputs. The second line of conditions
isolates the extra `M` before `L` to `a~`. A pause independently adds it
to four vowels. An input matching more than one condition gets one `M`.

* Put one or more field and value pairs after `when`. All must match.
  A field may occur once on a line. Separate alternatives with commas
  without spaces. A leading `!` excludes the entire list or named group.
* Use `within` with the same conditions to share them across lines.
  End the block with `end`. An inner `otherwise` is optional. When
  nothing inside returns, execution continues after that block.
* Use `$name` for a phoneme group, including in comma lists.
  Group membership is a property of the original input. Suppression
  and insertion do not change what neighbouring rules see.
* Counts start at zero for `phone-index` and normally at one for
  `syllable-size`. Write `under-4` for values below four or `!under-4`
  for four and above. Thresholds range from 1 to 63.
* Lines beginning with `#` are comments. The limit is 80 words per line.

| Field | Values | Inspector default |
|---|---|---|
| `phone` | Input phoneme | Required |
| `previous`, `next`, `two-back`, `two-ahead`, `three-ahead` | Input phoneme or `edge` | `edge` |
| `boundary`, `after` | Join before or after this phone, one of `none syllable word phrase pause edge` | `none` |
| `previous-class`, `next-class` | `none vowel diphthong glide liquid nasal fricative affricate stop flap glottal syllabic pause edge` | `edge` |
| `stress` | `none primary secondary mandarin` | `none` |
| `previous-stress`, `next-stress` | Adjacent syllable's stress or `edge` | `edge` |
| `in-syllable`, `in-word`, `in-phrase` | Position of this phone, one of `only first mid last` | `only` |
| `syllable-size`, `phone-index` | A threshold in a rule, a nonnegative integer for inspection | 1 and 0 respectively |

Inspection treats the fields independently. For a particular utterance,
supply every relevant field, including the class of a named neighbour.

| Action | Effect |
|---|---|
| `plain`, `aspirate`, `glottal`, `double-h` | Use the spelling with the indicated onset on the first sound. |
| `mute` | Emit nothing. |
| `from L` | Change the source of the first sound to `L`. |
| `add M` | Append an ordinary `M` after the spelling. |
| `link z` | Append a linked `z`. |
| `link-next` | Append the sound named by the matched `next` phone. |
| `linked` | Mark the first sound of the spelling as linked. |
| `emit S=inserted U/aspirate` | Replace the spelling with an inserted `S` followed by an aspirated `U`. |
| `emit eu t/linked s/linked` | Emit three sounds with the last two linked. |

An explicit `emit` accepts one to three sounds. Each sound can have an
optional `=PHONEME` or `=inserted` source followed by an optional
`/plain`, `/aspirate`, `/glottal`, `/double-h` or `/linked` flag. The
defaults are no source and a plain onset. A linked sound keeps its
connection to the source word when carried into another syllable.
For example, the following Canadian French context produces the last
record in the table.

```sh
dir=lang/frca/data
zig-out/host/clarus-datac --explain segments/seg \
  "$dir/phones.tsv" "$dir/mouth.tsv" "$dir/realise.rules" \
  phone=eu previous=v next=t three-ahead=I
```

When you supply source files, follow the locations in the output.
`spelling` points to the inventory mapping for `eu`. Here `within` points
to `within next t` and `action` points to the line that emits
`eu t/linked s/linked`. The inspector lists enclosing conditions from
outermost to innermost. A phone with no context program uses its base
spelling at instruction zero and has no action line.

The compiler holds these locations in memory while inspecting the
sources. With `--pack` the inspector prints the instruction and resulting
sounds and record. The pack carries no file paths or line numbers.

## Checking a change

```sh
dir=lang/ptbr/data
zig-out/host/clarus-datac --check "$dir/phones.tsv" "$dir/mouth.tsv" \
  "$dir/realise.rules" "$dir/realise.clm"
zig build check-rules
```

The first command compares one program with its reference. The second
checks all language programs. For synthesis use `zig build`.
It only needs the segment rules and inventories for this stage. The
reference model is required for comparison. An intentional edit can
build successfully and still produce a counterexample under `--check`.

The compiler starts with all valid input values on each independent
axis. It fixes the current phoneme, then intersects those sets with
the tests of the reference. At each reachable answer it splits the
remaining sets wherever a compiled guard can take both paths. In each
resulting region the spelling, action and reference record are constant.
It compares the complete records using the runtime evaluators and
checks the selected instruction offset. A counterexample includes the
phone and a concrete assignment. The diagnostic points to the selected
action, or to the base spelling for instruction zero. If the action uses
the base spelling, check both locations with `--explain`.
The real speech pipeline can impose
more constraints than this comparison.

Counts of 63 and above are indistinguishable to the current instructions.
The checker refuses a reference that would require finer distinctions.
It also refuses unsupported features and stops with an error after a
million regions. The shared onset format uses a separate enumeration
that also resolves the US English flap source.

## Language notes

The evidence for these ten programs is the Clarus inventory and
`realise.clm` in each linked directory at `3e41be0`. The earlier
training history has not been independently established. The new
programs are marked `measured`. No external implementation material
was used.

For each phoneme, common outputs supplied a default spelling. We
combined identical outcomes, shared the same program among phones
with equivalent behaviour, and chose ordered exceptions where that
shortened a decision. Rules for nasal assimilation, vowel onsets,
affricate reduction and linking were then checked against the
measurements. Many longer lists of neighbours are empirical exceptions.
They preserve the reference even when an underlying linguistic
explanation is unknown. A named set is local to its rule file.

| Program | Starting point for an edit | Verified regions |
|---|---|---:|
| [German](../lang/dede/data/realise.rules) | Vocalic R, folding h and stressed vowel onsets | 362 |
| [British English](../lang/engb/data/realise.rules) | Placement of inserted S or Z around t and d, glottal onsets | 251 |
| [Spain Spanish](../lang/eses/data/realise.rules) | Weakening of b, d, g and the labial context of n | 212 |
| [US Spanish](../lang/esus/data/realise.rules) | Nasal place and retained source marks on J spellings | 518 |
| [Finnish](../lang/fifi/data/realise.rules) | Consonant aspiration, doubled h and long vowels | 2,792 |
| [Canadian French](../lang/frca/data/realise.rules) | Linking, vowel length distinctions and three-sound outputs | 2,130 |
| [French](../lang/frfr/data/realise.rules) | Muting, linking and nasal endings | 1,908 |
| [Italian](../lang/itit/data/realise.rules) | Stop closures in repeated affricates and n before velars | 469 |
| [Polish](../lang/plpl/data/realise.rules) | Repeated affricates and the n versus G alternation | 530 |
| [Brazilian Portuguese](../lang/ptbr/data/realise.rules) | Nasal M, inserted i and the source of w | 375 |

### Evidence for linking

At Clarus `a0f4620` we selected answers where a positive test of one
next phone named exactly the sound in `link SOUND`. We combined
adjacent answers only when all other tests and their order matched.
The table counts written answers in each file. A `link-next` line
can cover more than one of the original cases.

| Language | Cases recovered | `link-next` lines | Fixed `link SOUND` | `linked` on the base | `emit` with one or more linked sounds |
|---|---:|---:|---:|---:|---:|
| Canadian French | 116 | 73 | 170 | 246 | 99 |
| French from France | 68 | 55 | 147 | 243 | 42 |

The remaining fixed links can depend on earlier tests or on other
neighbours. They lack the same direct correspondence in their own
condition. `linked` and explicit `emit` answers can mark a base sound
or more than one sound and need separate analysis.

The two `rules/seg` sections matched byte for byte, preserving the
instruction offsets and guard order. Both programs also passed
the region checks above. To test edits, we cycled all 184 listed
phones through the names shared by each language's phoneme and sound
inventories. Each revised program matched the result of explicitly
changing both the condition and the linked sound in the old source.

The linking rule expresses a pattern in the Clarus measurements.
The earlier origin of those measurements remains unverified.

Run `python3 -B tests/tools/check_phones.py` after a default build to
replay spoken inputs from all 15 languages against the compiler and
check the previews. The [developer trace](LEVELS.md#phoneme-decisions)
provides the observed decision and complete record for each input.

## Packed program

Version 2 of `rules/seg` keeps the [two-byte spellings](RULES.md#bytecode-and-limits)
and adds the following fields in order. All two-byte fields are little-endian.

1. A two-byte mask count and eight bytes per membership mask. Bit 63
   means an absent neighbour on edge-aware axes. The compiler emits up
   to 4,096 masks. There can be up to 255 named groups.
2. A two-byte instruction offset per input phoneme. Several phones may
   share an offset. Offset zero in compiler output returns `plain`.
3. Up to 65,535 bytes of code. A guard has bit 7 set, bit 6 for negation,
   a six-bit field number, a two-byte operand and a two-byte forward
   length. Operands below 64 match a single value. Subtract 64 from
   larger operands to locate a membership mask. On a miss skip the
   indicated number of bytes after the guard.
4. A return has bit 7 clear. Values 0–4 are the shared onset and mute
   actions. Values starting at 5 name a source phoneme. Values 68–70
   mean `add`, `link` and `linked`. The first two take a sound byte.
   Values 71–73 encode one to three explicit triples, each containing
   a sound byte, source plus two and the flag byte. Source byte zero
   means inserted, one means absent and two begins the phone inventory.

The loader verifies all paths terminate, each dispatch offset starts a
program, all guard spans end on instruction boundaries and all IDs are
in range. It accepts up to 64 nested guards. Execution follows forward
offsets directly, with no stack of saved conditions or heap allocation.
