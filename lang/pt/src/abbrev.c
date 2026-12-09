/*
 * lang/pt/src/abbrev.c -- Brazilian Portuguese abbreviation and unit symbol expansion.
 *
 * Expands abbreviated month and weekday names (followed by a full stop) and unit symbols after a
 * number, using table/abbr from CLDR (singular after one, plural otherwise). A full stop after an
 * abbreviated month or day followed by a lowercase word or digit does not end the sentence.
 */
#include <string.h>

#include "lang/langdata.h"
#include "pack/schema.h"
#include "pt.h"
#include "pt_int.h"

/* The row of the abbreviation s[a..b): its kind and its expansions, or 0. Months and days are written in small letters or with a capital. */
static int find(const clarus_langdata *d, const uint8_t *s, uint32_t a, uint32_t b, const uint8_t **kind, size_t *nk,
                const uint8_t **one, size_t *n1, const uint8_t **other, size_t *n2)
{
    uint8_t key[16];
    size_t n = b - a;

    if (n == 0 || n >= sizeof key)
        return 0;
    for (size_t i = 0; i < n; i++)
        key[i] = s[a + i];
    if (!pt_cell(d, "abbr", key, n, 1, kind, nk))
        return 0;
    if (!pt_cell(d, "abbr", key, n, 2, one, n1) || !pt_cell(d, "abbr", key, n, 3, other, n2))
        return 0;
    return 1;
}

static bool is_kind(const uint8_t *k, size_t n, const char *name) { return n == strlen(name) && memcmp(k, name, n) == 0; }

/* Is the token an abbreviation the dictionary expands, written with its full stop (a month or a day)? */
bool pt_abbrev_dotted(clarus_front *fe, const clarus_tok *tok)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const uint8_t *k, *o1, *o2;
    size_t nk, n1, n2;
    uint8_t low[16];
    uint32_t j = tok->body;

    if (!clarus_front_state(fe)->abbreviations || j == 0 || j >= tok->len || tok->s[j] != '.' || j >= sizeof low)
        return false;
    for (uint32_t i = 0; i < j; i++)
        low[i] = pt_lower(d, tok->s[i]);
    return find(d, low, 0, j, &k, &nk, &o1, &n1, &o2, &n2) && (is_kind(k, nk, "month") || is_kind(k, nk, "day"));
}

int pt_abbrev(clarus_front *fe, const clarus_tok *tok, uint32_t a, uint32_t b)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const uint8_t *s = tok->s, *k, *o1, *o2;
    size_t nk, n1, n2;
    uint8_t low[16];
    clarus_buf out = CLARUS_BUF_INIT;
    int rc;

    if (!clarus_front_state(fe)->abbreviations || b <= a || b - a >= sizeof low)
        return 0;
    for (uint32_t i = a; i < b; i++)
        low[i - a] = pt_lower(d, s[i]);
    if (find(d, s, a, b, &k, &nk, &o1, &n1, &o2, &n2) && is_kind(k, nk, "unit")) {
        clarus_tok pv;
        const uint8_t *pw = NULL;
        size_t pn = 0;

        /* a unit after a number: the singular after one */
        if (clarus_front_peek(fe, -1, &pv) != 1 || pv.len == 0 || !pt_is_digit(d, pv.s[0]))
            return 0;
        clarus_front_prev_word(fe, &pw, &pn);
        rc = clarus_front_emit_text(fe, (pw != NULL && ((pn == 2 && memcmp(pw, "um", 2) == 0) || (pn == 3 && memcmp(pw, "uma", 3) == 0))) ? o1 : o2,
                                 (pw != NULL && ((pn == 2 && memcmp(pw, "um", 2) == 0) || (pn == 3 && memcmp(pw, "uma", 3) == 0))) ? n1 : n2,
                                 PT_SKIP_ALL);
        return rc < 0 ? rc : 1;
    }
    if (b < tok->len && s[b] == '.' && find(d, low, 0, b - a, &k, &nk, &o1, &n1, &o2, &n2) &&
        (is_kind(k, nk, "month") || is_kind(k, nk, "day"))) {
        (void)out;
        rc = clarus_front_emit_text(fe, o1, n1, PT_SKIP_ALL);
        if (rc < 0)
            return rc;
        return 2;                                       /* read, and the full stop with it */
    }
    return 0;
}
