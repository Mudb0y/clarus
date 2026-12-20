# Building speech rules without reference trees

To change a sound, edit the [speech rules](RULES.md) and rebuild with
`zig build install -Drule-vm`. This works without `realise.clm`,
`timing.clm`, `pitch.clm` and `targets.clm` in every language. Leave
`voice.clm` and the other inventory, vocabulary and dictionary files in
place. The segment program declares its own interface. The other three
stages each have a `.layout` file alongside their rules.

A layout tells the compiler which features an output reads, how to
interpret its result and which diagnostic entry to report. For example,
the [Korean transition edit](RHYTHM.md#lengthening-a-korean-transition)
changes a length from 36 to 38 ms while keeping entry 192 of 620.
An entry identifies an input context. Several entries can use one
shared length. Edit the length in `transition.rules`. Changing a number
in a map could break traces for other users of that length.

## Compile and verify a single stage

Run these commands in Bash from the checkout. The first build, query
and audit use the Korean inventory, [sound groups](GROUPS.md), rules and timing layout. Only
the last command reads reference predictions.

```bash
zig build host -Drule-vm -Doptimize=ReleaseSmall
d=lang/kokr/data
inputs=("$d"/{phones.tsv,phones-features.tsv,groups.rules,mouth.tsv,codes-core.tsv,codes.tsv,timing.rules,transition.rules,consonant.rules,nucleus.rules})
dc=zig-out/host/clarus-datac
"$dc" -o timing.pack "${inputs[@]}" "$d/timing.layout"
"$dc" --explain timing/lead snd=8 onset=1 --pack timing.pack
"$dc" --audit-rules timing.pack
"$dc" --check --against timing.pack "${inputs[@]}" "$d/timing.clm"
```

The query prints 360 ticks at entry 192. The audit checks the pack for
remaining trees. The last command checks the rules against the reference
and compares the resulting timing section byte for byte with the one in
`timing.pack`. An intentional change can still build, and the comparison
will identify the disagreement. Passing a layout to `--check` is an error.

For all languages, run `zig build check-rules -Drule-vm`. This verifies
the reference comparisons, pack audits and section comparisons together.
It includes diagnostic entries and self-tests. Source manifests differ
because each compiler invocation reads different files. The reference
build without `-Drule-vm` continues to use the original models.

## Reading a layout

Each file starts with the [data header](FORMATS.md) and `#: kind layout`
followed by `timing`, `pitch` or `targets`. Feature declarations
(`vocab`, `special`, `uses` and `set`) and named time shapes (`shape`)
use the model syntax. A `pool` declares a record type. The rule programs
supply its values. There are no `rec` rows in a layout.

```text
map NAME FEATURE_SET int|ms [track]
map NAME FEATURE_SET record POOL [track]
```

The lines after `map` number entries consecutively from zero. Each row
starts with one number or an inclusive range followed by zero or more
tests. Write `feature@set` for membership, `feature=value` for equality
and `feature<limit` for a strict upper bound. End the map with `end`.

To read a map by hand, start with an empty list of conditions. Append
the tests on the next row. For each number on that row, check whether
all the current conditions hold. The first match wins. If the conditions
fail, drop the last condition and try the next number. The last entry
has no conditions and covers the remaining inputs.

For example, given a sound set `s0`, this illustrative map has three entries.

```text
map example local ms
  0 snd@s0 v_head<65
  1..2
end
```

| Entry | Context |
|---|---|
| 0 | Sound in `s0` and `v_head` below 65 |
| 1 | Sound in `s0` and `v_head` at least 65 |
| 2 | Sound outside `s0` |

The compiler checks consecutive numbering, valid feature and set names,
a maximum nesting depth of 128 and a single final fallback. Every map
requires a corresponding rule program. Even a constant has an entry 0.
The compiler resolves record references before emitting the final program.
In pools used entirely by selectors, frequently returned records get
shorter operands. Fixed-width band references do not affect that ranking.

An accent map binds its output to a group of fields, as in this excerpt
from the [Italian pitch layout](../lang/itit/data/pitch.layout).

```text
pool law plain
  fields rh 8
end

map law-h pitch record law
  0 rh
end
```

The group declares the field count. [Accent rules](ACCENTS.md) give the
ordered rows and values. A `probe NAME FEATURE=VALUE ... [@N]` stores a
self-test input and an optional expected entry. The compiler computes
the expected result from the rules. Five timing layouts also retain the
existing `form speed 2` integer scaling formula and its numerical `check`.
Those formulas were already independent of tree predictions.

## Provenance and reproducibility

[The exporter](../tools/dev/layout.py) reads the Clarus references at
`3e41be0` in this repository. It preserves vocabulary, shape identifiers,
input tests, entry order, accent field signatures and check inputs.
It discards the tree answers and record values. Numbering includes
unreachable entries so later IDs stay stable. These measured boundaries
still encode much of the original decision structure. They do not
establish an independent linguistic explanation for every exception.

Run `python3 tools/dev/layout.py` with Python 3.10 or later to compare all
45 files with a fresh export. Add `--check-entries` to verify that the
viewer can reproduce a reference input for every reachable diagnostic
entry and agrees on which entries are impossible. Narrow the comparison
with `--language kokr --stage timing`. Use `--write` only to regenerate a
layout from its reference. If that reference changes, review the
provenance header and rerun the comparisons before committing the change.
Normal speech edits do not require regeneration.
