# Speech Dispatcher

`sd_clarus` is an output module for Speech Dispatcher over Clarus's public C interface, allowing Linux screen readers (Orca, Emacspeak, BRLTTY, speakup, and others) to speak through Clarus. It calls only `include/clarus.h` and `libclarus.so.1`, keeps one engine for the lifetime of the module process, synthesises on the module's own thread, and sends audio back to the Speech Dispatcher server via the module protocol (`module_tts_output_server`); it does not open any audio device directly.

## Build

The module links against Speech Dispatcher's installed module library (`libspeechd_module` and `spd_module_main.h`), copying none of Speech Dispatcher into this repository. Install the `speech-dispatcher` development package (Debian's `libspeechd-dev` and `libspeechd-module0`), and name the installation it is under with `-Dspeechd=PREFIX`: the build looks for the headers in `PREFIX/include/speech-dispatcher/` and for `libspeechd_module.so` in `PREFIX/lib/` or `PREFIX/lib/ARCH-linux-gnu/`. Then:

```sh
zig build                          # builds zig-out/lib/libclarus.so.1
zig build speechd -Dspeechd=/usr   # builds the module
```

This produces `zig-out/libexec/speech-dispatcher-modules/sd_clarus`. `zig build test -Dspeechd=/usr` also runs `tests/speechd/t_module.zig`; without `-Dspeechd`, and on any system but Linux, it skips.

Note on `spd_audio.h`: `spd_module_main.h` includes `<spd_audio.h>`, which some distributions do not install separately. The build gives the module a one-line stand-in for it that includes `<spd_audio_plugin.h>` (providing `AudioTrack` and `AudioFormat`).

## Install from a Linux package

The Linux packages of the nightly release (and of `zig build dist` for Linux) carry `sd_clarus` built for any distribution with glibc 2.28 or later, for x86-64 and ARM64. It needs Speech Dispatcher 0.12 or later, whose module library (`libspeechd_module.so.0`) it links against. `sudo clarus/install` puts it where `pkg-config --variable=modulebindir speech-dispatcher` says Speech Dispatcher keeps its modules (or else the usual directory that already holds them), with the library under `/usr/local`, and leaves Speech Dispatcher's configuration alone: Speech Dispatcher picks the module up by itself when it next starts. Its settings (below) are optional; [speechd/clarus.conf](../speechd/clarus.conf) is a commented sample. See [packaging/LINUX.md](../packaging/LINUX.md).

## Install and enable a module you built

1. Place `sd_clarus` and `libclarus.so.1` together in a directory where Speech Dispatcher looks for modules, such as `~/.local/libexec/speech-dispatcher-modules/` (or the system `libexec/speech-dispatcher-modules/`). `sd_clarus` has `$ORIGIN` and `$ORIGIN/../../lib` as its rpath, so keeping `libclarus.so.1` beside it allows the dynamic linker to find it without modifying `ld.so.conf`.
2. Create an `clarus.conf` file in your Speech Dispatcher `modules/` configuration directory (`~/.config/speech-dispatcher/modules/` or `/etc/speech-dispatcher/modules/`). It may be empty if you want defaults. Speech Dispatcher invokes the module as `sd_clarus /path/to/clarus.conf`.
3. Register the module in `~/.config/speech-dispatcher/speechd.conf`:

   ```text
   AddModule "clarus" "sd_clarus" "clarus.conf"
   DefaultModule clarus
   ```

   Restart Speech Dispatcher (`speech-dispatcher --spawn`, or restart your session). To use Clarus only for a single language, use `LanguageDefaultModule "en" "clarus"`.
4. Verify with `spd-say`:
   - `spd-say -o clarus -w "Hello world"`
   - `spd-say -o clarus -L` (lists voices)
   - `spd-say -o clarus -t female1 -r 50 "Faster"`

## Module behaviour

- **Messages and SSML.** Speech Dispatcher sends SSML; `sd_clarus` reads text, `<mark name="..."/>`, and `<break time="..."/>` (`ms` / `s` / `strength`), decodes XML entities, and ignores other markup. Input not starting with `<speak>` is treated as plain text. Text reaches the engine as UTF-8. For the Western European languages, characters outside Windows-1252 are replaced by spaces; Polish, Japanese, Chinese and Korean text is forwarded as received. Bytes that are not UTF-8 become spaces.
- **Characters and keys.** `CHAR` speaks a letter or digit by its name (`CLARUS_TEXT_SPELL`) and other characters by mark name (`CLARUS_TEXT_SPELL_ALL`); a space speaks the localized word for "space". `KEY` speaks words of the key name (for example `control_a` as "control" followed by the letter). Sound icons are spoken as their name.
- **Index marks and audio.** Each `<mark>` is pushed with `clarus_engine_push_mark` and reported back (`700`) when the synthesis stream reaches it: the audio before the mark is sent to the server before the report, and the audio after it after.
- **Stop and pause.** Between the engine's events the module reads the server's commands. `STOP` abandons the utterance (the event handler returns `CLARUS_STOP`) and reports `703 STOP` within a few milliseconds. `PAUSE` continues to the next internal `__spd_...` mark and stops right after it with `704 PAUSE` (or acts as stop if no `__spd_` mark remains), allowing Speech Dispatcher to resume from that mark.
- **Languages.** The server's language is looked up with `clarus_language_find`, which knows the 15 BCP 47 tags of the build (`en-US`, `en-GB`, `de-DE`, `es-ES`, `es-MX`, `fr-FR`, `fr-CA`, `it-IT`, `pl-PL`, `ja-JP`, `fi-FI`, `pt-BR`, `ko-KR`, `zh-CN`, `zh-TW`), resolves regional variants to their nearest relative (`en-AU`/`en-NZ`/`en-IE`/`en-IN`/`en-ZA` to `en-GB`, Latin American Spanish to `es-MX`, `pt-PT` to `pt-BR`, `zh-HK` and `zh-Hant` to `zh-TW`, ...), and falls back by primary subtag. Unsupported language tags return `301 ERROR CANT SPEAK`. See `clarus -L list`.

### Settings mapping

At the start of each message the module selects the voice (`clarus_engine_set_voice`), then applies the server's settings about that voice's own values:

| Server setting | Engine mapping |
|---|---|
| `voice` (voice type) | The language's voices, by position: `male1`→1, `male2`→4, `male3`→5, `female1`→2, `female2`→6, `female3`→7, `child_male`→3, `child_female`→3 |
| `synthesis_voice` | Voice list name `<tag>-<voice id>` (e.g. `en-US-adult-female-1`, case ignored); overrides `voice` and `language` |
| `rate` (`-100..100`) | `CLARUS_PARAM_RATE`, linear around the voice's rate: `0` at `-100`, the voice's rate at `0`, `SpeedMax` (default `200`) at `+100` |
| `pitch` (`-100..100`) | `CLARUS_PARAM_PITCH`: `0` at `-100`, the voice's pitch at `0`, `100` at `+100` |
| `pitch_range` (`-100..100`) | `CLARUS_PARAM_PITCH_RANGE`, mapped the same way around the voice's range |
| `volume` (`-100..100`) | `CLARUS_PARAM_VOLUME`: `0` at `-100`, half the voice's volume at `0`, the voice's volume at `+100` |
| `spelling_mode` | `on` sets `CLARUS_PARAM_TEXT_MODE` to `CLARUS_TEXT_SPELL` (or `CLARUS_TEXT_SPELL_ALL` when `punctuation_mode` is `all`) |
| `punctuation_mode` | `all`, `most`, `some`: names marks inline using `` `ts2 `` and restores base mode, preserving punctuation inside words/numbers (`don't`, `3.5`) |
| `cap_let_recogn` | `spell` prefixes uppercase letters during spelling/`CHAR` with the localized word for "capital" (`en`, `de`, `fr`, `es`, `it`, `pt`, `pl`, `fi`); `icon` behaves like `none` |

Text is pushed with `CLARUS_INPUT_ANNOTATIONS` so the module can switch text modes; literal backquotes in user text are escaped as `` `  `` (backquote + space) so they are spoken literally rather than parsed as annotations.

### Configuration file (`clarus.conf`)

Optional, one `Key Value` setting per line, `#` for comments. Unknown keys are ignored.

| Setting | Meaning |
|---|---|
| `SampleRate N` | Output sample rate in Hz (`CLARUS_PARAM_SAMPLE_RATE`: `8000`, or `11025`..`48000`); the old ECI codes `0`..`6` are still read as `8000`, `11025`, `22050`, `16000`, `32000`, `44100`, `48000`. Defaults to `11025` Hz |
| `SpeedMax N` | Engine speed (`50`..`250`, default `200`) corresponding to server rate `+100` |
| `Wideband 1` | `CLARUS_PARAM_WIDEBAND`: at sample rates above `11025` Hz, a companion synthesiser adds the band the 11,025 Hz synthesiser does not make |
| `Clarity N` | Consonant clarity (`CLARUS_PARAM_CLARITY`, `0`..`2`): `0` normal (default), `1` disables US `?N` glottalization, cross-word flapping, and weak `/h/`-drop, `2` also disables word-internal flapping (useful at very high speaking speeds) |

## Limitations

Audio always flows through the Speech Dispatcher server (`audio_output_method` is accepted and ignored). Custom `punctuation_some` character lists, audio sound icons, and user dictionary loading are not implemented in `sd_clarus`.

## Tests

`tests/speechd/t_module.zig` drives the build's `sd_clarus` with `tests/speechd/driver.c` (a standalone server-side protocol harness using pipes, requiring no running server or sound device) and verifies the handshake, voice listing, index marks, sample-for-sample agreement with `clarus`, `STOP`/`PAUSE`, rate/pitch/range/volume/voice mapping, unknown-language errors, `CHAR`/`KEY`, spelling/punctuation modes, and configuration parsing. Because the engine carries synthesiser noise-generator state and prosodic carry across utterances on the same instance, each comparison runs on the first utterance of a fresh session.
