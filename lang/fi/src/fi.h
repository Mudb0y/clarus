/*
 * lang/fi/src/fi.h -- internal interface for the Finnish text-analysis modules (fifi).
 *
 * Organized across:
 *   reader.c   sentence boundaries, token segmentation, punctuation, and spelling
 *   word.c     grapheme-to-phoneme conversion, syllabification, stress, and compounds
 *   phrase.c   word accent levels and phrase prosody
 *   num.c      cardinals, ordinals, case agreement, dates, times, currency, and fractions
 *   abbrev.c   abbreviations, units, and email addresses
 */
#ifndef CLARUS_LANG_FI_H
#define CLARUS_LANG_FI_H

#include "base/arena.h"
#include "base/base.h"
#include "text/front.h"
#include "text/pron.h"

/* ---- readiness ------------------------------------------------------------------------------ */

/* 0, or CLARUS_E_DATA if the pack lacks a table a part reads, or is not a pack of family 9. */
int fi_ready(const clarus_langdata *d);

/* ---- the hooks of clarus_front_ops --------------------------------------------------------------- */

int fi_sentence_end(clarus_front *fe, const clarus_tok *tok, const clarus_tok *next);
int fi_expand(clarus_front *fe, const clarus_tok *tok);
int fi_phrase(clarus_front *fe, clarus_stretch *u);
int fi_pronounce(clarus_front *fe, clarus_stretch *u, uint32_t word, const uint8_t *letters, size_t n,
                 const clarus_pron *given);
int fi_sandhi(clarus_front *fe, clarus_stretch *u);
int fi_char_name(clarus_front *fe, uint8_t ch, int mode, clarus_buf *out);

/* ---- what fi_expand offers a token to --------------------------------------------------------- */

/* Each returns 1 if it took the token (it has emitted the words), 0 to pass, or a negative error.
   The token's core: no marks round it, no brackets. */
int fi_try_number(clarus_front *fe, const clarus_tok *tok);
int fi_try_abbrev(clarus_front *fe, const clarus_tok *tok);

/* ---- the byte classes every part uses ---------------------------------------------------------- */

enum {
    FI_B_EURO = 0x80, FI_B_ELLIPSIS = 0x85, FI_B_LSQUO = 0x91, FI_B_RSQUO = 0x92, FI_B_LDQUO = 0x93,
    FI_B_RDQUO = 0x94, FI_B_ENDASH = 0x96, FI_B_EMDASH = 0x97, FI_B_LAQUO = 0xAB, FI_B_RAQUO = 0xBB
};

/* Is the text a bare ending of a case, as one writes it after a colon (num.c)? */
bool fi_case_ending(const clarus_langdata *d, const uint8_t *s, size_t n);

/* The letters said by their names, as one run of words (reader.c). */
int fi_spell(clarus_front *fe, const uint8_t *s, size_t n);

/* The name of a letter of the alphabet of twenty-six, as its words. */
const char *fi_letter_name(uint8_t c);

/* The words that name a character, from the table of names, or NULL (the character is silent). */
const uint8_t *fi_sym_name(const clarus_langdata *d, uint8_t ch, size_t *len);

bool fi_is_letter(const clarus_langdata *d, uint8_t b);
bool fi_is_digit(const clarus_langdata *d, uint8_t b);
bool fi_is_upper(const clarus_langdata *d, uint8_t b);
uint8_t fi_lower(const clarus_langdata *d, uint8_t b);

/* The language's table of that name from the pack, or NULL. */
const clarus_pk_table *fi_table(const clarus_langdata *d, const char *name, size_t *size);

/* Optional rule toggle check: active unless listed in CLARUS_FI_OFF (comma-separated numbers). */
bool fi_conv(int item);

/* Returns true if consonant cluster s[0..k) (lowercase, k in 1..3) is a valid syllable onset. */
bool fi_onset_ok(const uint8_t *s, size_t k);

/* ---- what the unit's words carry from the reader to the plan ------------------------------------ */

/* The reader's note on each word of the unit (the front end's own word fields have no room for
   them); allocated in the unit's arena by fi_expand at the first token and read by fi_phrase. */
enum {
    FI_WF_HYPHEN2   = 1u << 0,      /* the second part of a hyphenated word: always level 0       */
    FI_WF_NUMBER    = 1u << 1,      /* a word of a number said in words                           */
    FI_WF_NUM_LAST  = 1u << 2,      /* the last word of a number                                  */
    FI_WF_NUM_FIRST = 1u << 5,      /* the first word of a number                                 */
    FI_WF_LETTER    = 1u << 3,      /* a letter said by its name                                  */
    FI_WF_ABBR      = 1u << 4,      /* the word came from an abbreviation or a symbol             */
    FI_WF_SPELL     = 1u << 6       /* a letter of a token said letter by letter                  */
};
enum { FI_MAX_WORDS = 4096 };

typedef struct fi_unit {
    const uint8_t *after;           /* what follows the part of a token being read, in the token  */
    size_t   after_n;
    bool     whole;                 /* the core being offered is the whole of the token           */
    uint16_t nword;
    uint8_t  flags[FI_MAX_WORDS];
    uint64_t bound[FI_MAX_WORDS];   /* bit k: a component of the word begins at its letter k (k below 64) */
    int16_t  ex_first, ex_last;     /* the first and the last word of the numeric expression being read     */
    uint8_t  skip;                  /* tokens of the expression already looked at beyond the first          */
    uint8_t  ncons;                 /* tokens the reading took in (clarus_front_consume)                       */
    clarus_tok  last;                  /* the last of them, whose marks the reader writes                      */
} fi_unit;

fi_unit *fi_unit_of(clarus_front *fe);
void     fi_note(clarus_front *fe, int word, unsigned flags);
/* The letters of a word at which a component of a compound begins (bit k for letter k, k above 0). */
void     fi_note_bounds(clarus_front *fe, int word, uint64_t mask);

/* ---- words (word.c) ----------------------------------------------------------------------------- */

/* One word's reading as the text of a group, "[.1ta.0lo]" without its brackets, from its small
   letters, with no context; 0, CLARUS_E_NOMEM, or CLARUS_E_DATA for a word with no vowel (a
   consonant-only token is spelled by the reader before it comes here). Used by the hook, by tools
   and by the cases. */
/* The number of syllables (vowel nuclei) of a word, 0 for a word with no vowel. */
int fi_nsyl(const uint8_t *letters, size_t n, uint64_t bounds);

/* bounds: the letters at which a component of a compound begins (bit k for letter k), 0 for none; the
   sounds do not run across such a place, the syllable begins there and takes the secondary stress. */
int fi_word_group(const uint8_t *letters, size_t n, uint64_t bounds, clarus_buf *out);

#endif /* CLARUS_LANG_FI_H */
