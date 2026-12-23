# Editing pauses

Open [Japanese](../lang/jajp/data/timing.rules) and find `pauses`.
The first program sets the silence at a phrase boundary.

```text
boundary
  when mark=under-period -> 300ms
  otherwise -> 700ms
```

Changing the first number affects a comma and leaves a period alone.
The comparison uses the first byte of the mark. A comma is 44, a
period is 46 and a missing mark is zero. Keep this distinction when
editing an unusual mark or an explicit pause.

## Which length to change

| Program | Output | Role | Time resolution |
|---|---|---|---|
| `boundary` | `pause.nominal` | Silence for a boundary whose duration comes from the model | Whole milliseconds |
| `voice-change` | `pause.voice` | Silence inserted for a head-size change | Whole milliseconds |
| `closing` | `pause.lead` | Transition into a pause, using the local sounds | Model ticks |
| `punctuation` | `pause.mark` | Transition chosen when closing returns `punctuation` | Model ticks |

Keep fixed settings and vowel reductions above the single `pauses`
heading. Give each program one definition. Put any
[transition decisions](RULES.md#transition-decisions) after the pause
programs. In languages with constant
values the corresponding [fixed settings](RULES.md#duration-settings)
are `voice-change-pause` and `punctuation-transition`.
[German](../lang/dede/data/timing.rules) uses 24 ms on a voice change
after a pause and 50 ms elsewhere.

Write a program length as a number immediately followed by `ms`.
One decimal place is allowed if the time converts exactly to model
ticks. For example, `17.5ms` gives 175 ticks at `units-per-ms 10`.
The compiler rejects it at one tick per millisecond. Use `punctuation`
for a closing transition that should consult the punctuation program.
This emits the zero sentinel. The existing duration engine applies
speech rate and minimum lengths after selecting the transition.

## Conditions and shared lengths

The first matching line wins. Conditions on one line must all hold.
Use `within` and `end` to share a condition. An unmatched block falls
through to the next line. An `otherwise` inside a block applies only
in that block. Finish every program with an outer `otherwise`.

This example shows how an editor could tune short and long pauses.
It is a teaching example separate from the measured language files.

```text
pauses
group stops p t k

boundary
  length short 50ms
  length long 150ms
  when break!=phrase -> 400ms
  within phrase-type=comma
    when phrase-words=2..4 before=stops -> short
    when phrase-syllables=5 -> short
    otherwise -> long
  end
  when before=edge -> 250ms
  otherwise -> long
```

Define lengths before the first rule of a program. A name starts with
a lowercase letter and can contain lowercase letters and hyphens.
Lengths are positive and local to the program. A group can be reused
by later programs in the file. The [sound group syntax](ADJUSTMENTS.md)
also supports complements and the context sentinels.

* `after` and `before` refer to the previous and next sound. `pause`
  is an actual sound and `edge` means the stretch ends. The closing
  program can also inspect `two-back`, `two-ahead` and `three-ahead`.
* `break`, `phrase-type`, `phrase-tone`, `boundary-tone`, `nuclear-tone`
  and `word-accent` accept names from that language's `codes.tsv` or
  numeric codes. A comma-separated list matches any member. Use
  `!=` to exclude the entire list. Some measured codes lack a name.
* `phrase-words` and `phrase-syllables` count the preceding phrase.
  `phrase-index` starts at zero. Use `under-4`, `at-least-4`,
  an exact count or an inclusive range such as `2..4`. Exact counts
  and range endpoints must fit in 0 through 32766.
* `mark` accepts a numeric byte threshold or the names `exclamation`,
  `quote`, `close-parenthesis`, `comma`, `hyphen`, `period`, `colon`,
  `semicolon`, `question` and `grave`. For example, `mark=at-least-comma`
  includes the comma. The `head-size` threshold reads the voice setting.

The compiler binds only features present in the corresponding model
and feature set. Inspect `uses pause` in the matching `timing.layout` for
boundary, punctuation and voice changes. Use `uses local` for closing.
The underlying names for the neighbors are `prev_snd` and `next_snd`
on pauses, and `snd_prev` and `snd_next` on local sounds.

## Inspect and verify

```sh
zig build host
zig-out/host/clarus-datac --explain timing/pause.mark \
  lang/zhcn/data/phones.tsv lang/zhcn/data/mouth.tsv \
  lang/zhcn/data/codes-core.tsv lang/zhcn/data/codes.tsv \
  lang/zhcn/data/timing.rules lang/zhcn/data/timing.layout tests/expected/zhcn/timing.expected \
  prev_snd=0 next_snd=65535 p_nword=1
zig build check-rules
python3 tools/dev/compare_targets.py zig-out zig-out --timing --samples 4096
```

The inspector shows the chosen source line, 270 ticks and entry 10
of 16. Change `p_nword` to 2 for 250 ticks and entry 11. The Python
comparison uses the host compiler to build the answer sheets and the
rules separately. It checks integer results and entry IDs across all
timing programs. Use the [speech comparison](RULES.md#build-and-listen)
to check audio and event bytes after an edit.

## Origin and limits

The 40 contextual pause programs were derived from the Clarus timing
measurements at `3e41be0`. The 14 constant voice changes and six
constant punctuation transitions were already fixed settings.
These 60 outputs cover all four pause decisions in each language.
The earlier training history of the measurements remains unverified.
Only local Clarus data and behavior were used.

The new programs factor out shared lengths, repeated sound groups,
phrase thresholds and defaults. The remaining exceptions are measured
contexts. For example, German retains many exceptions depending on
the number of words and syllables. Their agreement with the model
does not establish a general linguistic explanation.

The [timing layouts](LAYOUTS.md) preserve diagnostic entry numbers.
During reference checks the compiler partitions the inputs at thresholds
and membership changes. It checks every reachable region with and
without tracing. A deliberate
edit can change the result in a normal build. The comparison build
reports a counterexample for such a change. The VM runs the compiled
clauses directly and skips diagnostic clauses during normal speech.
