/*
 * pack/lex_rewrite.h -- shared dictionary transformations for the pack
 * compiler and loader. Corrections always restore the author's reading.
 */
#ifndef CLARUS_PACK_LEX_REWRITE_H
#define CLARUS_PACK_LEX_REWRITE_H

#include <string.h>
#include "pack/filter.h"

enum {
    LEX_NONRHOTIC = 128,        /* flag on the rule count */
    LEX_MORE = 128,             /* another edit on this reading */
    LEX_LAST = LEX_RULE_LIMIT,  /* apply from the right instead */
    LEX_CHAIN_MAX = 3
};

/* A British base reading from a US entry. An unstressed r-coloured
   vowel becomes schwa. Link the r into a following vowel-initial
   syllable. After a or c, drop a coda r. After a closer vowel,
   replace it with a schwa glide. Exceptions use edits or literals. */
static inline unsigned clarus_nonrhotic(const uint8_t *p, unsigned n, uint8_t *out)
{
    unsigned len = 0;
    bool unstressed = false;
    unsigned link = n;
    for (unsigned i = 0; i < n; i++) {
        unsigned c = p[i];
        if (i == link) {
            if (len == LEX_PRON_LIMIT)
                return 0;
            out[len++] = 'r';
        }
        if (c == '.' && i + 1 < n) {
            unstressed = p[i + 1] == '0';
        } else if (c == 'R' && unstressed) {
            c = 'x';
            if (i + 3 < n && p[i + 1] == '.' && p[i + 3] && strchr("iIeEAacoUuHxXRYWO", p[i + 3]))
                link = i + 3;
        } else if (c == 'r' && i) {
            unsigned prev = p[i - 1];
            if (prev == 'a' || prev == 'c')
                continue;
            if (prev && strchr("EIUYi", (int)prev))
                c = 'x';
        }
        if (len == LEX_PRON_LIMIT)
            return 0;
        out[len++] = (uint8_t)c;
    }
    return len;
}

/* Return the length after a single change, or zero when it does not
   apply. A search from either end also handles overlapping matches. */
static inline unsigned clarus_lex_replace(uint8_t *value, unsigned len, const uint8_t *text,
                                           unsigned cut, unsigned add, bool last)
{
    if (!cut || cut > len || len - cut + add > LEX_PRON_LIMIT || len - cut + add == 0)
        return 0;
    for (unsigned j = 0; j <= len - cut; j++) {
        unsigned i = last ? len - cut - j : j;
        if (memcmp(value + i, text, cut) == 0) {
            memmove(value + i + add, value + i + cut, len - cut - i);
            memcpy(value + i, text + cut, add);
            return len - cut + add;
        }
    }
    return 0;
}

#endif
