# Moving a pitch target

Each point in a contour has a [height](HEIGHTS.md) and a time. The `placement*.rules`
files give the time as a location on the segment schedule. A target can
sit at an anchor, a percentage of the way between two anchors or a signed
number of milliseconds away from either placement. A rule can also
choose which segment the anchors refer to.

## Try changing a link between syllables

Look for `pattern link` in [Mandarin](../lang/zhcn/data/placement.rules).
It governs the third point of first, ordinary and nuclear syllables
before the end of a phrase. These are the relevant definitions and the
first role that calls the pattern.

```text
classes sonorant-consonants glide,liquid,nasal
classes vowels vowel,diphthong
span link syllable-end..following-lead

pattern link
  when coda-class=$sonorant-consonants -> syllable-end
  when next-class=$vowels -> 50% $link
end

first.3
apply link
when onset-class=glide nucleus-duration=at-least-97ms -> syllable-end
otherwise -> next-lead
```

A glide, liquid or nasal coda closes the contour at syllable end.
Otherwise, before a vowel or diphthong, place the point halfway through
the transition into the next syllable. If neither condition holds, the
caller decides where to put the point. In this example a glide onset
with at least 97 ms of nucleus duration keeps the point at syllable end.

From the checkout root, inspect the original decision and run the
comparison. Use a shell that expands the file glob.

```sh
zig build host -Doptimize=ReleaseSmall
dc=zig-out/host/clarus-datac
dir=lang/zhcn/data
set -- "$dir/phones.tsv" "$dir/mouth.tsv" "$dir/codes-core.tsv" \
       "$dir/codes.tsv" "$dir/pitch.layout" tests/expected/zhcn/pitch.expected "$dir"/placement*.rules
"$dc" --explain pitch/t-o2 "$@" coda_cls=0 next_cls=1
"$dc" --check "$@"
```

The inspector prints entry 1 of 4, the selected line in the pattern and
`place 50% syllable-end..following-lead`. It expands named spans. The
diagnostic number identifies the original context even after an edit.
For a packed model use `--explain pitch/t-o2 --pack FILE` and the same
inputs. Source locations are available when compiling the text.

To hear the difference, run the following before and after the edit.
Use different output filenames on the second run. The session contains
the Mandarin word 河岸 and a period encoded in GB2312.

```sh
cat >river.cls <<'EOF'
#: clarus-data 1
#: kind session
#: lang zhcn
#: origin authored
#: source own
lang zhcn
text \xba\xd3\xb0\xb6\xa1\xa3
then
EOF
zig build -Doptimize=ReleaseSmall
zig-out/tools/clarus-stage --session river.cls --emit L5=before.tsv -w before.wav
awk '$5 == "F0"' before.tsv
```

Change just the line inside `pattern link` to
`when next-class=$vowels -> 20% $link`. In this session the third point
moves from 157 to 142 ms. Its height stays at 131.9 Hz. The other four
points stay in place. A check with the edited file reports a difference
for `t-o2`, `t-f2` and `t-n2`, with the same source location for all three.
Restore 50% before checking fidelity. Run `zig build check-rules` to check
all languages. A normal build accepts intentional changes.

## Finding a contour

The [count rules](COUNTS.md#roles-and-precedence) determine which role
applies and how many points the syllable needs. Headings number the
points from **one**. Model and inspector output names number them from
**zero**. For example, `nuclear-final.4` addresses `pitch/t-nl3`.

| Heading for first point | Inspector name | Look here first |
|---|---|---|
| `first.1` | `pitch/t-f0` | `placement.rules` |
| `only.1` | `pitch/t-fl0` | `placement.rules` |
| `ordinary.1` | `pitch/t-o0` | `placement-ordinary.rules` |
| `nuclear.1` | `pitch/t-n0` | `placement-nuclear.rules` |
| `final.1` | `pitch/t-l0` | `placement-final.rules` |
| `nuclear-final.1` | `pitch/t-nl0` | `placement-final.rules` |

Smaller inventories keep all roles in `placement.rules`. Use the
headings present in the language. The compiler rejects duplicate and
unknown outputs. A heading can list up to four outputs, as in the
[US Spanish](../lang/esus/data/placement.rules) rule
`first.3 ordinary.3`. Both always end at the syllable boundary, even
though the earlier first-role model distinguished syllables shorter
than 109 ms in diagnostics.

Conditions on one line must all hold. The first matching result wins.
`within` shares a condition until `end`. Finish a role with `otherwise`.
Use the same [classes, levels and patterns](COUNTS.md#writing-rules)
as in the count language. Definitions are local to the file. A pattern
and a span can share a name because `apply` calls a pattern and a
percentage followed by `$name` refers to a span.

All [count conditions](COUNTS.md#conditions) are available. Placement
allows unsigned cut points through 65535, including the measured tone
cut at 32770. Exact values and inclusive ranges end at 65534 or below.
Comparisons still use the full signed input. Four more fields are
available at placement time.

| Condition | Meaning | Inspector input |
|---|---|---|
| `targets=2..3` | Resolved point count, including the accent override | `item_count` |
| `accent-kind=under-3` | Encoded kind of the aligned accent target, zero without alignment | `law_kind` |
| `pause-after=none,boundary` | Following pause kind, also `annotation` and `voice` | `pause_after` |
| `emphasis=no` | Word emphasis flag, `yes` or `no` | `w_emph` |

## Writing a time

| Result after `->` | Meaning |
|---|---|
| `syllable-end` | Use the end of the syllable |
| `syllable-end -1ms` | One millisecond earlier |
| `first lead-end +4ms` | Four milliseconds after the transition of the first segment |
| `before 10% previous-lead..start` | Use the segment preceding the syllable as the base, then interpolate from its preceding transition end to its start |
| `50% $link` | Halfway through a named span defined earlier in the file |

The default base is the nucleus anchor segment selected by the pitch
engine. `first` selects the first segment of the syllable. `before`
selects the segment immediately before that one. The base applies to
both anchors. For example, a named span can include the base.

```text
span approach before previous-lead..start
ordinary.1
when stress=none -> 10% $approach
otherwise -> start
```

A named span supplies its own base. Define it between roles. An inline
interval and a named span both take a whole percentage from 1 through
99. Use an anchor directly for either endpoint. At times A and B the
engine computes `A + trunc((B - A) * percentage / 100) + offset`.
Division truncates toward zero even for a reversed interval. Offsets
are signed 32-bit milliseconds with an explicit sign. Leave a space
before the offset. The calculation uses integer arithmetic.

| Anchor | Moment relative to the selected base |
|---|---|
| `start`, `end` | Segment start and end |
| `lead-end`, `split` | End of transition, division of a two-part transition or segment start for a single part |
| `release` | Start of release or segment end if absent |
| `previous-lead`, `next-lead` | Transition end of the preceding or following segment |
| `second-lead`, `third-lead` | Transition end two or three segments ahead |
| `next-end`, `second-end` | End one or two segments ahead |
| `syllable-start`, `syllable-end` | Limits of the base segment's syllable |
| `following-lead` | Transition end of the first segment after that syllable |
| `nucleus-lead`, `nucleus-end` | Transition end and segment end of its nucleus |
| `word-start`, `word-end` | Limits of the base segment's word |

### Why a change may be silent

An aligned [accent time](ACCENTS.md) takes precedence. Otherwise a
missing base, an unset anchor or a negative result can suppress a point.
The [pitch engine](../src/model/pitch.c) also enforces tonal limits and
time ordering. A point moved before the preceding one can disappear.
Changing one time can change the pitch history used by later decisions.
Check the full contour and audio in addition to the selected rule.

## Provenance and limits

These programs describe the local Clarus `pitch.clm` models at
`3e41be0`. We compared complete base and time-form pairs, factored
repeated answers into defaults, and checked shared expressions against
the original decisions. [Taiwan Mandarin](../lang/zhtw/data/placement.rules)
has a stress-dependent variation on the vowel link. In
[Brazilian Portuguese](../lang/ptbr/data/placement-final.rules) the
fourth nuclear-final point always takes 99% of an interval ending at
syllable end. The context determines the starting anchor.

Many rare cuts still describe measured exceptions, especially in the
larger ordinary and nuclear contours. They have no established general
linguistic explanation. The source format and VM are new. The training
history and licensing of earlier measurements remain unverified.

The editable build replaces 188 pitch time outputs across 15 languages.
At migration the checker covered 96,110 input regions, preserving
96,110 diagnostic entries. The [pitch layouts](LAYOUTS.md) supply
diagnostic partitions and model declarations. The pitch answer sheets
provide the expected results. For the execution and diagnostic encodings
see [the format reference](FORMATS.md).
