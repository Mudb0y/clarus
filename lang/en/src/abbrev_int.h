/*
 * lang/en/src/abbrev_int.h -- internal declarations shared by abbrev.c, caps.c, symbol.c, and
 * address.c. Private to these four translation units.
 */
#ifndef CLARUS_LANG_EN_ABBREV_INT_H
#define CLARUS_LANG_EN_ABBREV_INT_H

#include <string.h>

#include "en.h"
#include "lang/langdata.h"
#include "pack/schema.h"
#include "text/dict.h"

#define AB_SKIP(v) (1u << (v))

/* ---- tables ("table/<name>" of the pack) -------------------------------------------------------- */

typedef struct ab_tab {
    const clarus_pk_table *t;
    size_t              size;
} ab_tab;

ab_tab         ab_table(const clarus_langdata *d, const char *name);
int            ab_find(const ab_tab *t, const void *key, size_t n);      /* the row, or -1 */
const uint8_t *ab_cell(const ab_tab *t, int row, uint32_t col, size_t *len);

/* ---- characters --------------------------------------------------------------------------------- */

bool    ab_is_letter(const clarus_langdata *d, uint8_t c);
bool    ab_is_digit(uint8_t c);
bool    ab_is_upper(const clarus_langdata *d, uint8_t c);
uint8_t ab_lower(const clarus_langdata *d, uint8_t c);         /* the small letter                        */
uint8_t ab_base(const clarus_langdata *d, uint8_t c);          /* the small unaccented letter, or c       */
bool    ab_vowel_letter(const uint8_t *s, size_t n, size_t i);

/* ---- emitting ----------------------------------------------------------------------------------- */

/* One letter said by its name. */
int ab_say_letter(clarus_front *fe, uint8_t c);
/* Each letter of s[0..n) by its name; a digit is read as a number of one digit. */
int ab_say_spelled(clarus_front *fe, const uint8_t *s, size_t n);
/* Words as replacement text. skip: a mask of AB_SKIP(volume) the text is not looked up in again. */
int ab_say_text(clarus_front *fe, const char *text, unsigned skip);
int ab_say_bytes(clarus_front *fe, const uint8_t *text, size_t n, unsigned skip);
/* Reads one part of a token as the language reads a token of its own: the dictionaries, then the
   readers. 1 if anything was emitted. */
int ab_say_part(clarus_front *fe, const uint8_t *s, size_t n);

/* ---- capitals and letters (caps.c) -------------------------------------------------------------- */

/* Weak pronounceability test: s[0..n) contains at least one vowel letter. */
bool caps_sayable(const clarus_langdata *d, const uint8_t *s, size_t n);
/* Strict phonotactic pronounceability test: legal onset, internal consonant clusters, and coda. */
bool caps_sayable_strict(const clarus_langdata *d, const uint8_t *s, size_t n);
/* True for dotted academic degree abbreviations with trailing '.' (Ph.D., Ed.D., M.Sc., LL.M.). */
bool caps_is_dotted_degree(const clarus_langdata *d, const clarus_tok *tok);

/* Takes a token of letters (a word, an acronym, a letter), a dotted run of letters, or a letter
   with a plural or possessive ending. */
int caps_try(clarus_front *fe, const clarus_tok *tok);
/* Cuts letters that could not be one word into the stretch that can be said and letters (docx: doc, X). */
int caps_cut(clarus_front *fe, const uint8_t *s, size_t n);
/* Camel-case splitting and unpronounceable fallback when built-in dictionary is enabled. */
int caps_fallback(clarus_front *fe, const clarus_tok *tok);

/* ---- symbols (symbol.c) ------------------------------------------------------------------------- */

/* The name of character c in text mode `mode` (0 to 2): 1 and name[0..*n) if it has one, 1 and *n = 0
   if it is silent in that mode, 0 if the table does not know the character. */
int  sym_name(const clarus_langdata *d, uint8_t c, int mode, const uint8_t **name, size_t *n);
bool sym_is_symbol(const clarus_langdata *d, uint8_t c);
int  sym_try(clarus_front *fe, const clarus_tok *tok);
/* Handle tokens containing accented Latin letters (standalone or within a word). */
int  accent_try(clarus_front *fe, const clarus_tok *tok);

/* ---- addresses (address.c) ---------------------------------------------------------------------- */

int addr_try(clarus_front *fe, const clarus_tok *tok);

/* ---- abbreviations (abbrev.c) ------------------------------------------------------------------- */

/* Surrounding token context: preceding emitted lowercase word and following raw token. */
typedef struct ab_context {
    const uint8_t *prev;  size_t nprev;     /* the word before; NULL: none or unknown     */
    const uint8_t *next;  size_t nnext;     /* the token after; NULL: none or unknown     */
    bool           known;                   /* whether anything is known of either at all */
} ab_context;

/* "pos" abbreviations (St, Dr): 1 if the first reading (before a name) is the one, 0 for the second. */
int ab_pick_pos(const ab_context *c);
/* A month abbreviation or "No": does a day or a number follow? */
bool ab_number_follows(const ab_context *c);
/* Sentence-break behavior of an abbreviation's trailing full stop before the next token. */
enum { AB_STOP_NONE = 0, AB_STOP_NAME = 1, AB_STOP_PLAIN = 2 };
/* The class of the stop after the abbreviation tok, with abbreviations on or off as the settings are:
   AB_STOP_NONE for a token that is not an abbreviation. Courtesy titles and initials never end a
   sentence; the others do before a capital, and a title before a capitalised sentence opener only. */
int en_abbr_stop_class(clarus_front *fe, const clarus_tok *tok);

/* Append possessive `'s` phonology to a phoneme-annotated translation string (syllable `Xz` after
   sibilants, `s` after voiceless stops/fricatives, `z` otherwise). Returns written length, or 0. */
size_t ab_possessive_text(const uint8_t *tr, size_t n, uint8_t *out, size_t cap);

#endif /* CLARUS_LANG_EN_ABBREV_INT_H */
