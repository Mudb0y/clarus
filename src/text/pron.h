/*
 * text/pron.h -- the pronunciation notation and the phoneme report.
 *
 * Pronunciation syntax: phonemes of the language's alphabet, a full stop for a syllable boundary,
 * a digit for stress, multi-character symbols between apostrophes. Users supply it in
 * pronunciation annotations, dictionaries and the lexicon hold it, and the phoneme report
 * (eciGeneratePhonemes) emits it so that emitted text parses back identically. Language-specific
 * rules (valid stress digits, digit position, boundary requirements) live in pack/schema.h
 * CLARUS_LF_* flags.
 *
 * The parser enforces symbol validity and structural acceptance rules, returning the parsed
 * phonemes, written boundaries (syl[], bounded), and written stress digits (mark[]). It does not
 * syllabify or invent unwritten stress; those belong to the language's word-level analysis (for
 * instance, US English may move a consonant across a written boundary while German preserves
 * written boundaries, and languages split adjacent vowels within one written syllable).
 *
 * Layer 4. Pure functions.
 */
#ifndef CLARUS_PRON_H
#define CLARUS_PRON_H

#include "base/arena.h"
#include "base/base.h"
#include "lang/langdata.h"
#include "utt/utt.h"

#define CLARUS_PRON_UNMARKED 0xFFu     /* a syllable whose stress digit was not written */

typedef struct clarus_pron_syl {
    uint16_t phone0, nphone;        /* into clarus_pron.phone                                         */
    uint8_t  stress;                /* 0, 1, 2, 3, or CLARUS_PRON_UNMARKED: the digit written for the
                                       syllable's nucleus (its first, if it was written with more
                                       than one), wherever in the pronunciation the digit stood   */
    uint8_t  tone;                  /* lexical tone 0..4 (CLARUS_LF_TONE_STRESS) or 0                 */
} clarus_pron_syl;

/* A parsed pronunciation of one word. Unwritten boundaries and stress digits are left for the
   language's word-level analysis to supply.

   An clarus_pron points into the arena it was parsed in and lives as long as that arena: it is a
   working form and never a payload. What travels in a control item (CLARUS_C_PRON, utt/ctl.h) and in
   a dictionary translation is the pronunciation's text, which is parsed where it is used. */
typedef struct clarus_pron {
    const uint16_t     *phone;      /* phoneme ids                                                 */
    const clarus_pron_syl *syl;        /* syllables as written: the runs of phonemes between full
                                       stops; one syllable if no boundary was written. A run may
                                       hold several nuclei, or none where the language allows it  */
    uint16_t nphone, nsyl;
    uint8_t  bounded;               /* 1 if a full stop was written between two phonemes. (One
                                       before the first or after the last is no boundary: German
                                       stresses `[.tata] as it does `[tata] and not as `[ta.ta].) */
    uint8_t  trailing_stop;         /* 1 if a full stop stood directly before the closing bracket:
                                       it also ends the sentence                                   */
    uint8_t  marked;                /* 1 if a digit was written for at least one nucleus           */
    uint8_t  latent;                /* 1 if the last phoneme was written with an underscore after
                                       it: a latent liaison consonant (French)                     */
    const uint8_t      *mark;       /* one entry a phoneme: for a nucleus the digit written for it
                                       (0, 1, 2) or CLARUS_PRON_UNMARKED; CLARUS_PRON_UNMARKED for every
                                       other phoneme. A digit belongs to the first nucleus written
                                       after it, across full stops too, and the last digit before a
                                       nucleus is the one that counts; a digit with no nucleus
                                       after it is dropped. (In US English: `[ta1.ta.ta.ta] stresses
                                       the second syllable, `[1t2a.ta.ta.ta] gives the first a 2,
                                       `[tata1] is `[tata].)                                      */
} clarus_pron;

/* How a pronunciation is read. */
enum {
    CLARUS_PRON_TYPED = 0,     /* user annotation: only typed symbols allowed by the language and full
                               validation rules                                                    */
    CLARUS_PRON_REPORT = 1     /* phoneme report group: accepts every inventory symbol including
                               report-only ones, skipping structural refusals                      */
};

/*
 * Parses the inside of a pronunciation, s[0..n) (without the backquote-bracket and the closing
 * bracket), in language L's notation. Returns 1 and fills *out (allocated in `a`); 0 if the
 * language refuses it (an unknown symbol, a space, a stress digit the language does not have, a
 * syllable with no nucleus, an empty body ...: the annotation is then read aloud as text); or a
 * negative error.
 *
 * Refusal cases (see pron.c header for language nuances): empty body or no phoneme; unknown
 * symbol; unmatched apostrophe, empty quoted group, or invalid quoted group (languages with
 * CLARUS_LF_QUOTED_FIRST accept the first character); output-only symbol; unsupported stress digit
 * (only 0 and 1, plus 2 with CLARUS_LF_STRESS_2; with CLARUS_LF_PITCH_ACCENT any digit is taken and all
 * except 1 count as 0); no nucleus in the word. With CLARUS_LF_STRESS_AT_VOWEL: digit not directly
 * before a nucleus, or underscore anywhere except after a final consonant; without it: no
 * any underscore. With CLARUS_LF_STRICT_SYLS a doubled full stop and a written syllable with no
 * nucleus. With CLARUS_LF_NEEDS_BOUNDS a last written syllable of more than one nucleus in a word
 * with no nucleus marked 1. With CLARUS_LF_NEEDS_PRIMARY more than one nucleus and none marked 1.
 */
int clarus_pron_parse(const clarus_langdata *L, const uint8_t *s, size_t n, clarus_pron *out, clarus_arena *a);

/* The same with the way of reading named: clarus_pron_parse is this with CLARUS_PRON_TYPED. */
int clarus_pron_parse_as(const clarus_langdata *L, int how, const uint8_t *s, size_t n, clarus_pron *out,
                      clarus_arena *a);

/* Appends one word of a stretch as a fully marked group, as a report prints it: backquote,
   bracket, every syllable opened by a full stop with its stress digit (or the language's own
   placement), every multi-character symbol between apostrophes, closing bracket.

   With CLARUS_LF_STRESS_AT_VOWEL the digit stands before the syllable's nucleus and a syllable
   without one has no digit; a phone flagged CLARUS_PH_LATENT is followed by an underscore; with
   CLARUS_LF_PITCH_ACCENT a syllable whose tone is set prints 1. A word that follows one whose last
   syllable has no nucleus opens without its full stop: that consonant is the onset of its first
   syllable (e.g. French `[.l0e.z_]`2 `[0a.m1i]). Reading the group back with CLARUS_PRON_REPORT
   gives the word's phones, syllables and digits again. */
int clarus_pron_print(const clarus_langdata *L, const clarus_stretch *s, uint32_t word, clarus_buf *out);

/*
 * The shared report writer: emits the whole stretch as text in the language's encoding -- for each
 * word its emphasis mark where the level is not 1, its group, the punctuation that followed it;
 * pause, phrase-tone and accent-shape annotations echoed where they stood; and the spacing the
 * language's flags request. A language whose report departs from this supplies its own
 * (clarus_lang_ops.report).
 *
 * What it prints, and from which fields of the stretch:
 *
 *   before a word    an echo for each control item of the word's span (ctl0, nctl), in order: a
 *                    space, a backquote and `p` with the number of an CLARUS_C_PAUSE, `a` with the
 *                    letter of an CLARUS_C_ACCENT_SHAPE, or one to three per cent signs for an
 *                    CLARUS_C_PHRASE_TONE (the deeper fall, value 4, is not echoed). Every other
 *                    kind prints nothing.
 *   the word         with CLARUS_LF_SPACE_GROUPS a space; then, where level is not 1, a backquote,
 *                    the level (00 for -1) and a space; then the group of clarus_pron_print.
 *   after it         clarus_word.after. Items that stood before that punctuation are echoed before
 *                    it; see below.
 *   at the end       an echo for each control item after the last word (tail_ctl0, ntail_ctl).
 *
 * The text analysis that builds the stretch must therefore leave pause, accent-shape and
 * phrase-tone items in the span of the word they precede. Nothing is written between stretches:
 * the report of an utterance is the reports of its stretches joined.
 *
 * Whether control items stood before punctuation is inferred from two stretch fields: a
 * phrase-tone item that became its phrase's final tone stood before the mark (that is the only
 * place it takes effect); and a pause annotation stood before the mark if its break comes before
 * or replaces the first inter-phrase break after the word (pause annotations before a mark
 * replace the mark's own pause).
 */
int clarus_report_write(const clarus_langdata *L, const clarus_stretch *s, clarus_buf *out);

/* ---- reading a report -------------------------------------------------------------------------- */

typedef enum clarus_report_kind {
    CLARUS_RK_END = 0,
    CLARUS_RK_WORD,            /* a pronunciation group                                               */
    CLARUS_RK_PUNCT,           /* the punctuation printed after a word                                */
    CLARUS_RK_ECHO             /* an echoed pause, accent-shape or phrase-tone annotation             */
} clarus_report_kind;

typedef struct clarus_report_item {
    uint8_t        kind;    /* clarus_report_kind                                                     */
    int8_t         level;   /* a word: the emphasis mark printed before it, as clarus_word.level
                               (-1 for `00; 1 where none was printed)                              */
    uint8_t        headless;/* a word whose opening is missing from the report: a word following a
                               comma with no space drops its backquote, bracket, full stop and
                               leading digit. text is the remaining body, and its first syllable's
                               digit is unknown                                                    */
    uint8_t        reserved;
    const uint8_t *text;    /* a word: the inside of its group; punctuation: the marks; an echo:
                               the annotation after its backquote. Points into the report          */
    size_t         len;
} clarus_report_item;

/*
 * The next item of the report s[0..n) at or after *pos, which is advanced past it. Spaces and
 * backspaces between items are skipped. Returns 1 and *it, 0 at the end of the report, or
 * CLARUS_E_DATA for malformed report text (unclosed group, trailing backquote not starting a valid
 * echo).
 *
 * The same in every language: what differs between languages is inside a group, and that is
 * clarus_pron_parse_as with CLARUS_PRON_REPORT.
 */
int clarus_report_next(const uint8_t *s, size_t n, size_t *pos, clarus_report_item *it);

#endif /* CLARUS_PRON_H */
