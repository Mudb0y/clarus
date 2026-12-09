/*
 * lang/pl/src/pl.h -- internal interface for Polish text analysis.
 *
 * Hooked into the shared front end (text/front.h) via lang/plpl/src/lang_plpl.c:
 *
 *   pl_reader.c   sentences, marks, tokens, one-letter prepositions
 *   pl_word.c     letters to sounds, syllables, stress, letter names
 *   pl_sandhi.c   voicing across words
 *   pl_phrase.c   accents, nuclear words, questions, annotations
 *   pl_num.c      numbers
 */
#ifndef CLARUS_LANG_PL_H
#define CLARUS_LANG_PL_H

#include "base/base.h"
#include "text/front.h"
#include "text/pron.h"

/* The bytes of the engine's alphabet that hold the letters of Polish (lang/plpl/data/charset.tsv). */
enum {
    PL_A_OGONEK = 0x82, PL_C_ACUTE = 0x83, PL_E_OGONEK = 0x84, PL_L_STROKE = 0x86, PL_N_ACUTE = 0x87,
    PL_S_ACUTE = 0x88, PL_Z_ACUTE = 0x89, PL_Z_DOT = 0x8B, PL_O_ACUTE = 0xF3
};

/* ---- readiness ----------------------------------------------------------------------------- */

/* The `ready` hook: CLARUS_E_DATA if the pack is not a pack of a language of family 17 or lacks a table
   the text analysis reads, CLARUS_E_NOSYS while a part is a stub, else 0. */
int pl_ready(const clarus_langdata *d);

/* ---- the hooks of clarus_front_ops ------------------------------------------------------------ */

int pl_sentence_end(clarus_front *fe, const clarus_tok *tok, const clarus_tok *next);     /* pl_reader.c */
int pl_expand(clarus_front *fe, const clarus_tok *tok);                                /* pl_reader.c */
int pl_char_name(clarus_front *fe, uint8_t ch, int mode, clarus_buf *out);             /* pl_reader.c */
int pl_pronounce(clarus_front *fe, clarus_stretch *u, uint32_t word, const uint8_t *letters, size_t n,
                 const clarus_pron *given);                                          /* pl_word.c */
int pl_sandhi(clarus_front *fe, clarus_stretch *u);                                    /* pl_sandhi.c */
int pl_phrase(clarus_front *fe, clarus_stretch *u);                                    /* pl_phrase.c */

/* ---- what the parts share ------------------------------------------------------------------ */

/* A table of the pack by section name ("table/sym"), or NULL. */
const clarus_pk_table *pl_table(const clarus_langdata *d, const char *section, size_t *size);

/* What a character is called, from the pack: table/sym for a mark or a symbol, table/letter for a
   letter. 1 and the bytes appended to *out if it has a name, else 0. */
int pl_name_of(const clarus_langdata *d, uint8_t ch, bool letter, clarus_buf *out);

/* The letter of the alphabet (small, 8-bit) a letter of another language is read as: its base
   letter. A letter of Polish's own is itself. */
uint8_t pl_base_letter(const clarus_langdata *d, uint8_t b);

bool pl_is_vowel_letter(uint8_t b);                          /* a e i o u y and ó ą ę */
bool pl_has_vowel(const uint8_t *s, size_t n);               /* a spelling with a vowel letter in it */
size_t pl_count_syllables(const uint8_t *s, size_t n);       /* how many syllables the word will have */

/* Letter to sound, syllables and stress of one word of small letters (pl_word.c). The group is
   written as a report writes it inside its brackets (".1ma.0ma"), appended to *out. 0, or
   CLARUS_E_DATA for a word with no vowel: it has no syllable to carry a stress, and is spelled. */
int pl_word_group(const clarus_langdata *d, const uint8_t *s, size_t n, clarus_buf *out);

/* Ablation flags for optional word-rule conventions; the engine enables all of them (off == 0). */
enum {
    PLC_ONSET_GLIDE = 1u << 0, PLC_ONSET_LIQUID = 1u << 1, PLC_ONSET_SIBILANT = 1u << 2,
    PLC_NASAL_BARE = 1u << 3, PLC_AFFR_SZ = 1u << 4, PLC_AFFR_RZ = 1u << 5, PLC_FUSE = 1u << 6, PLC_PROG_TRIGGER = 1u << 7
};
int pl_word_group_off(const clarus_langdata *d, const uint8_t *s, size_t n, unsigned off, clarus_buf *out);

/* The unstressed words (pl_phrase.c): one-syllable prepositions and the conjunctions and particles
   a grammar of Polish calls proclitic. */
bool pl_is_weak_word(const clarus_langdata *d, const uint8_t *s, size_t n);

/* The word of a digit, appended to *out (pl_num.c): 1 if there is one. */
int pl_digit_word(const clarus_langdata *d, uint8_t digit, clarus_buf *out);

/* The number reader (pl_num.c): 1 if it took the token (words emitted), 0 to pass, or an error.
   prefix is the one-letter preposition that merges with the first word emitted, or NULL; off is how many tokens
   after the one `expand` was given the token stands (1 after a preposition that merged). */
int pl_try_number(clarus_front *fe, const clarus_tok *tok, const uint8_t *prefix, size_t nprefix, unsigned off);

/* The core of a token that is the symbol of a unit or of a currency after a number is said as the unit's or the
   currency's name for the count (pl_num.c): 1 if it was, else 0. */
int pl_try_unit(clarus_front *fe, const clarus_tok *tok);

/* An abbreviation CLDR gives (a day of the week or an era with its stop, a month after a day's number), said as its
   words: 1 if it was, else 0. pl_is_abbr_dot: the stop behind the token is the abbreviation's. */
int pl_try_abbr(clarus_front *fe, const clarus_tok *tok, const uint8_t *prefix, size_t nprefix);
bool pl_is_abbr_dot(const clarus_front *fe, const clarus_tok *tok);

/* Is the core of the token the name of a month in the genitive? (a day before it is an ordinal) */
bool pl_is_month_token(const clarus_front *fe, const clarus_tok *t);

/* The core of a token, [*a, *b): without the openers and quotation marks before it and the marks, brackets and
   quotation marks after it (pl_reader.c). */
void pl_tok_core(const clarus_tok *t, uint32_t *a, uint32_t *b);

#endif /* CLARUS_LANG_PL_H */
