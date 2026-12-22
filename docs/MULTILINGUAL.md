# Multilingual speech checks

The comparison starts at `ed0b2c2`, which includes the US English work. Polish and US English serve as controls. Apple Eloquence on Linux provides a reference for the other 13 packs. The measurements describe similarity to this reference. A native speaker still needs to judge whether a reading sounds natural and is intelligible at the speed they use.

## Listening to two Clarus builds

Run the following command with the two installation directories. Each must include `tools/clarus-stage`.

```sh
python3 -B tools/dev/compare_navigation.py before after --out listening
```

Each language gets a WAV file containing four pairs, with the old version first in each pair. The text covers a word on its own, the old man's greeting and a network announcement at speed 50 and again at 110. Use `--language ja-JP` to choose one pack. The index lists the start offsets and lengths in samples at 11,025 Hz. The tool checks that the new build actually speeds up. It needs no reference library.

## Pronunciation and short prompts

The word column counts exact matches on a separate slice of a frequency list. The prompt column counts exact matches on 20 sentences and 12 navigation prompts per pack, separate from the development prompts. Both columns compare the complete sequence of bracketed pronunciations, preserving word boundaries, stress, tone and syllable markings. They ignore outer control codes, whitespace and punctuation outside those brackets. A single accent or grouping difference can cost a match. This metric cannot be interpreted as a percentage of words a listener understands.

Pitch and duration use the same 32 prompts at speed 50. Lower errors are closer to the reference. All columns show original → updated Clarus.

| Pack | Word matches | Words scored | Prompt matches out of 32 | Pitch error (semitones) | Duration error (ms) |
| --- | ---: | ---: | ---: | ---: | ---: |
| en-GB | 854 → 856 | 1000 | 22 → 24 | 0.56 → 0.56 | 23.2 → 20.4 |
| de-DE | 758 → 784 | 1000 | 13 → 15 | 0.62 → 0.58 | 36.3 → 35.5 |
| es-ES | 897 → 992 | 1000 | 25 → 32 | 0.17 → 0.16 | 9.3 → 8.0 |
| es-MX | 895 → 989 | 1000 | 25 → 32 | 0.20 → 0.19 | 14.0 → 12.6 |
| fr-FR | 870 → 906 | 1000 | 18 → 24 | 0.93 → 0.82 | 40.0 → 33.2 |
| fr-CA | 411 → 885 | 1000 | 5 → 24 | 0.89 → 0.79 | 61.7 → 76.6 |
| it-IT | 845 → 855 | 1000 | 16 → 22 | 0.48 → 0.45 | 25.3 → 24.3 |
| pt-BR | 891 → 906 | 1000 | 19 → 23 | 0.47 → 0.48 | 37.2 → 37.5 |
| fi-FI | 976 → 985 | 1000 | 30 → 30 | 0.52 → 0.50 | 51.4 → 52.2 |
| ja-JP | 777 → 784 | 999 | 10 → 15 | 2.56 → 0.73 | 76.7 → 72.2 |
| ko-KR | 974 → 977 | 999 | 2 → 28 | 1.58 → 0.79 | 196.6 → 82.6 |
| zh-CN | 670 → 675 | 996 | 6 → 6 | 0.67 → 0.66 | 45.0 → 43.9 |
| zh-TW | 663 → 668 | 996 | 6 → 6 | 0.76 → 0.75 | 42.2 → 42.5 |

## Additional check after the last code change

Ten more prompts per language covered the clipboard, language selection, empty documents, headphones, offline printers, restarting, missed calls, opening a tab, failed updates and incoming messages. They had no overlap with the earlier prompts. At speed 50 the number of exact matches rose from 48 to 76 out of 130 and mean pitch error fell from 0.80 to 0.56 semitones. At speed 110 mean absolute duration error fell from 159 to 12 ms. Most of the timing improvement came from restoring speed control in the Mandarin packs. None of the 13 packs lost exact matches on these ten prompts, though the counts were unchanged for British English, Italian and both Mandarin packs.

## What changed

- **Mandarin and Taiwanese Mandarin** now apply voice and rate commands before speech, keep cursor marks in order and start at the requested pitch. For 43 prompts at speed 110, mean absolute duration error fell from 1,061 to 21 ms and from 1,064 to 23 ms respectively. The two packs also keep lexical tones in common words such as 设置 and 設置.
- **Japanese** continues the pitch fall across the phrase. The previous exponential lookup stopped near the top of the curve. Polite endings, minute counters, percentages and isolated kana have new coverage. Voice 1 starts at speed 50 and pitch range 35.
- **Korean** groups ordinary Hangul separated by a single space for pronunciation and stress. Punctuation, dictionary readings and numeric expressions keep their boundaries. The engine still speaks numbers and pauses at punctuation even where the reference skips them.
- **French and Canadian French** give isolated function words a voiced nucleus and stress final pronouns. Canadian French has revised vowel length, falling contours and a voice 1 baseline of 65. Both Japanese and Canadian French apply the same measured settings when selecting voice 1 inline.
- **Castilian and Mexican Spanish** keep the preceding s with its syllable in clusters such as the one in “estás”. **Italian** separates stressed vowels in hiatus and corrects stress in interface words. **Brazilian Portuguese** covers the nasal diphthong in “muito”, secondary stress in adverbs and consonants in words such as “próximo”.
- **British English** adjusts question accents and vowel and plural rules. **German** corrects vowel length, stress and common endings. **Finnish** marks secondary stress at compound boundaries including “hakutulokset”.

## How to interpret the measurements

The local run used ECI at 11,025 Hz, mono, signed 16-bit. The matched voice used head size 50, baseline 65, fluctuation 30, volume 92 and speed 50 or 110. Fresh voices were checked separately. For pitch, Praat sampled every 10 ms. Frequencies outside 68–310 Hz were discarded. Voiced samples were interpolated to 100 positions between the first and last samples with absolute value above 125. The pitch error is the mean absolute difference in semitones at those positions, using only utterances with usable contours for all three engines. All 416 short prompts qualified. Duration error uses the absolute difference in active spans, including internal pauses.

The source words came from wordfreq 3.1.1 filtered for length and encoding, with OpenCC conversion for traditional Chinese. Every fourth entry was set aside before tuning. The separate lists contained up to 1,000 entries per pack. Missing reference pronunciations were excluded, including Mandarin reference timeouts on 化 and 转化 or 轉化. The prompts and short reading passages were written for this comparison. The samples were inspected during development and do not constitute a blind listening trial.

The run also measured 550 individually spoken words per pack. Of 7,150 recordings, 313 had an active RMS level below 600 in the original build while the reference exceeded 1,200. All 313 exceeded 1,200 after the changes. Affected words included “quatre”, “vous”, そう, 你 and 我. The Japanese length mark ー alone remained silent in both engines.

## Remaining differences

Mandarin grouping and neutral tones still diverge, and fast speech can obscure pitch tracking. Japanese long vowels, counters and accent placement still need native review. Korean passage timing is sensitive to punctuation. The four Korean passages averaged 1.36 seconds of absolute timing difference at speed 50, down from 2.20 seconds, while pitch error rose slightly from 2.31 to 2.36 semitones. Canadian French short prompts gained pitch accuracy but their duration error increased. German compound stress, Finnish long vowels and British vowel variants remain useful listening checks.

An exact report can still produce weak speech. The ECI tests check actual sample levels and speed changes. The Mandarin unit tests also verify 24 cursor marks around one word. Both Polish and US English matched the baseline byte for byte on all 866 audio runs and all 4,866 speech reports per control pack. There is no Apple Polish reference in this comparison.
