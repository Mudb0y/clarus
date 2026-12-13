/*
 * lang/en/src/word.h -- English word-level phoneme representation, syllabification, and dialect
 * phonology interface (internal to lang/en/src).
 */
#ifndef CLARUS_LANG_EN_WORD_H
#define CLARUS_LANG_EN_WORD_H

#include "en.h"

enum { EN_W_MAX = 128 };            /* phonemes of one word: a longer word is cut there          */
enum { EN_W_CONS = 0xFF };          /* the stress field of a phoneme that is no nucleus          */

typedef struct en_wp {
    uint8_t  ph[EN_W_MAX];          /* symbols                                                   */
    uint8_t  st[EN_W_MAX];          /* stress digit 0, 1, 2 of a nucleus; EN_W_CONS otherwise    */
    uint8_t  syl[EN_W_MAX];         /* 1 where a syllable begins (en_wp_syllabify)               */
    uint8_t  part[EN_W_MAX];        /* 1 where a part of the word begins: a prefix, the second
                                       word of a compound, an ending of its own syllable         */
    uint8_t  join[EN_W_MAX];        /* 1 on a nucleus that stands in the syllable of the nucleus
                                       before it, with nothing between: the second vowel of a
                                       British centring diphthong (Ix, Ex, Ux, Yx, Wx)            */
    int      n;
} en_wp;

/* Phonological and lexical-preference adjustment flags (all enabled during normal synthesis). */
enum en_conv {
    EN_CV_SYNCOPE   = 1u << 5,      /* the lexicon's reading with an unstressed vowel after the
                                       primary and a consonant left out, where it has one        */
    EN_CV_ER_E      = 1u << 1,      /* stressed E before r is e                                  */
    EN_CV_IR_I      = 1u << 2,      /* stressed I before r is i                                  */
    EN_CV_ING       = 1u << 3,      /* unstressed X before G is I (-ing)                         */
    EN_CV_X_CLOSED  = 1u << 4,      /* unstressed x closed by a coronal (n t d J z; s but in a
                                       final -us) is X                                           */
    EN_CV_R_V       = 1u << 6,      /* unstressed R before a vowel and before the primary is x,
                                       and the r begins the next syllable                        */
    EN_CV_VR        = 1u << 7,      /* unstressed R after Y, in a word written with -ire-, at the
                                       end or before a consonant, is r closing the syllable      */
    EN_CV_LR_CODA   = 1u << 8,      /* l or r between a stressed and an unstressed vowel closes
                                       the stressed syllable                                     */
    EN_CV_ONSET_NY  = 1u << 9,      /* n y may begin a syllable inside a word                    */
    EN_CV_NO_SM     = 1u << 10,     /* s m does not begin a syllable inside a word               */
    EN_CV_INIT_2    = 1u << 11,     /* an unstressed full vowel in the first syllable, before the
                                       primary, takes secondary stress                           */
    EN_CV_UN        = 1u << 12,     /* the prefix un- is H with secondary stress                 */
    EN_CV_X_SPELLED = 1u << 13,     /* an unstressed x that is not the last vowel and is written i, e,
                                       u or y is X (Flemming and Johnson 2007)                    */
    EN_CV_AO_SPELLED = 1u << 14,    /* a stressed a written au, aw, ough or of is c (the vowel of
                                       caught, saw, thought, off)                                */
    EN_CV_PREFIX_RED = 1u << 15,    /* the first vowel of a word written with a Latinate prefix and a
                                       consonant after it (in-, im-, en-, em-, ex-, de-, re-, pre-,
                                       ad-, ac-, ab-), when the second syllable has the primary
                                       stress, is the reduced vowel of the prefix                 */
    EN_CV_VARIANT   = 1u << 16,     /* prefer ranked vowel variant among single-vowel alternates */
    EN_CV_VRV       = 1u << 17,     /* in a word of the letter-to-sound rules, a vowel letter alone
                                       before r and a vowel letter: stressed, its vowel before r
                                       (a e: e, i: i, o: c, u: u); unstressed, x                  */
    EN_CV_US_GLOTTAL = 1u << 18,    /* US English syllabic /n/ glottalization (?N / dN)           */
    EN_CV_US_FLAP   = 1u << 19,     /* US English word-internal intervocalic t/d flapping (F)     */
    EN_CV_US_DARK_L = 1u << 20,     /* US English final unstressed x between a stop (or the flap)
                                       and l, with nothing after the l but a final z or d, is U:
                                       the syllabic lateral the US inventory lacks (simple, little,
                                       tables)                                                    */
    EN_CV_ALL       = (1u << 21) - 1
};

/* Adjustment flags disabled for British English (post-vocalic r rules and dialect overrides).
   en_word_pron applies EN_CV_GB_OFF for EN_GB unless EN_CV_GB_RAW is set in `off`. */
#define EN_CV_GB_RAW (1u << 30)
#define EN_CV_GB_OFF (EN_CV_ER_E | EN_CV_IR_I | EN_CV_R_V | EN_CV_VR | EN_CV_X_CLOSED | EN_CV_LR_CODA | EN_CV_X_SPELLED | EN_CV_AO_SPELLED)

/* How a word is to be made (the driver's modes; the hook uses 0). */
enum {
    EN_WM_NO_LEXICON = 1u << 0,     /* letter-to-sound alone: no lexicon, no endings on it        */
    EN_WM_NO_RULES   = 1u << 1      /* no rules of the dialect after the word is made             */
};

/* Source provenance tag returned optionally by en_word_pron. */
enum { EN_WS_NONE = 0, EN_WS_LEXICON, EN_WS_ENDING, EN_WS_PREFIX, EN_WS_COMPOUND, EN_WS_RULES, EN_WS_LETTERS };

/* Convert lowercase English word `letters` (plus apostrophes) into text/pron.h notation in `*out`,
   optionally reporting source enum in `*source`. `off` masks EN_CV_* bits; `mode` masks EN_WM_*. */
int en_word_pron(const clarus_langdata *L, en_dialect dia, const uint8_t *letters, size_t n,
                 unsigned off, unsigned mode, clarus_buf *out, int *source);

/* Function-word helpers: look up full citation reading (`en_full_reading`), check whether the
   lexicon contains an unstressed reduced-vowel reading (`en_lex_weak`), get monosyllable nucleus
   (`en_wp_vowel`), or convert a monosyllable to its weak form (`en_wp_weaken`). */
int     en_full_reading(const clarus_langdata *L, const uint8_t *k, size_t n, en_wp *w);
bool    en_lex_weak(const clarus_langdata *L, const uint8_t *k, size_t n);
uint8_t en_wp_vowel(const en_wp *w);
bool    en_wp_weaken(en_wp *w);

/* The parts of it, for the hook (word.c) and for one another. */
int  en_wp_parse(en_wp *w, const uint8_t *s, size_t n);         /* our notation -> w; 0 or -1    */
void en_wp_syllabify(en_wp *w, unsigned off);
void en_wp_rules(en_wp *w, en_dialect dia, const uint8_t *letters, size_t n, unsigned off);
void en_wp_stress(en_wp *w);                                    /* one primary, at least         */
int  en_wp_print(const en_wp *w, clarus_buf *out);
bool en_is_nucleus(uint8_t sym);

#endif /* CLARUS_LANG_EN_WORD_H */
