/*
 * lang/es/src/es.h -- shared interface for Castilian (eses) and Latin American (esus) Spanish.
 *
 * Organized across:
 *   reader.c   sentence boundaries, token segmentation, punctuation expansion, and spelling modes
 *   word.c     grapheme-to-phoneme conversion, syllabification, and lexical stress
 *   phrase.c   word classes, accent levels, intonational phrases, and cross-word sandhi
 *   num.c      cardinals, grouping marks, decimals, currency/signs, ordinals, times, and dates
 *   abbrev.c   acronyms, spelled tokens, abbreviations, and email/web addresses
 */
#ifndef CLARUS_LANG_ES_H
#define CLARUS_LANG_ES_H

#include "base/arena.h"
#include "base/base.h"
#include "text/front.h"
#include "text/pron.h"

/* Which Spanish is speaking: asked of the language's data, never of a global. */
typedef enum es_dialect { ES_CASTILIAN = 0, ES_LATAM = 1 } es_dialect;

static inline es_dialect es_dialect_of(const clarus_langdata *d)
{
    return (d != NULL && d->inv.facts != NULL && (d->inv.facts->id & 0xFFu) == 1u) ? ES_LATAM : ES_CASTILIAN;
}

/* Optional rule-toggle bitmask (ES_CONV_OFF=0 enables all standard rules in normal builds). */
#ifndef ES_CONV_OFF
#define ES_CONV_OFF 0u
#endif
enum {
    ES_CV_A1 = 1u << 0,     /* the unstressed function words: level -1 */
    ES_CV_A2 = 1u << 1,     /* the copulas, the auxiliary and the demonstratives: level 0 */
    ES_CV_A3 = 1u << 2,     /* a copula that begins its phrase: level 1 */
    ES_CV_B1 = 1u << 3,     /* a yes-no question: the word before the main accent gives its accent up */
    ES_CV_B2 = 1u << 4,     /* Castile: a comma phrase before a coordinator or subordinator is not raised */
    ES_CV_B3 = 1u << 5,     /* Castile: a comma phrase before a last phrase of one adverb in -mente is not raised */
    ES_CV_C1 = 1u << 6,     /* a one-syllable word at level -1 has no stress */
    ES_CV_C2 = 1u << 7,     /* Castile: a y that begins a word after a vowel is the y between vowels */
    ES_CV_D2 = 1u << 9,     /* a final y after a consonant is the vowel i */
    ES_CV_F1 = 1u << 10,    /* what the emphasis annotations do to the phrase */
    ES_CV_F3 = 1u << 11,    /* the name of a letter is a content word */
    ES_CV_G1 = 1u << 12,    /* Castile: a space groups the thousands */
    ES_CV_G2 = 1u << 13,    /* Castile: H.MM and HhMM are times */
    ES_CV_G4 = 1u << 15,    /* Castile: three groups of three digits are said digit by digit */
    ES_CV_G5 = 1u << 16,    /* Castile: eight digits that make a date are year, month, day */
    ES_CV_G7 = 1u << 18,    /* two years of four digits joined by a hyphen: a range, said with `a` */
    ES_CV_I1 = 1u << 19,    /* I, V, X and VI after a word with a capital are numerals */
    ES_CV_K1 = 1u << 20     /* the part of an e-mail address before the @ is said letter by letter */
};
#define ES_CONV(bit) ((ES_CONV_OFF & (unsigned)(bit)) == 0u)

/* The hooks of clarus_front_ops. */
int es_sentence_end(clarus_front *fe, const clarus_tok *tok, const clarus_tok *next);
int es_expand(clarus_front *fe, const clarus_tok *tok);
int es_phrase(clarus_front *fe, clarus_stretch *u);
int es_pronounce(clarus_front *fe, clarus_stretch *u, uint32_t word, const uint8_t *letters, size_t n,
                 const clarus_pron *given);
int es_sandhi(clarus_front *fe, clarus_stretch *u);
int es_char_name(clarus_front *fe, uint8_t ch, int mode, clarus_buf *out);

/* Readiness: 0, or CLARUS_E_DATA if the pack lacks a table or a code a part reads, or CLARUS_E_NOSYS for
   a part that is not written yet. */
int es_ready(const clarus_langdata *d);
int es_reader_ready(const clarus_langdata *d);
int es_words_ready(const clarus_langdata *d);
int es_pros_ready(const clarus_langdata *d);
int es_num_ready(const clarus_langdata *d);
int es_letters_ready(const clarus_langdata *d);

/* ---- word.c ------------------------------------------------------------------------------------ */

/* The pronunciation of one word of small letters (Windows-1252), as the inside of a report group
   (".1ka.0sa"), appended to *out. 0, or CLARUS_E_DATA for a word with no letter a reading can be made
   from. Pure: depends on the letters and the dialect only. */
int es_word_pron(es_dialect dia, const uint8_t *s, size_t n, clarus_buf *out);

/* ---- num.c -------------------------------------------------------------------------------------- */

/* Reads the number that begins s[0..n), the core of a token (or a piece of one), as a number, a time, a date
   or a sum of money, with what stands after it: emits the words and answers 1, with *used the bytes of s it
   took; 0 if none is read (nothing emitted); or a negative error. With `more` set it may take the tokens that
   follow as well (a group of digits after a space, a currency sign, AM): *consumed is how many, which the
   caller has to take in (clarus_front_consume) and write the marks of. */
int es_try_number(clarus_front *fe, const uint8_t *s, size_t n, bool more, size_t *used, unsigned *consumed);
/* A Roman numeral in capitals (II to XXXIX) read as an ordinal or a cardinal by what stands before it: 1, or 0 when the
   token is no numeral for the reader. */
int es_try_roman(clarus_front *fe, const uint8_t *s, size_t n);
const uint8_t *es_digit_word(const clarus_langdata *d, unsigned digit, size_t *len);

/* ---- abbrev.c ------------------------------------------------------------------------------------- */

/* Reads the letters s[0..n) as letter names when they are not a word (no vowel; capitals that no
   Spanish word could be; a lone capital): emits and sets *spelled; 0 and *spelled false otherwise. */
int es_try_letters(clarus_front *fe, const uint8_t *s, size_t n, bool *spelled);
/* The abbreviation dictionary (the CLDR's short names: months, days, units, currency codes), while it is on. */
int es_try_abbrev(clarus_front *fe, const uint8_t *s, size_t n, int adjacent_number);
const uint8_t *es_abbr_unit(clarus_front *fe, const uint8_t *s, size_t n, size_t *len);
bool es_abbr_has_stop(clarus_front *fe, const uint8_t *s, size_t n);
int es_spell_letters(clarus_front *fe, const uint8_t *s, size_t n);   /* name the letters one by one: 1 or an error */
bool es_is_initialism(const clarus_langdata *d, const uint8_t *s, size_t n);
int es_read_initialism(clarus_front *fe, const uint8_t *s, size_t n);

/* ---- reader.c ---------------------------------------------------------------------------------- */

/* The core of a token: where the marks and quotation marks in front of it end and where those behind it begin. */
void es_core(const uint8_t *s, uint32_t len, uint32_t *lead, uint32_t *cend);

/* Is the byte a letter / a digit / a capital letter of the language, and its small form. */
bool es_is_letter(const clarus_langdata *d, uint8_t b);
bool es_is_digit(const clarus_langdata *d, uint8_t b);
bool es_is_upper(const clarus_langdata *d, uint8_t b);
uint8_t es_lower(const clarus_langdata *d, uint8_t b);

#endif /* CLARUS_LANG_ES_H */
