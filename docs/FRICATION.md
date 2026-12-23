# Editing noise bands and stop releases

Each language has a `data/frication.rules` file. Edit the
[overall frication level](NOISE.md) separately in `data/noise.rules`.
Both files use the `frication` kind, [shared sound groups](GROUPS.md)
and file-local levels and groups.
A1F through A5F
control the frication levels in the first five parallel formant bands.
AB controls the noise that bypasses those filters. The levels determine
the spectrum of a hiss or a stop release. They are internal synthesizer
settings in dB. The [voice adjustments](ADJUSTMENTS.md#adjusting-frication-levels)
can change A2F through A5F after these rules run.

## A softer Japanese k

In [Japanese](../lang/jajp/data/frication.rules), the decision for
four of the bands includes these levels and rules.

```text
frication A1F A2F A5F AB
level velar       0dB 65dB  0dB  0dB
level open-velar  0dB 70dB  0dB  0dB

when sound=k before=a -> burst open-velar
when sound=velars before!=e,i,y -> burst velar
```

In the full file an earlier rule suppresses the burst before another
stop. Run these commands in Bash at the top of the checkout.

```sh
zig build -Doptimize=ReleaseSmall -Dlangs=jajp
dc=zig-out/host/clarus-datac
jp=(lang/jajp/data/{phones.tsv,phones-features.tsv,groups.rules,mouth.tsv,codes-core.tsv,codes.tsv,targets.layout,frication.rules} tests/expected/jajp/targets.expected)
"$dc" --check "${jp[@]}"
for next in a o k; do
    "$dc" --explain targets/A2F snd=k snd_next="$next" "${jp[@]}"
done
zig-out/bin/clarus -L ja-JP -o before.wav 'か。'
```

| Following sound | A2F levels and times | Diagnostic entry |
|---|---|---|
| a | 0 at A, 0 at R, 70 at R, 70 at B | 6 |
| o | 0 at A, 0 at R, 65 at R, 65 at B | 8 |
| k | 0 at A, 0 at R | 7 |

Change the 70dB in `open-velar` to 35dB, rebuild and listen.

```sh
zig build -Doptimize=ReleaseSmall -Dlangs=jajp
zig-out/bin/clarus -L ja-JP -o after.wav 'か。'
```

With the default voice the two A2F levels at 4 and 17 ms drop to
35. The point immediately before the burst stays at 0 at 4 ms.
Run the same queries and `--check` again. The comparison reports
an intentional difference on A2F. Restore 70dB and rebuild to
return to the reference.

## Writing a rule

Use one `frication` line per decision. List one to six tracks in the
desired column order. Each track can appear once per file. Use the
[acoustic conditions](ADJUSTMENTS.md#syntax) with `when`, `within`,
`end` and a final `otherwise`. Rules have priority in source order.

* Put named levels before the first condition. Supply an integer from
  0 to 100 with the suffix `dB` for each column, or use a dash to
  skip a column. You can also use an earlier level in the same column,
  optionally with a signed offset, such as `hiss-3dB`. Its value must
  be present and the result must stay in range.
  Names start with a lowercase letter and can also
  contain digits and hyphens. The words `omit` and `burst` are reserved.
* With a single track, a literal such as `60dB` can replace a level
  name. For example, `burst 60dB` expands to `0dB A R 60dB R B`.
  A is the end of the transition, R the start of the release and B
  the end of the segment. Both points at R matter. The second sets
  the level on the other side of the change.
* For other shapes, write a level followed by one or more
  [times](GLOTTAL.md#anchors-and-fractions). Repeat for each level
  change. A column can have up to five points. Preserve their order
  even when two or more times coincide.
* A zero level places a point. A dash skips the points associated with
  that level, including the closure of a `burst`. If a rule supplies
  no points for a column, later rules decide that track. Use `omit`
  to finish every column in the decision with an empty sequence.
  The compiler checks that the final answer covers every column.

### Sharing a spectrum

Both [Mandarin](../lang/zhcn/data/frication.rules) and
[Taiwan Mandarin](../lang/zhtw/data/frication.rules) use a single
six-column decision. The release of `_q` raises the third and fourth
bands to 55 and 60 dB. The fifth band reaches 55 dB, or 50 dB before
`_w`. Edit the `palatal` and `rounded-palatal` rows to change those
spectra. The files differ in how they handle boundaries, stress and
sounds outside the inventory.

The [Finnish decision for r](../lang/fifi/data/frication.rules)
shares timing between A3F and A4F. The levels `tap` and `strong-tap`
set A3F to 55 or 65 dB while A4F stays at 45 dB. Changing either
level adjusts that family of taps without changing their times.
Other sounds in the same decision can put points on one band at a
time by using a dash in the other column.

## Origin and limits

All six tracks per language were inferred from local Clarus
`targets.clm` measurements at `3e41be0`. We compared 23,982 reachable
entries. All 8,651 four-point answers had two equal-level pairs.
Of those, 8,437 used A, R, R, B. The compiler expands `burst` into
those four points and writes the existing [placement instructions](FORMATS.md).
Each track keeps its own diagnostic history.

We checked the four shared Japanese columns over 87,808 combinations
of current, preceding and following sound and formant count, using
representatives of every input partition. The two Finnish bands
agreed on timing in all 2,116 joint regions for r. These are counts
of input regions, independent of how often the sounds occur in speech.

Some choices remain empirical. In particular, the
[Brazilian Portuguese bypass](../lang/ptbr/data/frication.rules)
uses many contextual exceptions to choose between 50 and 60 dB for
the release of b and p. The files preserve these decisions. The
original training procedure is unknown. The [target layouts](LAYOUTS.md)
supply diagnostic entries. Use `tests/expected/<tag>/targets.expected` for comparison.
