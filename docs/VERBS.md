# Editing English verb families

The [verb source](../lang/en/verbs.rules) serves British and US English.
It helps the [phrase reader](../lang/en/src/phrase.c) decide whether a
word occupies a verb slot. That decision can affect the accent and
duration of a word. The [pronunciation cues](RULES.md#english-word-groups)
and the pronunciation dictionaries are separate inputs.

## Spell a family

```text
@pattern regular - s ed ing
@pattern final-y y ies ied ying
@pattern double-p p ps pped pping

walk regular noun=base,third,ing
study final-y noun=base,third,ing
stop double-p noun=base,third,ing
ran only
```

Read the four endings as the base, third-person singular, past and
`-ing` spellings, in that order. A dash means an empty ending.
Remove the first ending from the word and append each ending in turn.
For `study` this leaves `stud`. The four results are `study`,
`studies`, `studied` and `studying`. A spelling named by `noun=`
can also be a noun. The other spellings have the class `verb`.
The noun tags are explicit for each family. They never propagate by
guessing a plural or a gerund.

Use `only` to list one spelling, optionally with `noun=base`. Use it
for irregular inflections, incomplete sets and collisions between
families. For example, `ran only` adds no other spelling. Each word
can have only one source, even if both sources would give it the same
class. The compiler points to both lines on collision.

A file begins with the standard [data header](FORMATS.md), with
`kind verbs`, `lang -` and the appropriate origin. Use one file.
Define each pattern before use, with four distinct endings.
Names start with a lowercase ASCII letter and contain lowercase letters
and hyphens, up to 32 characters. `only` is reserved. The file may
define at most 64 patterns. Words and nonempty endings use 1 to 64
lowercase ASCII letters. Every generated spelling must also fit.

## Read the result back

```sh
zig build host
dc=zig-out/host/clarus-datac
"$dc" -o verbs.pack lang/en/verbs.rules
"$dc" --dump verbs.pack --as table:verbs > verbs.tsv
grep -E '^(stud(y|ies|ied|ying)|ran)[[:space:]]' verbs.tsv
```

The result is the ordinary `table/verbs`. No code for stemming or
guessing inflections runs during speech. A change affects both readers.
Use `zig build test` to check classification and a full historical
comparison. For an intentional edit, capture the table before and after
and inspect the exact spelling and class differences.

## Reproduce the migration

From the repository root, use a checkout with the baseline commit in
its history. The [grouping tool](../tools/dev/verb_families.py) also
accepts headerless dumps. It checks all supplied tables agree before
proposing any family.

```sh
git show 74a9578:lang/enus/data/text-func-verbs.tsv > us.tsv
git show 74a9578:lang/engb/data/text-func-verbs.tsv > gb.tsv
python3 tools/dev/verb_families.py us.tsv gb.tsv > families.txt
sed -n '/^# Replace the base ending/,$p' lang/en/verbs.rules | cmp - families.txt
grep -v '^#' us.tsv | cmp - verbs.tsv
grep -v '^#' gb.tsv | cmp - verbs.tsv
```

The tool considers complete four-form sets in a fixed pattern order
and visits candidate bases alphabetically. A matched spelling cannot
be claimed again. This is a deterministic grouping of spellings.
It cannot recover the original lemmas or word senses. Review proposed
families when adding new data and keep the appropriate source header.

The original Clarus tables attribute their data to
[Open English WordNet 2024](../notices/oewn.txt). The shared source
preserves the attribution and the 33,870 forms, including the 9,602
marked `verb-noun`. It encodes 32,160 forms as 8,040 families and
lists 1,710 individually. Those changes reduce the checked-in source
from 1,064,234 to 223,303 bytes. They preserve the packed table in
each dialect.
