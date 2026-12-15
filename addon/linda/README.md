# Clarus for Linda

This add-on makes Clarus a voice in [Linda](https://github.com/getlinda/linda), the Linux port of NVDA. It loads Clarus's `libeci.so.1` and plays its speech through Linda's own audio output.

## Building

From the top of the Clarus checkout, with Zig 0.17.1 and Python 3.10 or later, run the following command.

```sh
python3 addon/linda/build.py
```

This runs `zig build -Deci -Doptimize=ReleaseSmall` and writes `zig-out/linda/clarus-<version>.nvda-addon`. Use `--lib zig-out/lib/libeci.so.1` to package an existing build. The library determines the target architecture, either x86_64 or aarch64.

## Installing

1. Open the `.nvda-addon` file with Linda, or use Install from external source in Linda's add-on store.
2. Restart Linda when it asks.
3. Press NVDA+Ctrl+S and choose Clarus as the synthesizer. Its settings are in the Speech settings (NVDA+Ctrl+V).

## Settings

- Voice: one of the 15 languages.
- Variant: the language's eight preset voices. Choosing one sets pitch, inflection, head size, roughness and breathiness to the preset's values.
- Rate, with rate boost for faster speech, pitch, inflection, volume, head size, roughness and breathiness.

Automatic language switching works across all 15 languages, including switches between Mandarin Chinese and Taiwanese Mandarin in one utterance.

## Testing

Run `python3 -B tests/linda/driver.py zig-out/linda/clarus-0.1.0.nvda-addon` to exercise the packaged library and driver with the audio and notification stubs in this repository.
