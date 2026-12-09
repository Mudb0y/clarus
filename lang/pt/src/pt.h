/*
 * lang/pt/src/pt.h -- Brazilian Portuguese text analysis module interface.
 *
 * Implements the clarus_front_ops hooks (text/front.h) wired by lang/ptbr/src/lang_ptbr.c:
 *
 *   reader.c   sentence boundaries, punctuation, token scanning, character names
 *   word.c     grapheme-to-phoneme conversion, syllabification, and word stress
 *   phrase.c   word accent levels, prosodic phrasing, and across-word sandhi
 */
#ifndef CLARUS_LANG_PT_H
#define CLARUS_LANG_PT_H

#include "base/base.h"
#include "text/front.h"

/* Return CLARUS_E_DATA if the pack is not family 7 or lacks a required table or code, else 0. */
int pt_ready(const clarus_langdata *d);

/* ---- the hooks ---------------------------------------------------------------------------------- */

int pt_sentence_end(clarus_front *fe, const clarus_tok *tok, const clarus_tok *next);    /* reader.c */
int pt_expand(clarus_front *fe, const clarus_tok *tok);                               /* reader.c */
int pt_char_name(clarus_front *fe, uint8_t ch, int mode, clarus_buf *out);            /* reader.c */
int pt_phrase(clarus_front *fe, clarus_stretch *u);                                   /* phrase.c */
int pt_sandhi(clarus_front *fe, clarus_stretch *u);                                   /* phrase.c */
int pt_pronounce(clarus_front *fe, clarus_stretch *u, uint32_t word,                  /* word.c   */
                 const uint8_t *letters, size_t n, const clarus_pron *given);

/* ---- word.c ------------------------------------------------------------------------------------- */

enum {                          /* flags of pt_word_pron */
    PT_F_WEAK  = 1u << 0,       /* the word is a weak function word: a word of one syllable has no stress */
    PT_F_BARE  = 1u << 1,       /* orthography rules alone, without empirical vowel/stress adjustments */
    PT_F_NOSEC = 1u << 2,       /* no secondary stress                                                     */
    PT_F_FUNC  = 1u << 3        /* a function word of one syllable: its vowel is that of an unstressed one,
                                   whatever stress digit it carries                                         */
};

/* The pronunciation of a word given by its letters (the language's small letters in Windows-1252;
   anything else is passed over) appended to *out in the notation of text/pron.h, every syllable
   bounded and marked: ".1ga.0tu". 0, or CLARUS_E_DATA if the word has no vowel, or CLARUS_E_NOMEM. */
int pt_word_pron(const uint8_t *letters, size_t n, unsigned flags, clarus_buf *out);

/* How many syllables the word has by its letters (0 if it has no vowel). */
int pt_word_syllables(const uint8_t *letters, size_t n);

/* Return the letter index of the primary-stressed vowel (-1 if none) and whether it has a written accent. */
int pt_word_stress_pos(const uint8_t *letters, size_t n, int *marked);

#endif /* CLARUS_LANG_PT_H */
