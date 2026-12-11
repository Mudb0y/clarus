# Speech Dispatcher

`sd_clarus` is an output module for Speech Dispatcher over Clarus's public ECI interface, allowing Linux screen readers (Orca, Emacspeak, BRLTTY, speakup, and others) to speak through Clarus. It calls only `include/eci.h` and `libeci.so.1`, keeps one engine instance for the lifetime of the module process, and sends audio buffers back to the Speech Dispatcher server via the module protocol (`module_tts_output_server`); it does not open any audio device directly.

## Build

The module links against Speech Dispatcher's installed module library (`libspeechd_module` and `spd_module_main.h`), copying none of Speech Dispatcher into this repository. Inside `nix develop`, Speech Dispatcher's development files are already available; elsewhere, install the `speech-dispatcher` development package so that `pkg-config --exists speech-dispatcher` succeeds. Then:

```sh
make                        # builds build/release/libeci.so.1
make speechd                # or: speechd/build.sh build/release
```

This produces `build/release/sd_clarus`. `make check` also runs `tests/speechd/t_module.sh`, which skips cleanly when `speech-dispatcher` development headers/libraries are not installed.

Note on `spd_audio.h`: `spd_module_main.h` includes `<spd_audio.h>`, which some distributions (including the Nix package) do not install separately. `speechd/build.sh` writes a one-line shim under `build/<config>/speechd/include/spd_audio.h` that includes `<spd_audio_plugin.h>` (providing `AudioTrack` and `AudioFormat`). Where a system already provides `spd_audio.h`, the shim delegates cleanly to `spd_audio_plugin.h`.

## Install and enable

1. Place `sd_clarus` and `libeci.so.1` together in a directory where Speech Dispatcher looks for modules, such as `~/.local/libexec/speech-dispatcher-modules/` (or the system `libexec/speech-dispatcher-modules/`). `sd_clarus` sets `$ORIGIN` as its rpath, so keeping `libeci.so.1` beside it allows the dynamic linker to find it without modifying `ld.so.conf`.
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

- **Messages and SSML.** Speech Dispatcher sends SSML; `sd_clarus` reads text, `<mark name="..."/>`, and `<break time="..."/>` (`ms` / `s` / `strength`), decodes XML entities, and ignores other markup. Input not starting with `<speak>` is treated as plain text. Characters outside a language's encoding (Windows-1252 for Western European languages; UTF-8 for Polish) are replaced by spaces; Japanese text is forwarded as received.
- **Characters and keys.** `CHAR` speaks a letter or digit by its name (`eciTextMode` `1`) and other characters by mark name (`eciTextMode` `2`); a space speaks the localized word for "space". `KEY` speaks words of the key name (for example `control_a` as "control" followed by the letter). Sound icons are spoken as their name.
- **Index marks and audio.** Each `<mark>` is queued with `eciInsertIndex` and reported back (`700`) when the synthesis stream reaches it, synchronized with 2,048-sample audio events sent to the server.
- **Stop and pause.** `STOP` cancels the engine and reports `703 STOP` within a few milliseconds. `PAUSE` continues to the next internal `__spd_...` mark and stops right after it with `704 PAUSE` (or acts as stop if no `__spd_` mark remains), allowing Speech Dispatcher to resume from that mark.
- **Languages.** `sd_clarus.c` maps all 15 RFC 1766 language tags (`en-US`, `en-GB`, `de-DE`, `es-ES`, `es-MX`, `fr-FR`, `fr-CA`, `it-IT`, `pl-PL`, `ja-JP`, `fi-FI`, `pt-BR`, `ko-KR`, `zh-CN`, `zh-TW`) to ECI dialect IDs, also resolving regional variants such as `en-AU`/`en-NZ`/`en-IE`/`en-IN`/`en-ZA` to `en-GB` and Americas Spanish (`es-*` other than `es-ES`) to `es-MX`, and falling back by primary subtag. Unsupported language tags return `301 ERROR CANT SPEAK`. (All 15 languages are built into `libeci`; see `clarus -L list`.)

### Settings mapping

Settings are applied on voice `0` at the start of each message after copying the selected preset onto voice `0`:

| Server setting | Engine mapping |
|---|---|
| `voice` (voice type) | Preset mapping: `male1`→1, `male2`→4, `male3`→5, `female1`→2, `female2`→6, `female3`→7, `child_male`→3, `child_female`→3 |
| `synthesis_voice` | Voice list name `<tag>-<preset>` (e.g. `en-us-adult-female-1`); overrides `voice` and `language` |
| `rate` (`-100..100`) | Linear mapping around the preset speed: `0` at `-100`, preset default at `0`, `SpeedMax` (default `200`) at `+100` |
| `pitch` (`-100..100`) | Pitch baseline: `0` at `-100`, preset default at `0`, `100` at `+100` |
| `pitch_range` (`-100..100`) | Pitch fluctuation: mapped the same way around preset default |
| `volume` (`-100..100`) | Volume: `0` at `-100`, half preset default at `0`, preset default at `+100` |
| `spelling_mode` | `on` enables `eciTextMode` `1` (or `2` when `punctuation_mode` is `all`) |
| `punctuation_mode` | `all`, `most`, `some`: names marks inline using `` `ts2 `` and restores base mode, preserving punctuation inside words/numbers (`don't`, `3.5`) |
| `cap_let_recogn` | `spell` prefixes uppercase letters during spelling/`CHAR` with the localized word for "capital" (`en`, `de`, `fr`, `es`, `it`, `pt`, `pl`, `fi`); `icon` behaves like `none` |

Annotations are enabled (`eciInputType` `1`) internally so the module can switch text modes; literal backquotes in user text are escaped as `` `  `` (backquote + space) so they are spoken literally rather than parsed as annotations.

### Configuration file (`clarus.conf`)

Optional, one `Key Value` setting per line, `#` for comments. Unknown keys are ignored.

| Setting | Meaning |
|---|---|
| `SampleRate N` | Output sample rate code `0`..`6` or Hz (`eciSampleRate`); defaults to engine default (`11025` Hz) |
| `SpeedMax N` | Engine speed (`50`..`250`, default `200`) corresponding to server rate `+100` |
| `Wideband 1` | Requests `eciWideband` (note: wideband synthesis is currently unimplemented in `libeci`) |
| `Clarity N` | Consonant clarity (`eciClarity`, `0`..`2`): `0` normal (default), `1` disables US `?N` glottalization, cross-word flapping, and weak `/h/`-drop, `2` also disables word-internal flapping (useful at very high speaking speeds) |

## Limitations

Audio always flows through the Speech Dispatcher server (`audio_output_method` is accepted and ignored). Custom `punctuation_some` character lists, audio sound icons, and user dictionary loading are not implemented in `sd_clarus`.

## Tests

`tests/speechd/t_module.sh` builds `sd_clarus` and `tests/speechd/driver.c` (a standalone server-side protocol harness using pipes, requiring no running server or sound device) and verifies the handshake, voice listing, index marks, sample-for-sample agreement with `clarus`, `STOP`/`PAUSE`, rate/pitch/range/volume/voice mapping, unknown-language errors, `CHAR`/`KEY`, spelling/punctuation modes, and configuration parsing. Because the engine carries synthesiser noise-generator state and prosodic carry across utterances on the same instance, each comparison runs on the first utterance of a fresh session.
