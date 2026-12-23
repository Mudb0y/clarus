# Editing US English delivery

The [delivery program](../lang/enus/delivery.rules) controls how US
English uses the pitch and acoustic predictions. The settings came from
[Clarus contributions by dangero2000](https://github.com/Mudb0y/clarus/pulls?q=author%3Adangero2000).
They reflect listening choices. The [historical predictions](COMPATIBILITY.md)
retain their original provenance and their independently checked entry
numbers.

## Listen to a change

Take the last line of the program as an example.

```text
formants S to R 10ms
```

The `S` is the sh sound. The `R` is the syllabic sound in *shirt*.
This line brings the formants to their targets within 10 ms after the
start of `R`. The base prediction takes 40 ms here. The voicing track
keeps its own timing. Try changing `10ms` to `25ms`, rebuilding and
listening to *shirt*. A shorter lead already below the limit stays short.

```sh
zig build install -Dlangs=enus -Doptimize=ReleaseSmall -j1 --prefix zig-out/us
zig-out/us/bin/clarus -L en-US -v 1 -o shirt.wav 'Shirt. A blue shirt.'
zig-out/us/tools/clarus-stage -L enus --emit L3=plan.tsv --emit L5=points.tsv \
  -w trace.wav -- 'Shirt.'
```

In `plan.tsv` find the starting time and segment number for `R`. Subtract
the starting time from each `F1` target time for that segment in
`points.tsv`. The first difference is the approach time. To see the
compiled settings, run the generator directly.

```sh
zig-out/us/host/gen_delivery lang/enus/data/phones.tsv lang/enus/delivery.rules
```

## Five independent settings

The [generator](../tools/gen/gen_delivery.c) accepts one line per operation,
in any order. Remove a line or comment it with `#` to use the original
behavior for that operation. Use whole numbers and single-character
sound names from the US inventory. The compiler checks the units, ranges
and sound names. The resulting settings occupy 16 bytes. The engine
does no text parsing during speech.

| Operation | Where it acts | Editable values |
|---|---|---|
| `reduced-vowels light` | Keeps the base acoustic targets of reduced vowels. In *computer* the first vowel's F1 starts at 470 Hz. | `strong` restores the earlier extra voicing and formant adjustments, including a 540 Hz floor in this case. |
| `ordinary comma primary gap<10ms pre-nucleus>=99ms -> 2` | Sets the ordinary pitch count before accent alignment, after the base count query. The gap test includes a missing prior point, which has a negative gap. | `primary` or `secondary` stress, gap threshold 1–255 ms, minimum pre-nuclear duration 0–255 ms, one or two points. |
| `sound L F1+50Hz B2+100Hz B3=400Hz AV-5dB` | Changes the target shape of an explicit syllabic lateral, as in `.1te.0bL`. Voicing values at or below the subtraction stay unchanged. | Sound, F1 and B2 additions 0–255 Hz, B3 value 1–2000 Hz, voicing reduction 0–60 dB. |
| `voiceless-stop before L release 15ms` | Shortens the stop's release and the next sound's approach together in the same syllable, as in `.1pi.0pL`. | Following sound and maximum release 1–255 ms. |
| `formants S to R 10ms` | Shortens the approach of F1–F5 and B1–B5 only. | Adjacent sounds and maximum lead 1–255 ms. |

The pitch rule uses the same feature meanings as [pitch counts](COUNTS.md).
It tests the time since the previous point. Inspect
the final pitch targets with `clarus-stage`. The data compiler's
`--explain pitch/count-o` reports the underlying count. The optional
[Linden style](STYLE.md) remains separate. Polish voice 1 borrows the
base US models with delivery adjustments disabled.

## Pronunciations and tests

The delivery settings cover PRs 17, 18, 25, 26 and 27. The US
[lexicon](../lang/enus/data/lexicon.tsv) incorporates the preferences
in PRs 15 and 19–22 on top of the existing CMUdict-derived entries.
The preferred US reading of *sure* (`.1Sur`) rhymes with *poor*
(`.1pur`) in Clarus. The vowel differs from those in *shore* (`.1Scr`)
and *shirt* (`.1SRt`). The `S` to `R` rule from PR 27 still applies to
*shirt*. The alternate `.1SUr` reading of *sure* remains available.

The lexicon has 125,652 spellings and 134,583 entries. The US reader
uses a vowel followed by `l` in *table* (`.1te.0bxl`) and *people*
(`.1pi.0pxl`). A [pronunciation annotation](using.md#comparing-two-pronunciations)
can still request syllabic `L`. The reader flaps the `d` in *garden*
and *sudden* but keeps syllabic `N` in *didn't* and *button*.

The [function word table](../lang/enus/data/text-func.tsv) marks
*could*, *should*, *would*, *must*, *with* and *us* with `full`.
These words keep their vowel even when unstressed. Both *your* and
*you're* can reduce to `.0yR`. A reduced object pronoun can stay
unstressed at the end of a phrase, as in *I found it*.

The [accent tests](../lang/enus/cases/pros-plan.txt) give examples of
how the US reader places the main pitch movement. Compare *What TIME is
it?* with *What IS it?* and *We SPOKE again* with *Please try AGAIN*.
A short reporting clause at the end of *I am ready, she said* trails
the main accent. In *I am ready, she said, and left*, *said* gets its
own accent. Capital letters here indicate emphasis in the explanation.
Use normal capitalization when synthesizing the examples.

In *Good morning, said the old man*, the comma before the reporting
clause takes 50 ms of silence at speed 50. The closing transition
adds 30 ms. The two vowels in *the old* stay voiced across the word
boundary. The rise on *man* starts on the vowel and continues through
the final nasal. With an exclamation mark, the rise starts lower and
reaches the same endpoint. A question ends higher. The [reporting
clause test](../tests/vectors/dur/t_reporting.zig) checks all three
endings at two speeds, along with an ordinary comma and an explicit pause.

These choices were checked against US English speech generated with
[Apple-Eloquence-ELF 1.3.0](https://github.com/Mudb0y/Apple-Eloquence-ELF/releases/tag/1.3.0).
They remain active when the delivery file is empty. Clarus has no
runtime dependency on Eloquence.

For the delivery check, build `CONTROL` from the same sources as
`AFTER` with an empty `lang/enus/delivery.rules`. Keep both builds
free of optional styles. For the historical listening comparison, use
`0b1eaa6` for `BEFORE` and `22fe658` for `INTEGRATED`.

```sh
python3 -B tests/tools/check_delivery.py "$CONTROL" "$AFTER"
python3 -B tools/dev/compare_english.py "$BEFORE" "$INTEGRATED" \
  --out zig-out/listening
```

The [listening tool](../tools/dev/compare_english.py) writes individual
files and `pairs.wav`. Each example plays the original first, waits
0.4 seconds, then plays the combined result. A further second separates
examples. `index.tsv` gives the start times in seconds. Each number
identifies the PR that prompted the text. A text can exercise several
changes.

The [delivery check](../tests/tools/check_delivery.py) isolates the five
operations using the same pronunciation and segment plan in both
builds. It requests syllabic `L` explicitly. In *Computer hardware, thread*
the initial pitch changes from one
90.1 Hz point to a rise from 104.4 to 122.2 Hz. Five phoneme events move
by one to five samples in this example. The check compares both the
payload and the sample offsets.

The [session fixture](../tests/corpus/en-delivery.cls) covers the combined
result. `zig build test` checks the generator and synthesis fixtures.
`zig build check-rules` continues to compare the underlying programs
with the 75 historical sections. These checks cover separate parts of
the engine. Listening is still needed to judge the preferences.

## Integration results

To reproduce the original comparison, use `b0ccd48` for `DIRECT` and
`22fe658` for `INTEGRATED`, then add `--reference "$DIRECT"` to the listening
command. Those builds predate the change to *sure*. They agreed on the
following checks.

* For the 14 listening examples and one sample per language, WAV and
  all ten diagnostic traces matched byte for byte.
* The US sweep matched all 128 renders, including 13,761,938 WAV bytes
  and 199,218 event bytes. Repeat it with
  `python3 -B tools/dev/compare_speech.py "$DIRECT" "$INTEGRATED" --language en-US --voice-sweep --jobs 1`.
* Both ECI builds produced the same 111 audio and event files for 53
  sessions, including the added delivery session. Some sessions produce
  several audio files.

Against `0b1eaa6`, the 14 other languages matched on one sample each
with the same ten traces and WAV. The US delivery examples deliberately
change speech. For a separate control, omitting all five delivery lines
restored the earlier target values on the five isolated texts.

The Linux distribution run passed 204 tests with ECI and Speech
Dispatcher and no skips. Linux 7.3.9 x86-64 kernel modules compiled
with warnings treated as errors and passed the QEMU self-test. All
five hashes matched the hosted builds. Only the US English reference
hash changed. A 32-bit Linux musl build matched the native WAV and
traces for all 15 samples under `qemu-i386`. The Windows x64 DLLs and
the UEFI x64 static library were cross-compiled only.
