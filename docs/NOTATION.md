# The pronunciation notation

A pronunciation annotation, `` `[.1hE.0lo] ``, writes how one word is to be said in the symbols of the language's own alphabet: its phonemes, its syllables, and its stress or tone marks. The notation serves both as user input (when annotations are enabled) and as the format printed by transcriptions (`clarus_engine_phonemize`, `clarus -t`; in the ECI layer `eciGeneratePhonemes` and `clarus-events -G`). This document describes the notation as implemented in `src/text/pron.c`, and `tests/vectors/pron/notations.tsv` exercises each named rule (`rule:NAME`) alongside `tests/vectors/pron/notations-own.tsv` (`self`).

A pronunciation is the text between the brackets. It is parsed in one of two modes: as typed by a user (`CLARUS_PRON_TYPED`, which is strict) and as printed by a report (`CLARUS_PRON_REPORT`, which also accepts report-only symbols and formatting). The rules below apply to typed input unless stated otherwise.

## What a form is made of

Each rule name below corresponds to the rule tags in `tests/vectors/pron/notations.tsv`.

**`characters`.** Only phoneme symbols, digits, the full stop (`.`), the underscore (`_`), quoted groups (`'...'`), and (in tone-stress languages) an optional leading `+` may stand between the brackets. Spaces, commas, hyphens, unmatched apostrophes, and empty brackets are refused.

**`symbols`.** A symbol is one character of the language's phoneme inventory, or a quoted group (next rule) naming a multi-character phoneme symbol. Unknown characters are refused, as is a lone colon (`:`), which only appears inside multi-character symbols. A consonant symbol may appear twice in a row. Syllabic consonants (such as English `N`, `L`, `H`, `R`) are flagged in the inventory as potential nuclei.

**`quoted-symbols`.** A multi-character symbol is written between apostrophes (`'aj'`, `'a~'`, `'oe'`). A quoted single character evaluates to that character. Languages with the `quoted-first` flag (the Englishes) fall back to the first character of a quoted group if the whole group is not a symbol; all other languages refuse unknown quoted groups. Unmatched apostrophes and empty `''` pairs are refused.

**`report-only-symbols`.** Some symbols in a language's inventory are marked `report-only` (`CLARUS_PHF_REPORT_ONLY`): they are emitted in phoneme reports but refused in user-typed annotations (`CLARUS_PRON_TYPED`).

## Digits

**`stress-digits`.** In standard stress languages, a digit sets the stress of the syllable it precedes: `0` for unstressed, `1` for primary stress, and `2` for secondary stress in languages with the `stress-2` flag (`enus`, `engb`, `dede`, `frfr`, `frca`, `fifi`, `ptbr`; not Spanish, Italian, or Polish). Any other digit is refused.

**`pitch-accent-digits`.** In Japanese (`pitch-accent`), `1` marks the accented mora and `2`..`9` behave like `0`.

**`no-digits`.** In Korean (`no-digits`), no stress or tone digits are allowed in annotations or emitted in reports.

**`tone-stress`.** In Mandarin Chinese (`zhcn`, `zhtw`, `tone-stress`), the bracket form may begin with `+` (reports always write `` `[+ ``), and each syllable may begin with a two-digit `<tone><stress>` pair immediately after `.` (or at the start of the word), where tone is `0`..`4` and stress is `0`..`3`; digits elsewhere in the syllable are refused.

**`digit-position`.** In standard stress and pitch-accent languages, a digit applies to the next nucleus written after it. If multiple digits precede one nucleus, the last wins; a digit after the last nucleus marks nothing and is ignored. The full stop before a digit may be omitted, and a digit may follow initial consonants as long as it precedes the syllable's nucleus.

**`digit-at-vowel`.** In the French languages (`stress-at-vowel`), the digit must stand directly before the nucleus it belongs to: a digit before a consonant, consecutive digits, a trailing digit, or a digit immediately followed by a full stop are refused.

## Syllables and marks

**`full-stops`.** A full stop ends a syllable. At the beginning or end of the brackets it bounds nothing, though a trailing full stop before `]` is preserved as `trailing_stop` for report formatting. Consecutive full stops collapse into one, except in languages with `strict-syllables` (German and Finnish), which refuse empty syllables and trailing syllables containing only a full stop and digits without a phoneme.

**`unmarked-forms`.** A form without digits or without full stops (or neither) is accepted with unmarked syllables, except where `needs-marks` requires them.

**`needs-marks`.** Brazilian Portuguese (`needs-primary`) refuses a multi-nucleus word with no `1` mark (a `1` after the last nucleus does not count). Finnish (`needs-bounds`) refuses a multi-nucleus word with no `1` mark whose final written syllable contains more than one nucleus. Single-syllable words require no mark.

**`nucleus-required`.** Typed forms require at least one nucleus symbol (`CLARUS_PHF_NUCLEUS`, exempting `pitch-accent` / script-converter rules as configured). A syllable may contain more than one nucleus, except under `strict-syllables`. A vowel flagged `second` (`CLARUS_PHF_SECOND`) directly after a syllable's nucleus acts as the second half of that nucleus rather than a new nucleus. In `strict-syllables` languages every written syllable needs a nucleus; elsewhere a nucleus-less syllable merges into its neighbour.

**`trailing-symbols`.** A symbol flagged `trailing` (such as Finnish diphthong second halves `I`, `U`, `Y`) is not a nucleus and may be typed only directly after a single-character non-trailing vowel (`short_vowel`) in the same written syllable, with no intervening digit or full stop. Report parsing does not enforce this constraint.

**`latent-consonant`.** In the French languages (`stress-at-vowel`), a liaison consonant spoken only before a vowel is marked with a trailing underscore (`_`) immediately after the final consonant phoneme of the word (with or without a preceding full stop). Reports preserve the trailing underscore.

## What a report prints

**`report-group`.** A phoneme report prints each word as one bracketed group: `` `[ `` (or `` `[+ `` for `tone-stress`), followed by each syllable prefixed by `.` (omitting the leading `.` when the preceding word ended in a nucleus-less consonant), and `]`. Stress digits appear at the head of each syllable (or immediately before the nucleus for `stress-at-vowel`, as `<tone><stress>` pairs for `tone-stress`, or omitted for `no-digits`). Multi-character symbols are wrapped in apostrophes. A report group printed by `clarus_pron_report` round-trips identically through `CLARUS_PRON_REPORT`, and groups using only typable symbols round-trip through `CLARUS_PRON_TYPED`.
