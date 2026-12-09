/*
 * lang/pt/src/pt_int.h -- internal declarations shared across lang/pt/src/.
 */
#ifndef CLARUS_LANG_PT_INT_H
#define CLARUS_LANG_PT_INT_H

#include "lang/langdata.h"
#include "pack/schema.h"
#include "pt.h"
#include "text/dict.h"

bool    pt_is_letter(const clarus_langdata *d, uint8_t b);
bool    pt_is_digit(const clarus_langdata *d, uint8_t b);
uint8_t pt_lower(const clarus_langdata *d, uint8_t b);

/* The closed classes of the grammar (table/func): what class the word (small letters) is of. */
enum {
    PT_C_NONE = 0, PT_C_ART, PT_C_PREP, PT_C_PREP_CONTR, PT_C_CONJ_COORD, PT_C_CONJ_SUB, PT_C_PRON_SUBJ,
    PT_C_PRON_CLIT, PT_C_PRON_TONIC, PT_C_POSS, PT_C_DEM, PT_C_NEG, PT_C_WH, PT_C_DEGREE, PT_C_PLACE,
    PT_C_TIME, PT_C_AUX, PT_C_AUX_NF, PT_C_N
};
int pt_func_class(const clarus_langdata *d, const uint8_t *s, size_t n);   /* phrase.c */

/* ---- num.c ---------------------------------------------------------------------------------------- */

enum { PT_SKIP_ALL = (1u << CLARUS_DICT_MAIN) | (1u << CLARUS_DICT_ROOT) | (1u << CLARUS_DICT_ABBV) };

/* A text being made of number words: the pack's table of them, the buffer, the first error. */
typedef struct pt_nc {
    const clarus_langdata *d;
    const clarus_pk_table *t;
    size_t size;
    clarus_buf *out;
    int err;
} pt_nc;

int  pt_nc_init(pt_nc *c, const clarus_langdata *d, clarus_buf *out);
void pt_nc_add(pt_nc *c, const char *s, size_t n);
void pt_nc_z(pt_nc *c, const char *s);
void pt_nc_card(pt_nc *c, unsigned long long v, bool fem);
void pt_nc_ord(pt_nc *c, unsigned long long v, bool fem);
void pt_nc_digits(pt_nc *c, const uint8_t *s, size_t n);
void pt_nc_run(pt_nc *c, const uint8_t *s, size_t n, bool fem);
unsigned long long pt_digits_value(const uint8_t *s, size_t n);
int  pt_next_word(clarus_front *fe, int at, uint8_t *w, size_t cap, size_t *n, bool *capital);   /* the word of the at-th token after */
int  pt_say_digits(clarus_front *fe, const uint8_t *s, size_t n);   /* digit by digit */
int  pt_cell(const clarus_langdata *d, const char *tab, const uint8_t *key, size_t nk, uint32_t col, const uint8_t **out, size_t *n);
bool pt_fem_ending(const clarus_langdata *d, const uint8_t *w, size_t n);
int  pt_currency_symbol(const clarus_langdata *d, const uint8_t *s, uint32_t a, uint32_t b, char code[4], uint32_t *n);   /* token.c */
int  pt_emit_str(clarus_front *fe, const char *s);                 /* a text in Windows-1252, read as words */
/* The number that starts at s[a] (a digit, or a sign and a digit) with the signs that follow it: emitted, and its end in
   *end. 1, 0 if no digit stands there, or a negative error. */
int  pt_num_at(clarus_front *fe, const uint8_t *s, uint32_t a, uint32_t b, uint32_t *end);

/* ---- numfmt.c: dates, times, money, Roman numerals, fractions --------------------------------------- */

/* The core s[a..b) of a token if it is one of those: 1 after emitting its words, 0 if not, or a negative error. */
bool pt_emoticon(const uint8_t *s, uint32_t a, uint32_t b);
int pt_fmt_core(clarus_front *fe, const clarus_tok *tok, uint32_t a, uint32_t b);
/* A letter token that is a Roman numeral in its context: 1 after emitting, 0 if not. */
int pt_roman(clarus_front *fe, const uint8_t *s, uint32_t a, uint32_t b, bool whole);

/* ---- token.c: the scanner of a token's core, letters, symbols ---------------------------------------- */

int pt_core(clarus_front *fe, const clarus_tok *tok, uint32_t a, uint32_t b);
int pt_brk(clarus_front *fe, int kind, const char *mark, const char *text);
int pt_tail(clarus_front *fe, const clarus_tok *tok, uint32_t from);
int pt_letters(clarus_front *fe, const uint8_t *s, uint32_t a, uint32_t b);       /* a run of letters: a word or spelled */
int pt_spell(clarus_front *fe, const uint8_t *s, uint32_t a, uint32_t b);         /* each letter named, in turn          */
/* The name of a symbol, as CLDR's annotations give it: 1 and the name, or 0. */
int pt_symbol_name(const clarus_langdata *d, uint8_t c, const uint8_t **name, size_t *n);
bool pt_is_upper(const clarus_langdata *d, uint8_t b);
bool pt_is_vowel_letter(uint8_t lower);

/* ---- abbrev.c: the abbreviations the dictionary expands ---------------------------------------------- */

bool pt_abbrev_dotted(clarus_front *fe, const clarus_tok *tok);
/* The core s[a..b): 1 after emitting an abbreviation, 2 if the full stop after it was taken with it, 0 if it is none. */
int  pt_abbrev(clarus_front *fe, const clarus_tok *tok, uint32_t a, uint32_t b);

/* ---- address.c: e-mail, web and file names ----------------------------------------------------------- */

int pt_address(clarus_front *fe, const clarus_tok *tok, uint32_t a, uint32_t b);

#endif /* CLARUS_LANG_PT_INT_H */
