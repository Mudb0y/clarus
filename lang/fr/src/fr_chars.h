/*
 * lang/fr/src/fr_chars.h -- Windows-1252 byte classification helpers using charset.tsv, shared
 * by reader.c, token.c, and num.c.
 */
#ifndef CLARUS_LANG_FR_CHARS_H
#define CLARUS_LANG_FR_CHARS_H

#include "fr.h"
#include "lang/langdata.h"
#include "pack/schema.h"
#include "text/dict.h"

enum {
    B_EURO = 0x80, B_ELLIPSIS = 0x85, B_LSQUO = 0x91, B_RSQUO = 0x92, B_LDQUO = 0x93, B_RDQUO = 0x94,
    B_ENDASH = 0x96, B_EMDASH = 0x97, B_LAQUO = 0xAB, B_RAQUO = 0xBB,
    SKIP_ALL = (1u << CLARUS_DICT_MAIN) | (1u << CLARUS_DICT_ROOT) | (1u << CLARUS_DICT_ABBV)
};

static inline bool is_letter(const clarus_langdata *d, uint8_t b)
{
    return d != NULL && d->charset != NULL ? d->charset[b].klass == CLARUS_CH_LETTER : clarus_is_alpha(b);
}

static inline bool is_digit(const clarus_langdata *d, uint8_t b)
{
    return d != NULL && d->charset != NULL ? d->charset[b].klass == CLARUS_CH_DIGIT : clarus_is_digit(b);
}

static inline bool is_alnum(const clarus_langdata *d, uint8_t b) { return is_letter(d, b) || is_digit(d, b); }

static inline bool is_upper(const clarus_langdata *d, uint8_t b)
{
    return d != NULL && d->charset != NULL ? (d->charset[b].flags & CLARUS_CHF_UPPER) != 0 : clarus_is_upper(b);
}

static inline uint8_t lower_of(const clarus_langdata *d, uint8_t b)
{
    if (d != NULL && d->charset != NULL)
        return d->charset[b].lower;
    return clarus_is_upper(b) ? (uint8_t)(b + 32) : b;
}

static inline bool is_mark(uint8_t b)
{
    return b == '.' || b == ',' || b == ';' || b == ':' || b == '!' || b == '?' || b == B_ELLIPSIS;
}

static inline bool is_squote(uint8_t b) { return b == '\'' || b == B_LSQUO || b == B_RSQUO || b == 0xB4; }
static inline bool is_dquote(uint8_t b)
{
    return b == '"' || b == B_LDQUO || b == B_RDQUO || b == B_LAQUO || b == B_RAQUO;
}
static inline bool is_opener(uint8_t b) { return b == '('; }
static inline bool is_closer(uint8_t b) { return b == ')'; }
static inline bool is_dash(uint8_t b) { return b == '-' || b == B_ENDASH || b == B_EMDASH; }



#endif /* CLARUS_LANG_FR_CHARS_H */
