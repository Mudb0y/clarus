# Editing segment rules

An optional build of Clarus reads small programs that turn phonemes into
sounds. Start with [Japanese](../lang/jajp/data/realise.rules). It shows how
to split an affricate, fold an h into the following vowel and keep the
measured fallback for an unusual input. [Korean](../lang/kokr/data/realise.rules)
shows how the boundary before a phone affects its onset.

## Build and listen

Run these commands from the top of the checkout.

```sh
zig build -Drule-vm -Doptimize=ReleaseSmall
zig-out/bin/clarus -L ja-JP -o sample.wav '今日はいい天気ですね。'
zig build check-rules
```

With `-Drule-vm`, each language that has `data/realise.rules` uses that file
in place of `data/realise.clm`. Rebuild after an edit. Other stages and
languages keep using their standard inputs. A syntax error stops the build.
Omit the flag for the original models. The independent `-Dprocedural` option
can still enable the acoustic storage experiment. When both options are
given, the explicit segment programs take priority.

Use `check-rules` to test a migration. It compiles each program and the
reference in the same inventory and compares every possible combination of
current phone, previous phone, next phone and boundary. It checks every
record field, including source IDs and onset flags. If a change deliberately
alters a pronunciation, the standalone program still builds. The comparison
prints a counterexample so you can inspect the difference before deciding
whether to keep the edit.

## Inspect one decision

```sh
zig build host
zig-out/host/clarus-datac --explain segments/seg \
  lang/jajp/data/phones.tsv lang/jajp/data/mouth.tsv lang/jajp/data/realise.rules \
  phone=a previous=h
```

The inspector prints the selected clause, the emitted sounds and the raw
record. In this example the first guard for h fails because the current
phone is a. Clause 2 supplies the aspirated onset. Swapping the two phones
and asking for `phone=h next=a` selects clause 1, which emits nothing.
To inspect a saved program, replace the three input filenames with
`--pack FILE.pack`. Generate that file with `clarus-datac -o FILE.pack`
and the same three inputs.

## Write a program

Give the file the ordinary Clarus header. Use `#: kind segments`, the
language tag, `#: origin authored` and a specific `#: source` identifying
the evidence used to write the rules. Segment statements select existing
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

The actions `plain`, `aspirate`, `glottal` and `double-h` select the onset
on the first sound. The second sound always has a plain onset. The action
`mute` suppresses the entire spelling. Other actions leave silent spellings
silent. The interpreter reads the original input phones on both sides, even
if another clause suppresses the sound of one of them.

## Bytecode and limits

The `rules/seg` section uses version 1. Its count is the phoneme count.
The first two bytes per phoneme specify sound IDs in the low seven bits
and the trace flag in bit 7. A zero byte marks a missing sound. The
remaining bytes form a bounded first-match program.

- One byte gives the number of eight-byte masks. The masks follow. Bit
  zero of byte zero represents value zero and bit 63 denotes an absent
  neighbour. A boundary uses its own six values.
- Each clause starts with a guard count and an action. Each guard gives an
  input slot and mask index, one byte each. A failed membership test skips
  the remaining guards in that clause. An empty clause returns the default.
- The loader verifies all operand ranges, spelling IDs, instruction lengths
  and the final unconditional return. It rejects ambiguous packs containing
  two realisers. The interpreter needs no heap, recursion or backward jumps.
- This format allows 63 phonemes, 127 non-pause sound IDs, 255 masks and
  4,096 program bytes excluding spellings. The compiler accepts up to 80
  words on each line. A language needing longer spellings, more input
  fields or source substitutions still uses its model.

## Provenance and migration status

The first four programs were written by examining the existing Clarus
inventories and the output of the corresponding Clarus models at
`3e41be0`. The rule organization and interpreter are new. The spellings
and exceptions are constrained by the reference behavior. This work does
not independently establish the origin or licensing of earlier data.

| Locale | Reference | What the rules express | Contexts checked |
|---|---|---|---:|
| [zhcn](../lang/zhcn/data/realise.rules) | [seg](../lang/zhcn/data/realise.clm) | Prefixed sounds and six split affricates | 571,320 |
| [zhtw](../lang/zhtw/data/realise.rules) | [seg](../lang/zhtw/data/realise.clm) | The same spellings in this locale's inventory | 571,320 |
| [jajp](../lang/jajp/data/realise.rules) | [seg](../lang/jajp/data/realise.clm) | Case variants, affricates, h folding and the Q fallback | 190,464 |
| [kokr](../lang/kokr/data/realise.rules) | [seg](../lang/kokr/data/realise.clm) | Glide spellings, source marks and boundary-sensitive onset selection | 534,600 |

The original reference files remain available for comparison and for
looking up original leaf numbers. The new inspector reports clause numbers,
which follow the edited program's order.
