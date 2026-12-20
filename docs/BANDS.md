# Editing formant bandwidths and the nasal pole

Each language's `bands.rules` sets five formant bandwidths, B1 through
B5, and the nasal pole frequency FNP. A larger bandwidth gives a less
sharply resonant peak. FNP moves a resonance. To change how an
individual voice responds to these values, see
[voice adjustments](ADJUSTMENTS.md).

## Follow a sound through two decisions

In [Japanese](../lang/jajp/data/bands.rules), `m` has a second
formant bandwidth of 60 Hz and a third of 55 Hz. Read the two
columns in track order.

```text
level B2 B3
when sound=m,unlisted,edge -> 60Hz 55Hz
when sound=N -> 150Hz 120Hz
when sound=n -> 200Hz 90Hz
when sound=w -> 80Hz 400Hz
when sound=y -> 250Hz 500Hz
otherwise -> 100Hz 150Hz
```

All six tracks in Japanese share a timing rule. Extend the last
stop in a sequence to the end of its segment. For other sounds,
hold the level up to the start of the release.

```text
group stops b d g k p t

span B1 B2 B3 B4 B5 FNP
when sound=stops before!=stops -> end
otherwise -> release
```

Try these queries from the top of the checkout in Bash.

```sh
zig build -Drule-vm -Doptimize=ReleaseSmall
dc=zig-out/host/clarus-datac
jp=(lang/jajp/data/{phones.tsv,mouth.tsv,codes-core.tsv,codes.tsv,targets.clm,bands.rules})
"$dc" --explain targets/B2 snd=m "${jp[@]}"
"$dc" --explain targets/B2 snd=b snd_next=a "${jp[@]}"
"$dc" --explain targets/B2 snd=b snd_next=g "${jp[@]}"
"$dc" --check "${jp[@]}"
```

The first query reports `level 60Hz` and `span release`. The next
two keep B2 at 100 Hz. The span changes from `end` before `a` to
`release` before `g`. Each decision points to its own source line.
The entry number still identifies the original diagnostic context.

For an audible experiment, change only the final `otherwise -> 120Hz`
under `level B1` to `otherwise -> 190Hz` and rebuild. The explicit
120 Hz values on stops and in the nasal context stay in effect.

```sh
zig build -Drule-vm -Doptimize=ReleaseSmall
zig-out/bin/clarus -L ja-JP -o bandwidth.wav 'こんにちは。'
```

Run `--check` again to see the differing input and both source
locations. Restore the default to reproduce the measurements.
`zig build check-rules` checks all languages together.

## Writing rules

* Each track you define needs one `level` and one `span`. Either
  can come first. Group tracks differently for each decision.
* Use `when` for alternatives in priority order. All conditions on
  one line must hold. The first matching answer wins. Use `within`
  and `end` to share a condition over several rows. A local
  `otherwise` applies inside that block. Finish each decision with
  an unconditional `otherwise`. The compiler rejects unreachable rows.
* Each level answer gives one integer from `0Hz` through `32767Hz`
  per track. Each span answer gives one choice for the entire group.
* Use the [acoustic conditions](ADJUSTMENTS.md#syntax) available in
  the local model. `before` tests the following sound and `after`
  tests the preceding sound. `edge` marks a missing neighbor.
  `unlisted` includes out-of-inventory values other than the edge.
  Keep the fallback behavior when simplifying a sound list.

| Span | Target points at the selected level |
|---|---|
| `point` | One at the end of the transition (A) |
| `release` | Two, at A and the start of the release (R) |
| `end` | Two, at A and the end of the segment (B) |

R and B can coincide when a sound has no release. Keep the distinction
because the two anchors can separate after a timing edit. The ordinary
target timing and voice processing still apply.

In [German](../lang/dede/data/bands.rules), all six tracks extend
stops to B with two exceptions. Use R for `k` before `g` or `k`,
and for `t` before `d` or `t`. In [British English](../lang/engb/data/bands.rules),
B1 has its own sound contexts. B2 through B5 and FNP use R for a tail
shorter than 3 ms and B otherwise.

## Origin and limits

The measured source for each file is that language's Clarus
`targets.clm` at `3e41be0`. We separated the time anchors from
the frequency in each record. Comparing the anchors over feasible
input intervals identified 43 distinct span decisions within the 15
languages. We grouped matching tracks, tested which decisions only
needed the current sound or a pair of neighbors, and simplified
exceptions under shared conditions. Many of the longer frequency
tables still describe empirical contexts. The rules record what the
local model does. They do not establish how the original measurements
were produced.

The [VM](FORMATS.md) evaluates the two programs independently. The
compiler checks the selected record, including point count, anchors
and values, against the reference over the combined input regions.
The 90 outputs retain 29,019 diagnostic entries. Contradictory tests
make 34 of those entries unreachable. The reference model is still
needed for diagnostics, comparison and the other acoustic tracks.
