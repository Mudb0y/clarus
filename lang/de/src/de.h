/*
 * lang/de/src/de.h -- internal interface for the German text-analysis modules (dede).
 *
 * Built on the shared front end (text/front.h), split across:
 *   reader.c   sentence boundaries and token expansion
 *   morph.c    morphological decomposition using the Trennmuster table (table/word-morph)
 *   word.c     grapheme-to-phoneme conversion, syllabification, and lexical stress
 *   phrase.c   word accent levels and intonational phrase planning
 *   num.c      cardinals, ordinals, dates, times, currency, units, and say-as formats
 *   token.c    acronyms, Roman numerals, abbreviations, hyphenated forms, and addresses
 *   symbol.c   letter, digit, and punctuation names and character-by-character spelling
 */
#ifndef CLARUS_LANG_DE_H
#define CLARUS_LANG_DE_H

#include <stdio.h>

#include "base/arena.h"
#include "base/base.h"
#include "text/front.h"
#include "text/dict.h"
#include "text/pron.h"

/* The volumes a name or an expansion is not looked up in again. */
#define DE_SKIP_DICT ((1u << CLARUS_DICT_MAIN) | (1u << CLARUS_DICT_ABBV))

/* ---- readiness ----------------------------------------------------------------------------- */

/* The `ready` hook: CLARUS_E_DATA if the pack is not a pack of a language of family 4 or lacks a
   table the analysis reads, else 0: every part of the text analysis is written. */
int de_ready(const clarus_langdata *d);

/* ---- the division of a word into parts (morph.c) ------------------------------------------- */

enum { DE_P_STEM = 0, DE_P_PRE = 1, DE_P_SUF = 2 };

enum { DE_MAX_WORD = 48, DE_MAX_PIECES = 24 };

typedef struct de_piece {
    uint8_t from, to;           /* the letters [from, to) of the word                              */
    uint8_t kind;               /* DE_P_*                                                          */
    uint8_t first;              /* the piece begins a part of a compound                           */
} de_piece;

typedef struct de_morph {
    de_piece piece[DE_MAX_PIECES];
    int      n;
} de_morph;

/* What the table says of a piece: in how many words of the word list it occurs as a stem, as a prefix
   and as a suffix; in how many a prefix it is the first piece; and, for a prefix, how many words begin
   with its letters (init) and, for a suffix, how many end with them (fin). */
typedef struct de_counts {
    uint32_t stem, pre, suf, first, init, fin;
} de_counts;

typedef bool (*de_lookup_fn)(const void *ctx, const uint8_t *piece, size_t n, de_counts *out);

/* Cost parameters for morphological splitting (de_morph_default provides standard weights). */
typedef struct de_morph_params {
    int unknown;                /* the cost of a letter no piece covers, in tenths                 */
    int piece;                  /* the cost of a piece                                             */
    int per_letter;             /* the cost of a known letter                                      */
    int frequency;              /* the saving for each unit of ln(count), in tenths                */
    int short_stem;             /* the extra cost of a stem of fewer than 3 letters                */
    int min_prefix_share;       /* a prefix must be a prefix in this share (per cent) of the words that begin with its letters */
} de_morph_params;

extern const de_morph_params de_morph_default;

/* The unstressed verbal prefixes shared by division and stress assignment. */
bool de_inseparable_prefix(const uint8_t *w, size_t n);

/* Divides w[0..n) (small letters) into pieces by the cheapest division. The division is a
   sequence of parts, a part being any number of prefixes, a stem and any number of suffixes; letters
   no piece covers are a stem of unknown form, which is a piece of kind DE_P_STEM too. Returns the
   number of pieces, or CLARUS_E_NOMEM (with out->n = 0). n over DE_MAX_WORD is a single unknown
   stem. */
int de_morph_split(de_lookup_fn lookup, const void *ctx, const de_morph_params *par,
                   const uint8_t *w, size_t n, de_morph *out);

/* The lookup over the language's pack ("table/word-morph"); ctx is the clarus_langdata. */
bool de_morph_pack_lookup(const void *ctx, const uint8_t *piece, size_t n, de_counts *out);

/* ---- one word's sounds (word.c) ------------------------------------------------------------ */

/* The report group of the word whose small letters are w[0..n): ".1tak", syllables with their stress
   digits, multi-character symbols between apostrophes, no backquote or bracket; appended to *out.
   The pieces come from the language's table. 0, or CLARUS_E_DATA when the word has no letters. */
enum {
    DE_WG_WEAK = 1,             /* the word is a function word at the weak level: a monosyllable is unstressed */
    DE_WG_CAP  = 2,             /* the word began with a capital letter: a noun (or the start of a sentence)   */
    DE_WG_FUNC = 4              /* the word is of a closed class (phrase.c): its vowel is as in an unstressed syllable */
};

/* Bitmask flags to toggle optional German pronunciation and phrasing rules (zero in normal builds). */
enum {
    DE_C_ACH_U = 1u << 0,       /* before ch only a u is long                                              */
    DE_C_FUNC_SHORT = 1u << 1,  /* a closed-class word of one syllable has a short vowel before one consonant */
    DE_C_PREFIX_SHORT = 1u << 2, /* the closed syllable of a prefix is short                               */
    DE_C_STOP_END = 1u << 3,    /* b, d or g before a final t or s is one consonant                        */
    DE_C_VERBAL_PREFIX = 1u << 6, /* uber- and hinter- do not bear the stress in a word that is not a noun */
    DE_C_PRONOMINAL = 1u << 7,  /* da- and wo- before a preposition are unstressed                         */
    DE_C_ISCH = 1u << 8,        /* the stress is on the syllable before -isch                              */
    DE_C_SCH_TWO = 1u << 9,     /* sch counts as two consonants for the length of the vowel before it      */
    DE_C_IG_SHORT = 1u << 10,   /* the i of -ig- before a vowel is short                                   */
    DE_C_FINAL_A = 1u << 11,    /* a final unstressed a is short                                           */
    DE_C_PREFIX_STEM = 1u << 13, /* an inseparable prefix needs a stem with a vowel: gehen, gebe, erste     */
    DE_C_ION_GLIDE = 1u << 14,  /* the i of -ion after a consonant is a glide: Million, Union             */
    DE_C_OPEN_A = 1u << 16,     /* an unstressed a before a consonant and an i, u, a or o is short (Nation, Natur)   */
    DE_C_LONG_AO = 1u << 17,    /* the closed syllable of an unstressed a, o or ä keeps its long vowel (-al, -am, -os) */
    DE_C_IA = 1u << 18,         /* the stress is on the i of -ia: Maria                                    */
    DE_C_ERD = 1u << 20,        /* e before rd is long: Erde, werden, Pferd                                */
    DE_C_MAL = 1u << 21,        /* -mal and -fach are a part of a compound of their own: einmal, einfach  */
    DE_C_COMMA_MORE = 1u << 22  /* a comma rises also before a preposition, reflexive, demonstrative, oblique pronoun */
};
extern unsigned de_conv_off;

int de_word_group(const clarus_langdata *L, const uint8_t *w, size_t n, unsigned flags, clarus_buf *out);

/* Produces the word's report group and a per-syllable trace table (S, source range, symbol, vowel letter,
   stress, and length class). */
int de_word_trace(const clarus_langdata *L, const uint8_t *letters, size_t n, unsigned flags, clarus_buf *group, clarus_buf *trace);

/* Whether the word (small letters) is a preposition, or of any closed class, of the table of phrase.c. */
bool de_is_function(const clarus_langdata *L, const uint8_t *s, size_t n);
bool de_is_preposition(const clarus_langdata *L, const uint8_t *s, size_t n);
bool de_is_function_word(const clarus_langdata *L, const uint8_t *s, size_t n);

/* ---- the reader and the numbers (reader.c, num.c) -------------------------------------------- */

bool de_is_upper(int c);                       /* a capital letter of Windows-1252                      */
int  de_lower(int c);                          /* the small letter of a letter of Windows-1252          */
bool de_is_opener(const clarus_langdata *L, const uint8_t *s, size_t n);
int  de_sentence_end(clarus_front *fe, const clarus_tok *tok, const clarus_tok *next);
int  de_expand(clarus_front *fe, const clarus_tok *tok);
bool de_ordinal_stop(const clarus_front *fe, const clarus_tok *tok, const clarus_tok *next);
/* The marks a token carries, as one break (reader.c). */
int  de_marks(clarus_front *fe, const uint8_t *p, uint32_t n);

/* Reads t as a number (digits, separators, decimals, a sign, a date, a time, a fraction, an amount, what
   follows the digits in the token) and emits its words: 1; 0 if it is not one. `stop`: bit 0, the full
   stop after the token is an ordinal's; bit 1, there is a full stop after it. It may consume the tokens that
   belong to the number (a currency, Uhr). */
int  de_try_number(clarus_front *fe, const clarus_tok *t, int stop);
/* de_try_number for a token read inside the reading of another number's token, depth levels down
   (de_read_run_depth); deep enough, it takes nothing, and the digits are spelled. */
int  de_try_number_depth(clarus_front *fe, const clarus_tok *t, int stop, int depth);
int  de_try_sign(clarus_front *fe, const clarus_tok *t);
int  de_say_cardinal(clarus_front *fe, const uint8_t *d, size_t n);
bool de_en_before(clarus_front *fe);
const char *de_ordinal_end(clarus_front *fe, const clarus_tok *next);
int  de_unit_token(clarus_front *fe, const clarus_tok *t, bool one);

/* ---- the pieces of a token, letters and marks (symbol.c, token.c) ------------------------------------- */

const uint8_t *de_cell(const clarus_langdata *L, const char *table, const void *key, size_t kn, uint32_t col, size_t *len);
bool de_is_letter(int c);
bool de_is_digit(int c);
int  de_base_letter(int c);
bool de_letter_name(const clarus_langdata *L, int c, const uint8_t **name, size_t *n);
bool de_mark_name(const clarus_langdata *L, int c, const uint8_t **name, size_t *n);
int  de_say_letter(clarus_front *fe, int c);
int  de_say_digit(clarus_front *fe, int c);
int  de_spell(clarus_front *fe, const uint8_t *s, size_t n);
int  de_say_mark(clarus_front *fe, int c);
int  de_say_mark_key(clarus_front *fe, const char *key);
int  de_char_name(clarus_front *fe, uint8_t ch, int mode, clarus_buf *out);
int  de_sandhi(clarus_front *fe, clarus_stretch *u);
int  de_read_letters(clarus_front *fe, const uint8_t *s, size_t n, bool before_digit);
int  de_read_run(clarus_front *fe, const uint8_t *s, size_t n);
int  de_read_run_as(clarus_front *fe, const uint8_t *s, size_t n, bool addr);
int  de_read_run_depth(clarus_front *fe, const uint8_t *s, size_t n, bool addr, int depth);
bool de_is_address(const uint8_t *s, size_t n);
bool de_dotted_initials(const uint8_t *s, size_t n);
bool de_roman_stop(const uint8_t *s, size_t n);
const uint8_t *de_abbreviation(const clarus_langdata *L, const uint8_t *s, size_t n, size_t *len);
int  de_say_as(clarus_front *fe, int kind, const uint8_t *txt, size_t n);

/* Phrase-level accent and intonation planning hook. */
int de_phrase(clarus_front *fe, clarus_stretch *u);

/* Word-level pronunciation hook. */
int de_pronounce(clarus_front *fe, clarus_stretch *u, uint32_t word, const uint8_t *letters, size_t n,
                 const clarus_pron *given);

#endif /* CLARUS_LANG_DE_H */
