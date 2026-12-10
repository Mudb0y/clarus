# Clarus for Linda

This add-on makes Clarus a voice in [Linda](https://github.com/getlinda/linda), the Linux port of NVDA. It loads Clarus's `libeci.so.1` and plays its speech through Linda's own audio output.

## Building

From the top of the Clarus checkout, with a C compiler and GNU Make:

```sh
python3 addon/linda/build.py
```

This runs `make lib` and writes `build/addon/clarus-<version>.nvda-addon`. To pack a library you built already, give it with `--lib build/release/libeci.so.1`. The add-on holds the library for the machine it was built on (`x86_64` or `aarch64`), and is about 40 MB, almost all of it language data.

## Installing

1. Open the `.nvda-addon` file with Linda, or use Install from external source in Linda's add-on store.
2. Restart Linda when it asks.
3. Press NVDA+Ctrl+S and choose Clarus as the synthesizer. Its settings are in the Speech settings (NVDA+Ctrl+V).

## Settings

- Voice: one of the 15 languages.
- Variant: the language's eight preset voices. Choosing one sets pitch, inflection, head size, roughness and breathiness to the preset's values.
- Rate, with rate boost for faster speech, pitch, inflection, volume, head size, roughness and breathiness.

Automatic language switching works between all 15 languages, with one exception: inside a single utterance, a switch between Mandarin Chinese and Taiwanese Mandarin is ignored, because the engine falls silent after one. Changing the voice between them works.
