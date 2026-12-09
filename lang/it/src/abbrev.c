/*
 * lang/it/src/abbrev.c -- Italian Roman numerals, email addresses, and CLDR weekday abbreviations.
 *
 * Roman numerals of I, V, X up to XXXIX are read as ordinals (agreeing in gender with an adjacent
 * noun); numerals that collide with words (VI) or single letters act as ordinals only after a
 * capitalized word (e.g. papal or royal titles). Remaining non-dictionary abbreviations follow the
 * pronunciation/spelling rules of spell.c.
 */
#include <string.h>

#include "it.h"
#include "lang/langdata.h"
#include "pack/schema.h"
#include "text/dict.h"

enum { SKIP_ALL = (1u << CLARUS_DICT_MAIN) | (1u << CLARUS_DICT_ROOT) | (1u << CLARUS_DICT_ABBV) };

/* The value of a Roman numeral of I, V and X, 0 if s is not a valid one up to 39. */
static int roman_value(const uint8_t *s, size_t n)
{
    static const struct { const char *t; int v; } T[] = {
        { "I", 1 }, { "II", 2 }, { "III", 3 }, { "IV", 4 }, { "V", 5 }, { "VI", 6 }, { "VII", 7 }, { "VIII", 8 }, { "IX", 9 } };
    size_t k = 0;
    int v = 0;

    while (k < n && s[k] == 'X' && k < 3) {
        v += 10;
        k++;
    }
    if (k == n)
        return v;
    for (size_t t = 0; t < sizeof T / sizeof T[0]; t++)
        if (strlen(T[t].t) == n - k && memcmp(T[t].t, s + k, n - k) == 0)
            return v + T[t].v;
    return 0;
}

static bool has_cap(const clarus_langdata *d, uint8_t b)
{
    return d != NULL && d->charset != NULL && (d->charset[b].flags & CLARUS_CHF_UPPER) != 0;
}

/* Does the word `w` end like a feminine noun (a)? */
static bool feminine_end(const uint8_t *w, size_t n)
{
    while (n > 0 && (w[n - 1] == '.' || w[n - 1] == ',' || w[n - 1] == ';' || w[n - 1] == ':'))
        n--;
    return n > 1 && (w[n - 1] == 'a' || w[n - 1] == 'A');
}

static int try_roman(clarus_front *fe, const clarus_tok *tok)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const uint8_t *s = tok->s;
    size_t n = tok->body;
    int v;
    const uint8_t *pw = NULL, *nx = NULL;
    size_t pn = 0, nn = 0;
    bool fem, after_cap = false;
    clarus_tok pt;
    clarus_buf b = CLARUS_BUF_INIT;
    int rc;

    if (n == 0 || n > 6)
        return 0;
    for (size_t k = 0; k < n; k++)
        if (s[k] != 'I' && s[k] != 'V' && s[k] != 'X')
            return 0;
    if ((v = roman_value(s, n)) == 0)
        return 0;
    if (clarus_front_peek(fe, -1, &pt) == 1 && pt.len > 0) {
        uint32_t k = 0;

        while (k < pt.len && !(pt.s[k] >= 0x40 && pt.s[k] != 0x7f))
            k++;
        after_cap = k < pt.len && has_cap(d, pt.s[k]) && pt.len > 1 && pt.s[pt.len - 1] != '.';
    }
    if ((n == 1 || (n == 2 && s[0] == 'V' && s[1] == 'I')) && !after_cap)
        return 0;
    (void)clarus_front_prev_word(fe, &pw, &pn);
    (void)clarus_front_next_token(fe, &nx, &nn);
    fem = (pn > 0 && feminine_end(pw, pn) && !after_cap) || (nx != NULL && nn > 1 && !after_cap && feminine_end(nx, nn));
    rc = it_ordinal_text(d, (uint64_t)v, fem, &b);
    if (rc == 0 && b.len != 0)
        rc = clarus_front_emit_text(fe, b.p, b.len, SKIP_ALL);
    clarus_buf_free(&b);
    return rc < 0 ? rc : 1;
}

/* A mark of an address by its name in the table of marks (text-sym.tsv, the CLDR's names), a space before and after;
   a mark the table does not name is said as nothing but the space. */
static int mark_name(const clarus_langdata *d, uint8_t ch, clarus_buf *b)
{
    int rc = clarus_buf_putc(b, ' ') != 0 ? CLARUS_E_NOMEM : 0;

    if (rc >= 0)
        rc = it_sym_name(d, ch, b);
    if (rc >= 0 && clarus_buf_putc(b, ' ') != 0)
        rc = CLARUS_E_NOMEM;
    return rc < 0 ? rc : 0;
}

/* name@domain: the local part spelled by letter names unless it has more than one piece (joined by a dot or an
   underscore), when the first piece may be a word; the domain by its words; every mark by its name. */
static int try_email(clarus_front *fe, const clarus_tok *tok)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const uint8_t *s = tok->s;
    size_t n = tok->body, at = 0, k, pieces = 1;
    clarus_buf b = CLARUS_BUF_INIT;
    int rc = 0;

    for (k = 0; k < n; k++)
        if (s[k] == '@') {
            at = k;
            break;
        }
    if (k == n || at == 0 || at + 1 >= n)
        return 0;
    for (k = 0; k < at; k++)
        if (!(it_base_letter(s[k]) != 0 || (s[k] >= '0' && s[k] <= '9') || s[k] == '.' || s[k] == '_' || s[k] == '-'))
            return 0;
    for (k = at + 1; k < n; k++)
        if (!(it_base_letter(s[k]) != 0 || (s[k] >= '0' && s[k] <= '9') || s[k] == '.' || s[k] == '-'))
            return 0;
    for (k = 0; k < at; k++)
        pieces += s[k] == '.' || s[k] == '_';
    {
        size_t from = 0, idx = 0;

        for (k = 0; k <= at; k++) {
            if (k == at || s[k] == '.' || s[k] == '_') {
                if (k > from) {
                    if (pieces > 1 && idx == 0) {
                        for (size_t t = from; t < k; t++)
                            rc = rc < 0 ? rc : clarus_buf_putc(&b, (char)it_base_letter(s[t])) != 0 ? CLARUS_E_NOMEM : 0;
                    } else {
                        for (size_t t = from; t < k && rc >= 0; t++) {
                            if (s[t] >= '0' && s[t] <= '9')
                                rc = it_number_text(d, (uint64_t)(s[t] - '0'), &b);
                            else
                                rc = it_letter_name(d, s[t], &b) < 0 ? CLARUS_E_NOMEM : 0;
                            if (rc >= 0 && clarus_buf_putc(&b, ' ') != 0)
                                rc = CLARUS_E_NOMEM;
                        }
                    }
                }
                if (k < at && rc >= 0)
                    rc = mark_name(d, s[k], &b);
                from = k + 1;
                idx++;
            }
        }
    }
    if (rc >= 0)
        rc = mark_name(d, '@', &b);
    for (k = at + 1; k < n && rc >= 0; k++) {
        if (s[k] == '.' || s[k] == '-')
            rc = mark_name(d, s[k], &b);
        else
            rc = clarus_buf_putc(&b, (char)it_base_letter(s[k]) != 0 ? (char)it_base_letter(s[k]) : (char)s[k]) != 0 ? CLARUS_E_NOMEM : 0;
    }
    if (rc >= 0)
        rc = clarus_front_emit_text(fe, b.p, b.len, SKIP_ALL);
    clarus_buf_free(&b);
    return rc < 0 ? rc : 1;
}

int it_try_abbrev(clarus_front *fe, const clarus_tok *tok)
{
    int rc;

    if ((rc = try_roman(fe, tok)) != 0)
        return rc;
    return try_email(fe, tok);
}
