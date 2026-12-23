# Editing voice settings

For an original variation on a preset, start with the
[Linden example](STYLE.md). This guide covers the underlying settings
that reproduce the existing languages.

The [shared file](../lang/voice.rules) supplies settings common to all
15 languages. Each language adds four lines of its own, for example
[US English](../lang/enus/data/voice.rules). A setting has exactly one
definition across these files. To split a shared setting, move it into
each language and edit the exceptions there.

## Follow a formant

The first formant F1 is a resonance of the vocal tract. Its frequency
helps distinguish more open and more closed vowels. It is separate
from the fundamental frequency F0, which carries the pitch contour.

```text
female F1 107% through 350Hz 110% through 500Hz 118% through 650Hz 125%
```

The input is the frequency in Hz **after** head size adjustment.
The first inclusive upper bound that fits chooses the percentage.
Multiply by that percentage and divide by 100, truncating towards zero.
An input of 350 gives 374 Hz. The next Hz selects 110% and gives 386 Hz.
These jumps are part of the measured mapping. The compiler preserves them.

```sh
zig build host
dc=zig-out/host/clarus-datac
shared=lang/voice.rules
d=lang/enus/data
"$dc" --explain voice/remap1 "$shared" "$d/voice.rules" '$0=351'
"$dc" --explain voice/remap4 "$shared" "$d/voice.rules" '$0=3651'
"$dc" --explain voice/idle "$shared" "$d/voice.rules" '$0=1' '$1=7'
```

The trace names the selected setting and source line. The second query
illustrates a different operation.

```text
female F4 120% through 3000Hz 115% hold-above 3650Hz 4200Hz
```

At 3650 Hz the result is 4197 Hz. Above 3650 Hz the output stays
at 4200 Hz. The hold tests the input. F5 uses the same operation.
The [renderer](../src/model/voice.c) still handles idle substitutions,
head size, selection of the female curve and sample-rate limits.
At 8 kHz the later limits for F3 and F4 are 3600 and 3900 Hz.

## Settings

* `fixed` gives integer `column=value` pairs for the 28 constant
  [frame columns](../src/seam/frame.h), including values kept in traces.
  Supply each once. The allowed range is 0 through 32767.
* `rest` takes a class and seven frequencies in Hz, in order B1 through
  B5 (bandwidths), F4 and F5. The class numbers for `idle` are 0 for
  `male`, 1 for `female`, 2 for `small-female` and 3 for `whisper`.
  Columns start at 1. Finnish has a resting male F4 of 3300 Hz. All
  other languages use 3600 Hz.
* `volume-zero mute` sets the gain multiplier to zero. `attenuate` uses
  the ordinary low-volume calculation. German, British and US English
  and French from France use `mute`.
* `female` takes one of F1 through F5, one or more bands and an
  optional final `hold-above` threshold and result. Hz values range
  from 1 through 32767, percentages from 1 through 300. Bounds must
  increase. Each curve uses two VM steps plus one per `through` and
  one for a hold, up to eight steps. Finnish F1 ends at 118%.
  German F5 omits the low 120% band.

## Check an edit

```sh
"$dc" -o voice.pack "$shared" "$d/voice.rules"
printf 'remap1 $0=350\nremap1 $0=351\n' | "$dc" --eval voice --pack voice.pack
"$dc" --check --against voice.pack tests/expected/enus/voice.clm
```

Try changing the first 107% in a **copy** of the local rules to 109%.
The first query becomes 381 Hz and the second stays at 386 Hz. The
comparison should report a difference. The compiler emits ordinary
lookup tables, integer forms and checks computed from the bands.
The independent reference supplies the expected program, including
the original checks. `zig build check-rules` compares all five program
sections in each language.

For an audible test, build `-Dlangs=enus` in a disposable copy with
the 109% edit. Use `clarus-stage -L enus -v 2 --emit L5=points.tsv
-w voice.wav -- 'Take a walk.'` in each build. The edit changes eight
F1 targets, including 321 to 327 Hz and 374 to 381 Hz. Target times,
entry numbers, the L3 plan and the LE events stay identical.
Preset 1 gives the original samples and traces in both builds.

The measurements and output statistics describe the Clarus models at
`74a9578`. Their earlier provenance has not been independently verified.
The shared settings, curve notation and compiler were derived here from
those files. Converting a model to text does not establish its provenance.
Keep experimental changes separate from those historical measurements.
