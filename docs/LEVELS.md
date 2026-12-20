# Level files

Clarus's utterance pipeline can be inspected between any two of its stages. Each observable level has a plain-text serialization format implemented by `src/levels/` (`levels.h`, `unit.h`) and exposed by the developer tools (`tools/dev/clarus-stage.c`, `tools/dev/clarus-synth.c`, `tools/dev/clarus-resample.c`) and, with `-Deci`, the ECI event dumper (`cli/eci/clarus-events.c`). See [docs/DESIGN.md](DESIGN.md) section 2 for how these levels map to the pipeline stages.

## 1. Overview and common conventions

| Level | Holds | Format / representation | Read and written by |
|---|---|---|---|
| `L0` session | Caller sequence: language, defaults, settings, text, marks, utterance ends | Session file (`tests/corpus/*.cls`) or CLI arguments (section 2) | `clarus-events --session`, `clarus-stage --session` |
| `L1` items | Input after filtering and annotation lexing (`clarus_item`, `utt/ctl.h`) | Internal only (`--ssml=convert` prints filtered SSML text) | `src/text/input.c`, `src/ssml/` |
| `L2` report | Utterance phonemes in syllables with stress/tone and word boundaries | `phonemes` lines of an event file (section 7) | `clarus_lv_events_*`, `clarus-events -G` |
| `L3` plan, `L4` timing | Segments of each stretch (symbolic plan in `L3`, plus start/duration/pieces in `L4`) | Segment file (section 3) | `clarus_lv_segments_*`, `clarus-stage` |
| `L5` points | Every point appended to the 28 parameter tracks | Stream file (section 4) | `clarus_lv_streams_*`, `clarus-stage` |
| `L6` frames | Every call made to the formant synthesiser and every 62-column frame | Frame file (section 5) | `clarus_lv_frames_*`, `clarus-stage`, `clarus-synth` |
| `L7` samples | Raw 32-bit synthesiser samples and 16-bit PCM WAV output | Raw 32-bit LE stream or WAV file (section 6) | `clarus_lv_wav_header`, `clarus-synth`, `clarus-resample`, `clarus` |
| `LE` events | Every callback message with cumulative output sample offsets | Event file (section 7) | `clarus_lv_events_*`, `clarus_lv_event*`, `clarus-events`, `clarus-stage` |

**Text.** Every level file except `L7` is line-oriented text: lines terminated by `\n` (a preceding `\r` is dropped on input and never emitted), fields separated by single tabs (`\t`). A field never contains a tab, and lines never contain zero bytes.

**Numbers.** Whole decimal integers with optional leading `-`, no `+`, no leading zero (except `0`), and no `-0`. Readers reject any other integer spelling so round-trips remain exact.

**Empty fields.** In segment and stream files, an inapplicable or absent field is written as a single hyphen (`-`).

**Numbering.** Utterances count from `1`. Stretches, segments, frames, and points count from `0` **across the whole run** without resetting between stretches or utterances. Syllables, words, and phrases count from `0` within each stretch. An `clarus_stretch` in memory indexes its segments from `0` and stores `clarus_stretch.first_seg` as the run-wide base. Segment and point counts are 32-bit clean and may exceed 16 bits.

**Escaping.** Names and text fields hold bytes in the language's internal encoding. In segment and stream files, bytes below `0x20` or `>= 0x7F` are written `\xHH` in lowercase hex; the writer also escapes backslashes as `\x5c`, and readers reject malformed escape sequences. Event files support five additional shorthand escapes (section 7).

**Extension markers.** Level writers include identifying extension fields compatible with base schemas:

| File | Extension marker |
|---|---|
| Segment file | Trailing 48th column `clarus_carry` |
| Stream file | Trailing 10th column `clarus_rule` |
| Frame file | Second header line `# clarus=1` |
| Event file | None (headerless line stream) |

## 2. `L0`: a session

Because synthesiser noise-generator state and prosodic carry depend on prior calls on the same engine (`clarus_engine`, an `ECIHand`, or the core's `clarus_core`), reproducible runs are described as sessions rather than isolated strings. A session records the language, defaults, initial settings, and an ordered sequence of texts, index marks, mid-stream setting changes, dictionary edits, and utterance boundaries (`then`, `stop`, `reset`).

Both `cli/eci/clarus-events.c` (`-Deci`) and `tools/dev/clarus-stage.c` execute `.cls` session files via `--session FILE` (used by `tests/corpus/*.cls` and `tests/selfhash/t_twopaths.zig`), and accept equivalent command-line flags (`-L`, `-v`, `-s`, `-p`, `-P`, `-V`, `-g`, `-H`, `--roughness`, `--breathiness`, `-r`, `-R`, `-W`, `-A`, `-B`, `-D`, `-t`, `-i`, `-S`, `--vset`, `-n`, `--stop`, `--reset`).

## 3. `L3` and `L4`: the segment file

One tab-separated header row followed by one row per segment in time order. A segment is the span handed to the frame generator in one request; segments tile `[0, stretch_duration)` without gaps or overlaps.

`clarus_lv_segments_open` / `clarus_lv_segments_next` accept 31 columns (core plan/timing columns), 47 columns (adding `pieces`, pause metadata, character counts, 9 working voice columns, and `w_accent2`), or all 48 columns (adding `clarus_carry`). `clarus_lv_segments_header` / `clarus_lv_segments_row` always write all 48 columns. Files with any other column count, ordering, or extra column names (such as a hypothetical `w_work`) are rejected.

### 3.1 Columns

In the right-hand column below, `seg` refers to `clarus_seg`, `syl`/`word`/`phrase` to `clarus_syl`/`clarus_word`/`clarus_phrase`, `brk` to `clarus_break`, and `voice` to `clarus_voice_state` (`src/utt/utt.h`).

| # | Column | Meaning | Struct member |
|---|---|---|---|
| 1 | `utt` | Utterance number, from 1 | `clarus_stretch.utt` |
| 2 | `stretch` | Stretch number, from 0 over the run | `clarus_stretch.index` |
| 3 | `seg` | Segment number, from 0 over the run | `first_seg + index` |
| 4 | `sound` | Sound name (`_` for pause) | `seg.sound` via inventory |
| 5 | `start_ms` | Segment start time on stretch clock | `seg.start` |
| 6 | `dur_ms` | Segment total duration | `seg.dur` |
| 7 | `lead_ms` | Lead duration preceding own span | `seg.lead` |
| 8 | `frame` | Index of first frame in segment | passed to writer |
| 9 | `frames` | Number of frames in segment (may be `0`) | passed to writer |
| 10 | `onset` | `h`, `glottal`, `hh` (Finnish doubled-h), or `-` | `seg.onset` |
| 11 | `of` | Phoneme symbol, `inserted`, or `-` | `seg.of` |
| 12 | `stress` | `0`, `1`, or `2`; `-` for pause | `seg.stress` |
| 13 | `syll` | Syllable index within stretch; `-` for pause | `seg.syl` |
| 14 | `syll_stress` | `0`, `1`, or `2` | `syl.stress` |
| 15 | `syll_pos` | `first`, `mid`, `last`, or `only` | `seg.syl_pos` |
| 16 | `word` | Word index within stretch; `-` for pause | `seg.word` |
| 17 | `word_pos` | `first`, `mid`, `last`, or `only` | `seg.word_pos` |
| 18 | `w_accent` | Word accent level code | `word.accent` |
| 19 | `w_type` | Word type code | `word.type` |
| 20 | `w_step` | Word step code | `word.step` |
| 21 | `w_emph` | Word emphasis code | `word.emph` |
| 22 | `w_break` | Word break strength | `word.brk` |
| 23 | `phrase` | Phrase index within stretch; `-` for inter-phrase pause | `seg.phrase` |
| 24 | `phrase_pos` | `first`, `mid`, `last`, or `only` | `seg.phrase_pos` |
| 25 | `p_type` | Phrase type code | `phrase.type` |
| 26 | `p_nuclear` | Phrase nuclear code | `phrase.nuclear` |
| 27 | `p_phrase` | Phrase tone code | `phrase.tone` |
| 28 | `p_boundary` | Phrase boundary code | `phrase.boundary` |
| 29 | `p_break` | Phrase break strength | `phrase.brk` |
| 30 | `flush` | `1` if setup changed and pending frames flushed first | `seg.flush` |
| 31 | `final` | `1` on the last segment of a stretch | `seg.final` |
| 32 | `pieces` | Sub-segment piece durations (3.2) | `seg.lead`, `fold`, `tail`, `dur` |
| 33 | `pause` | For pauses: `boundary`, `annotation`, or `voice`; else `-` | `brk.pause` |
| 34 | `pause_ms` | Nominal boundary/annotation pause length before speed scaling; `-` for `voice` or sound | `brk.ms` |
| 35 | `pause_text` | Mark or annotation text at the pause (`\x2d` if literally `-`); else `-` | `brk.text` |
| 36 | `chars` | Cumulative input byte/char count to end of word/pause; else `-` | `word.chars`, `brk.chars` |
| 37 | `chars_src` | Cumulative caller-encoding char count (converter languages); else `-` | `word.chars_src`, `brk.chars_src` |
| 38 | `v_gender` | Working voice parameters over the sound (3.4); `-` for pauses | `voice.work[0]` |
| 39 | `v_head` | Working head size | `voice.work[1]` |
| 40 | `v_pitch` | Working pitch (tenths of a Hz) | `voice.work[2]` |
| 41 | `v_range` | Working pitch range | `voice.work[3]` |
| 42 | `v_rough` | Working roughness | `voice.work[4]` |
| 43 | `v_breath` | Working breathiness | `voice.work[5]` |
| 44 | `v_speed` | Working speed (per cent) | `voice.work[6]` |
| 45 | `v_gain` | Working gain (per cent) | `voice.work[7]` |
| 46 | `v_volume` | Working volume (per cent or fraction) | `voice.work[8]` |
| 47 | `w_accent2` | Secondary word level (`0` written as `-`) | `word.accent2` |
| 48 | `clarus_carry` | Prosodic carry state (`0..3`); `-` for pauses | `word.carry` |

Language-specific category numbers (`w_accent`, `w_type`, `p_type`, etc.) are mapped via each language's `codes` / `codes-core` data tables rather than hard-coded in C (`src/utt/utt.h`).

When reading with a language's `clarus_langdata`, sound names are resolved against its inventory (unknown names fail). With `L == NULL` or an empty inventory, `clarus_lv_segments_next` assigns sequential IDs on first appearance (`_` is always sound `0`), and `clarus_lv_segments_lang` returns those names for round-tripping. Writing with no inventory prints `#<id>`.

### 3.2 `pieces`

Piece lengths in milliseconds, joined by `+`, summing to `dur_ms`. A segment has 0, 1, or 2 lead pieces summing to `lead_ms`, followed by 1 or 2 own-span pieces (or 0 own-span pieces when `dur_ms == lead_ms`, such as French `R`/`?` or Castilian `J`).

| Segment shape | `pieces` | Stretch fields |
|---|---|---|
| Single lead + single own span | `30+152` | `lead` 30, `dur` 182 |
| Lead + own span with stop release | `15+80+15` | `lead` 15, `tail` 15, `dur` 110 |
| No lead | `50` | `lead` 0, `dur` 50 |
| Two-piece lead + own span | `32+33+224` | `lead` 65, `fold` 32, `dur` 289 |

If an input file contains `^` markers inside a piece (denoting zero-length F0-target cuts such as `19^61`), the reader adds across `^` and the writer emits no `^`. Two-piece leads are accepted regardless of `onset`. Readers reject mismatched sums, more than two pieces in lead or own span, or zero-length `fold`/`tail` components that cannot be represented distinctly.

### 3.3 Rebuilding stretches from rows

`clarus_lv_segments_next` builds an `clarus_stretch` passing `clarus_stretch_check` with `CLARUS_CHK_TIMED | CLARUS_CHK_FROM_FILE`:

- **Segments:** All parsed segment fields, marked timed with final leads.
- **Syllables, words, and phrases:** Contiguous indices starting from `0` with consistent metadata across rows of the same unit.
- **Cross-word linked syllables:** In French/Canadian French liaison, a syllable may start with a word-final consonant (`clarus_seg.link` set on linked segments) and end in the next word; a word whose segments all link forward has `nsyl == 0`.
- **Breaks:** Each pause row creates an `clarus_break` in order (`clarus_word.brk_before` / `nbrk_before`, or the closing break at the end of a stretch).
- **Voice states:** One `clarus_voice_state` per contiguous run of matching working voice parameters (pauses inherit the preceding sound's voice, or the stretch's first voice).
- **Carry:** Loaded from `clarus_carry` when present (48-column files).

Files lacking detail columns (31-column format) omit `fold`/`tail`, break kinds, and voice states (suitable for comparison, not forced execution). `frame` and `frames` are exposed via `clarus_lv_segments_cols`.

### 3.4 Working voice columns

In standard 5 ms languages, all nine working voice columns are integers. In `later-lineage` 1 ms languages (`fifi`, `ptbr`, `kokr`, `zhcn`, `zhtw`; `CLARUS_LF_LATER_LINEAGE`), `v_pitch` and `v_volume` are decimal fractions (`1189.15`; `2.02` vs `202`) with at most four decimal places and no trailing zeros, stored internally scaled by `10000` (`CLARUS_VW_FRAC` with `clarus_voice_state.frac` set). When no `clarus_langdata` is provided, the reader infers fractional mode from decimal points or `v_volume` values in `1..99`.

### 3.5 Reader errors

Readers reject wrong field counts, malformed numbers, unknown `onset`/`*_pos`/`pause` values, unknown sound or phoneme names, pauses carrying word/syllable/voice fields (or sounds carrying pause fields), `voice` pauses with a length (or other pauses without one), zero `w_accent2`, `lead_ms > dur_ms`, invalid `pieces`, non-monotonic unit numbers, or `pause_text` exceeding 23 bytes. `clarus_lv_segments_where` returns a human-readable line and reason.

### Phoneme decisions

In a default developer build, `clarus-stage --emit phones=FILE`
writes a tab-separated trace of live segment VM decisions. Use it
with `--emit L3=PLAN`. Forced plans skip these decisions. The
[phoneme viewer](SEGMENTS.md#from-speech-to-the-source) reads both
files automatically.

Each row starts with `utt`, `stretch`, the stretch-local `phone`
index and `first_seg`, the next global segment number before this
answer. A silent phone consumes no segment. The `kind` and `decision`
fields give the instruction offset or one-based clause number from
`clarus-datac --explain segments/seg`. The comma-separated `record`
contains the number of sounds, then one triple per sound giving
its sound ID, source phoneme and onset with link bit. These are the
VM results before any cross-word carry adjustment. The remaining
columns are the named `realise` features at that moment. This trace
adds no data to installed packs or to the library.

## 4. `L5`: the stream file

One header row followed by one row per point appended to any of the 28 parameter tracks, in append order.

| # | Column | Meaning | Struct member |
|---|---|---|---|
| 1 | `utt` | Utterance number, from 1 | `clarus_stretch.utt` |
| 2 | `stretch` | Stretch number, from 0 over the run | `clarus_stretch.index` |
| 3 | `point` | Point row number, from 0 over the run | passed to writer |
| 4 | `time_ms` | Point time on the stretch clock | `clarus_point.t` |
| 5 | `param` | Driven track name | `clarus_point.track` |
| 6 | `value` | Target value in parameter units | `clarus_point.v` |
| 7 | `seg` | First segment requested after appending (`-` if none left in stretch) | `first_seg + clarus_point.seg` |
| 8 | `seg_at` | Segment spanning `time_ms` (`-` if none) | computed |
| 9 | `kind` | `point`, `hold`, or `refused` | `clarus_point.kind` |
| 10 | `clarus_rule` | Model entry index that generated the point | `clarus_point.rule` |

`param` must be one of the 28 driven frame parameters: `F0 AV OQ TL FL DI AH AF`, `F1`–`F5`, `B1`–`B5`, `FNP FNZ FTP FTZ`, `A1F`–`A5F`, and `AB`. `seg_at` assigns boundary time `t` to the segment satisfying `start_ms < t <= start_ms + dur_ms` (and `t == 0` to the first segment via `clarus_lv_seg_at`).

`hold` rows record synthetic values inserted by the frame generator across a flush boundary; `refused` rows record points rejected by track ordering rules. `clarus_lv_streams_read` reads 9- or 10-column stream files and returns run-wide 32-bit `seg` and `seg_at` (`CLARUS_LV_NONE` for `-`).

### Height inputs for a recorded F0 point

The stage driver can write a second file alongside L5. Use
`--emit heights=heights.tsv` during free pitch prediction. The
[pitch inspector](HEIGHTS.md#finding-pitch-points-in-a-recording)
reads both files. A forced pitch stream skips these decisions.

The first six fields are `utt`, `stretch`, `seg`, `rank`, `height` and
`source`. Use the first four as the key. The segment is the syllable's
first segment or the pause itself. Rank starts at zero and follows
target order even if the height queries run backwards. The height is
the model's integer answer before the conversion to hertz.

* For `ranked`, the remaining columns use the pitch names in the header.
  They include the point count, next height and accent kind at the
  instant the program ran. The ordinary `features` file records the
  earlier syllable inputs.
* A later row with the same key and a `law-` name replaces the ranked
  answer. It carries the two accent input layouts, eight integers
  followed by 32 integers. The compiler's `--explain` accepts this
  comma-separated sequence as `trace=...` for a height table and reads
  the layout declared by that table. Authored rules use named fields.

Requesting this trace runs every available ranked prediction, including
ones that playback can skip. A ranked row's `h_next` comes from the
next ranked answer even if an [accent](ACCENTS.md#when-a-ranked-height-still-matters)
later takes its place.

The build enables this trace only in the stage drivers. It adds no
fields to L5, the packed programs or the public interface.

## 5. `L6`: the frame file

Records every synthesiser operation and frame in chronological order: a `#` head block, one column header row, and a body.

**Head block:**

```text
# format=<CLARUS_LV_FRAMES_FORMAT>
# clarus=1
# SR=11025
# NF=5
# RS=8
# GV=-5
# GH=6
# GF=0
# G0=4
# OS=0
# time_scale=100
# volume=202
```

The first line specifies the format identifier (`CLARUS_LV_FRAMES_FORMAT` in `src/levels/levels.h`). `# clarus=1` identifies Clarus-emitted files. The ten settings give the initial `configure` parameters (sample rate Hz, formant count, noise seed, voicing/aspiration/frication/overall gains in dB, output selector, time scale %) and initial volume (if any synthesiser call occurred; an empty head with none of the ten sets `clarus_lv_frames_has_settings` to `false`). Partial setting sets or duplicates are rejected. Other `#` lines without conflicts are treated as comments.

**Column header row:** `frame`, `offset`, `length` (optional for hand-written 62-column files), followed by all 62 frame parameters (`src/seam/frame.h`) in exact order:

```text
UI F0 AV OQ TL FL DI AH AF F1 B1 DF1 DB1 F2 B2 F3 B3 F4 B4 F5 B5 F6 B6 F7 B7 F8 B8
FNP BNP FNZ BNZ FTP BTP FTZ BTZ A1F A2F A3F A4F A5F A6F A7F A8F AB
B1F B2F B3F B4F B5F B6F B7F B8F ANV A1V A2V A3V A4V A5V A6V A7V A8V ATV
```

**Body lines:** Non-`#` lines are 62-column (or 65-column with `frame`, `offset`, `length`) frame rows. Lines beginning with `#` are control directives:

| Directive | Meaning | `clarus_lv_frames_next` |
|---|---|---|
| `# configure SR=… NF=… RS=… GV=… GH=… GF=… G0=… OS=… time_scale=…` | Reconfigure synthesiser (subsets allowed in hand-written files) | `CLARUS_FL_CONFIGURE` (`clarus_lv_frameinfo.named`) |
| `# open` | Open synthesiser run | `CLARUS_FL_OPEN` |
| `# close` | Close synthesiser run | `CLARUS_FL_CLOSE` |
| `# volume=N` | Set volume multiplier | `CLARUS_FL_VOLUME` |
| `# create` | Recreate synthesiser state | `CLARUS_FL_CREATE` |
| `# utterance=K wave_rate=R wave_samples=N wave=direct\|converted` | Utterance audio summary | `CLARUS_FL_UTTERANCE` |
| `## ...` or blank line | Commentary | skipped |

## 6. `L7`: samples

Two binary representations:

- **Raw 32-bit synthesiser stream (`--raw32`):** Headerless signed 32-bit little-endian integers at the synthesiser's native rate (`8000` or `11025` Hz); frame `k` accounts for `length` samples starting at `offset`.
- **16-bit PCM WAV:** Canonical 44-byte RIFF/WAVE PCM mono header (`clarus_lv_wav_header`), little-endian 16-bit samples. At native rates (`8000`, `11025` Hz), samples are the low 16 bits of the 32-bit synthesiser output wrapped without clipping; at raised rates (`11026`–`48000` Hz), samples are produced and clipped by `src/resample/`.

## 7. `LE` and `L2`: the event file

Headerless lines recording callback messages in delivery order. Column 1 is cumulative output samples delivered prior to the message (at the utterance's output rate); column 2 is the event kind:

| Kind | Trigger | Remaining tab-separated fields | `clarus_lv_evline` |
|---|---|---|---|
| `phoneme` | `eciPhonemeIndexReply` | Sound name; `0x` + 8-hex-digit language ID; 8 mouth bytes (`0..255`) | `text`, `language`, `mouth` |
| `index` | `eciIndexReply` | Index integer | `value` |
| `string` | `eciStringIndexReply` | Mark name | `text` |
| `audio` | `eciAudioIndexReply` | Audio mark name | `text` |
| `word` | `eciWordIndexReply` | Message parameter | `value` |
| `phonemes` | `eciPhonemeBuffer` (`L2`) | Phoneme report fragment | `text` |
| `waveform` | `eciWaveformBuffer` (with `--waveform`) | Sample count in buffer | `value` |
| `message` | Any other message | Message ID; parameter | `value`, `value2` |
| `filtered` | Filtered SSML text | Converted text | `text` |
| `end` | Utterance boundary | Utterance number (from 1); sample rate Hz | `value`, `value2` |

**Escaping.** In text fields, `\`, `\t`, `\n`, `\r`, `\b`, and any byte `< 0x20` or `>= 0x7F` (rendered as `\xHH` lowercase hex) are escaped; spaces are literal, and `\x00` / unknown escapes are rejected.

**`L2` phoneme report.** Concatenating all `phonemes` fields within an utterance produces the full utterance phoneme report in the notation of [docs/NOTATION.md](NOTATION.md). `src/levels/unit.c` (`clarus_lv_unit_next`) aligns that report with a segment file to construct pre-realisation stretches.

## 8. Verification

`zig build test` verifies `src/levels` through round-trip and negative tests in `tests/unit/t_levels_*.c`, `tests/unit/t_unit_next.c`, `tests/vectors/levels/t_utt_invariants.zig`, and the dual-path library-vs-driver comparison in `tests/selfhash/t_twopaths.zig` (`clarus-events` vs `clarus-stage` across `tests/corpus/*.cls`, with `-Deci`); `tests/api/t_parity.c` holds `libclarus` to the same sessions.
