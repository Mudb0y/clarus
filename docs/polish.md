# Polish voice 1

The default Polish voice uses the pitch and source characteristics of US English voice 1. The Polish reader still determines pronunciation, syllable stress, phrase boundaries and punctuation. The model accepts the usual speed and volume settings. Other presets and custom settings for pitch, pitch range, head size, gender, breathiness or roughness keep the original Polish model.

Try the same phrase with two endings at normal and faster speeds.

```sh
zig build -Dlangs=plpl -Doptimize=ReleaseSmall
zig-out/bin/clarus -L pl-PL -R 24000 -W -s 62 -o normal.wav -- 'Dziś pojedziemy nad morze. Dziś pojedziemy nad morze!'
zig-out/bin/clarus -L pl-PL -R 24000 -W -s 80 -o fast.wav -- 'Dziś pojedziemy nad morze. Dziś pojedziemy nad morze!'
```

## How it works

The code in `lang/plpl/model/` runs in the model layer. The engine realises one stretch of speech in advance, which lets it find the stressed vowel and the last voiced part of each phrase. A Polish-only build includes the acoustic sections it needs from the US pack. It exposes only the selected languages.

1. Predict durations for the Polish sounds and their nearest English equivalents. Match the overall phrase tempo, then blend the relative syllable lengths. Keep the selected rate and the Polish pause lengths. Realise a nasal closure where ę or ą precedes a stop in the same word.
2. Generate both sets of controls on the same 5 ms clock. Keep the US source, fit the lower resonances to Polish vowels and use Polish consonant transitions. A weak function word can change the pitch contour without changing the controls for articulation.
3. Align late pitch peaks with Polish stress. In statements the pitch starts falling near the stressed vowel. An exclamation lifts the earlier accents as well and makes a stronger turn on the stressed vowel. The last voiced vowel carries the end of the fall. Fast speech uses shorter accent windows.
4. For a word such as *pojedziemy*, check the voicing on both sides of *j* and throughout the Polish glide. If the English onset would interrupt voicing, bridge the gap with a shallow dip. This adjustment only affects voicing amplitude and never crosses a word boundary.

The stretch arena owns the prepared controls. The normal request schedule delivers them to both synthesisers and places events. The model itself computes in fixed point (`src/base/fxmath.h`), as the frame generator and synthesisers do, so the voice is the same in every build, the Linux kernel's and UEFI firmware's included. No reference recording, external file or scripting runtime is required.

## Checking the output

`tests/vectors/engine/t_polish.zig` checks voicing through *j*, the opening lift of an exclamation, the peak on *mo* and the fall through *rze* at two speeds. The Polish session in `tests/selfhash/` covers output samples and phoneme event offsets.

In a free run, L3 contains the retimed plan, L5 records the Polish model's underlying points, and L6 contains the final controls. Forcing stages in `clarus-stage` bypasses the blend so an experiment can still supply its own plan or points. Use `clarus-synth` to replay the final frames at the native sample rate.

```sh
zig-out/tools/clarus-stage -L plpl -s 62 --emit L6=frames.tsv -w original.wav -- 'Dziś pojedziemy nad morze!'
zig-out/tools/clarus-synth --check -o replay.wav frames.tsv
cmp original.wav replay.wav
```

## Reference measurements

The duration and spectral targets were tuned using aggregate measurements of annotated Polish speech from Krzysztof Marasek, Danijel Koržinek, Łukasz Brocki and Kamila Jankowska-Lorek (2020), [Clarin-PL Studio Corpus, EMU edition with updated phonetics](https://clarin-pl.eu/dspace/items/23e52012-83d6-486e-989a-5929f54058fe), CLARIN-PL Repository, [CC BY 3.0](https://creativecommons.org/licenses/by/3.0/). The measurements covered 399 sentences from 18 recording sessions. Tuning for voice 1 focused on seven sessions with lower median pitch. See the [attribution](../notices/clarin-pl.txt).
