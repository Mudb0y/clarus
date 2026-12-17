/*
 * lang/it/src/num.c -- Italian number and formatted-token expansion: cardinals, dot thousands
 * separators, decimal comma, signs, leading-zero digit strings, ordinals, times, dates, and currency.
 *
 * Number vocabulary comes from Unicode CLDR spell-out rules (table/num), evaluated by an ICU RBNF
 * subset interpreter (%spellout-numbering, %spellout-ordinal-{masculine,feminine}). Handles optional
 * minus/plus signs, thousands separators (dots or spaces), decimal comma digits (spoken in pairs,
 * or digit by digit after leading zeros), and numbers > 12 digits or with leading zeros read singly.
 */
#include <stdio.h>
#include <string.h>

#include "it.h"
#include "lang/langdata.h"
#include "pack/schema.h"
#include "text/dict.h"

enum { SKIP_ALL = (1u << CLARUS_DICT_MAIN) | (1u << CLARUS_DICT_ROOT) | (1u << CLARUS_DICT_ABBV), MAX_DEPTH = 16 };

static const clarus_pk_table *num_table(const clarus_langdata *d, size_t *size)
{
    const clarus_pk_dirent *e = d != NULL ? clarus_pack_find(&d->pack, "table/num") : NULL;

    if (e == NULL || e->size < sizeof(clarus_pk_table))
        return NULL;
    *size = e->size;
    return (const clarus_pk_table *)clarus_pack_data(&d->pack, e);
}

int it_num_ready(const clarus_langdata *d)
{
    size_t size;

    return num_table(d, &size) == NULL ? CLARUS_E_DATA : 0;
}

static uint64_t pow10u(int e)
{
    uint64_t v = 1;

    while (e-- > 0)
        v *= 10;
    return v;
}

static int say(const clarus_langdata *d, const char *set, size_t setn, uint64_t n, int depth, clarus_buf *out);

/* The text of rule `base` of set (the cell of the row NAME:BASE). */
static const uint8_t *rule_text(const clarus_pk_table *t, size_t size, const char *set, size_t setn, uint64_t base,
                                size_t *len)
{
    uint8_t key[96];
    char dig[24];
    size_t k = 0, nd = 0;
    int row;

    if (setn + 25 > sizeof key)
        return NULL;
    memcpy(key, set, setn);
    k = setn;
    key[k++] = ':';
    do {
        dig[nd++] = (char)('0' + base % 10);
        base /= 10;
    } while (base != 0);
    while (nd > 0)
        key[k++] = (uint8_t)dig[--nd];
    row = clarus_pk_table_find(t, size, key, k);
    return row < 0 ? NULL : clarus_pk_table_cell(t, size, (uint32_t)row, 1, len);
}

/* Appends the rule text s[0..n) for the number whose quotient is q and remainder r (divisor already taken). */
static int run_text(const clarus_langdata *d, const char *own, size_t ownn, const uint8_t *s, size_t n, uint64_t whole,
                    uint64_t q, uint64_t r, int depth, clarus_buf *out)
{
    size_t i = 0;
    int rc;

    while (i < n) {
        uint8_t c = s[i];

        if (c == '[') {
            size_t j = i + 1, nest = 1;

            while (j < n && nest > 0) {
                nest += s[j] == '[';
                nest -= s[j] == ']';
                j++;
            }
            if (nest != 0)
                return CLARUS_E_DATA;
            if (r != 0 && (rc = run_text(d, own, ownn, s + i + 1, j - i - 2, whole, q, r, depth, out)) != 0)
                return rc;
            i = j;
        } else if (c == '<' || c == '>') {
            uint8_t close = c;
            size_t j = i + 1;
            uint64_t v = c == '<' ? q : r;

            if (j < n && s[j] == close) {                   /* << and >>: the rule's own set */
                if ((rc = say(d, own, ownn, v, depth + 1, out)) != 0)
                    return rc;
                i = j + 1;
            } else {                                        /* <%name< and >%%name> */
                size_t k = j;

                while (k < n && s[k] != close)
                    k++;
                if (k >= n)
                    return CLARUS_E_DATA;
                if ((rc = say(d, (const char *)s + j, k - j, v, depth + 1, out)) != 0)
                    return rc;
                i = k + 1;
            }
        } else if (c == '=') {
            size_t k = i + 1;

            while (k < n && s[k] != '=')
                k++;
            if (k >= n || s[i + 1] != '%')
                return CLARUS_E_DATA;                          /* =#,##0= : a number too large for words */
            if ((rc = say(d, (const char *)s + i + 1, k - i - 1, whole, depth + 1, out)) != 0)
                return rc;
            i = k + 1;
        } else if (c == '$' && i + 1 < n && s[i + 1] == '(') {
            /* $(cardinal,one{A}other{B})$ : A for a quotient of one, else B */
            size_t k = i + 2, oa = 0, ob = 0, la = 0, lb = 0;

            while (k + 3 < n && !(s[k] == '{' && k >= 3 && memcmp(s + k - 3, "one", 3) == 0))
                k++;
            oa = k + 1;
            while (k < n && s[k] != '}')
                k++;
            la = k - oa;
            while (k + 5 < n && !(s[k] == '{' && memcmp(s + k - 5, "other", 5) == 0))
                k++;
            ob = k + 1;
            while (k < n && s[k] != '}')
                k++;
            lb = k - ob;
            while (k + 1 < n && !(s[k] == ')' && s[k + 1] == '$'))
                k++;
            if (q == 1 ? clarus_buf_append(out, s + oa, la) : clarus_buf_append(out, s + ob, lb))
                return CLARUS_E_NOMEM;
            i = k + 2;
        } else {
            if (clarus_buf_putc(out, (char)c) != 0)
                return CLARUS_E_NOMEM;
            i++;
        }
    }
    return 0;
}

static int say(const clarus_langdata *d, const char *set, size_t setn, uint64_t n, int depth, clarus_buf *out)
{
    size_t size = 0, len = 0, blen = 0, i = 0;
    const clarus_pk_table *t = num_table(d, &size);
    const uint8_t *bases, *text;
    uint64_t base = 0, b = 0;
    int row, e = 0;

    if (t == NULL || depth > MAX_DEPTH)
        return CLARUS_E_DATA;
    row = clarus_pk_table_find(t, size, (const uint8_t *)set, setn);
    if (row < 0)
        return CLARUS_E_DATA;
    bases = clarus_pk_table_cell(t, size, (uint32_t)row, 1, &blen);
    if (bases == NULL)
        return CLARUS_E_DATA;
    while (i <= blen) {                                     /* the largest base not above n */
        if (i == blen || bases[i] == ',') {
            if (b <= n)
                base = b;
            b = 0;
        } else {
            b = b * 10 + (uint64_t)(bases[i] - '0');
        }
        i++;
    }
    text = rule_text(t, size, set, setn, base, &len);
    if (text == NULL)
        return CLARUS_E_DATA;
    for (uint64_t x = base; x >= 10; x /= 10)
        e++;
    {
        uint64_t div = base == 0 ? 1 : pow10u(e);

        /* a rule of a base below ten, or the first of a set, takes the whole number as its remainder */
        if (div == 0)
            div = 1;
        return run_text(d, set, setn, text, len, n, clarus_udiv64(n, div), clarus_umod64(n, div), depth, out);
    }
}

/* ---- the reader ---------------------------------------------------------------------------------- */

/* The words of b said, one text at a time. The number 1 before a noun (un, uno, una) is not the article: it is
   emitted in capital letters (which the word reader folds to small ones) so that the closed-class table, whose keys
   are small letters, does not find it, and it keeps the accent a number has. */
static int emit(clarus_front *fe, clarus_buf *b)
{
    size_t i = 0, run = 0;
    int rc = 0;

    while (rc >= 0 && i <= b->len) {
        size_t e = i;

        while (e < b->len && b->p[e] != ' ')
            e++;
        if ((e - i == 2 && memcmp(b->p + i, "un", 2) == 0) || (e - i == 3 && (memcmp(b->p + i, "uno", 3) == 0 || memcmp(b->p + i, "una", 3) == 0))) {
            uint8_t w[4] = { 0, 0, 0, 0 };

            if (i > run && (rc = clarus_front_emit_text(fe, b->p + run, i - run, SKIP_ALL)) < 0)
                break;
            for (size_t k = 0; k < e - i; k++)
                w[k] = (uint8_t)(b->p[i + k] - 32);
            rc = clarus_front_emit_word(fe, w, e - i, 0);
            run = e + 1;
        }
        i = e + 1;
    }
    if (rc >= 0 && run < b->len)
        rc = clarus_front_emit_text(fe, b->p + run, b->len - run, SKIP_ALL);
    clarus_buf_clear(b);
    return rc < 0 ? rc : 0;
}

/* The words of v as the CLDR's spell-out rules give them (one word, as Italian writes it), appended to out. */
int it_number_text(const clarus_langdata *d, uint64_t v, clarus_buf *out)
{
    return say(d, "%spellout-numbering", 19, v, 0, out);
}

/* The ordinal of v (primo, secondo, ventunesimo ...), in the masculine or the feminine. */
int it_ordinal_text(const clarus_langdata *d, uint64_t v, bool feminine, clarus_buf *out)
{
    return say(d, feminine ? "%spellout-ordinal-feminine" : "%spellout-ordinal-masculine", feminine ? 26 : 27, v, 0, out);
}

/* ---- multi-word number grouping ----------------------------------------------------------------- */

static int cat(clarus_buf *b, const char *s)
{
    size_t n = strlen(s);

    return n != 0 && clarus_buf_append(b, (const uint8_t *)s, n) != 0 ? CLARUS_E_NOMEM : 0;
}

static int sp(clarus_buf *b)
{
    return b->len != 0 && b->p[b->len - 1] != ' ' && clarus_buf_putc(b, ' ') != 0 ? CLARUS_E_NOMEM : 0;
}

static bool split_hundreds(uint64_t v)
{
    uint64_t r = clarus_umod64(v, 100);

    return v >= 100 && r >= 10 && r <= 19;
}

/* v < 1000: separates teen remainders 10..19 as their own word after hundreds. */
static int below_1000(const clarus_langdata *d, uint64_t v, clarus_buf *b)
{
    int rc;

    if (!split_hundreds(v))
        return it_number_text(d, v, b);
    if ((rc = it_number_text(d, v - clarus_umod64(v, 100), b)) != 0 || (rc = sp(b)) != 0)
        return rc;
    return it_number_text(d, clarus_umod64(v, 100), b);
}

/* The thousands, millions or billions part q (below 1000) of a number: q times the scale as one phrase, the
   hundreds apart from a remainder of 10 to 19. */
static int scaled(const clarus_langdata *d, uint64_t q, uint64_t scale, clarus_buf *b)
{
    int rc;

    if (scale == 1000 && q == 1)
        return it_number_text(d, 1000, b);
    if (!split_hundreds(q))
        return it_number_text(d, q * scale, b);
    if ((rc = it_number_text(d, q - clarus_umod64(q, 100), b)) != 0 || (rc = sp(b)) != 0)
        return rc;
    return it_number_text(d, clarus_umod64(q, 100) * scale, b);
}

/* v < 10^12. The word `e` follows a million or a billion that has a remainder; a thousand does not take it
   (1,001 is `mille uno`), and the thousands part of a number is one word (`duemila`) with its remainder after it. */
static int words(const clarus_langdata *d, uint64_t v, clarus_buf *b)
{
    static const uint64_t S[] = { 1000000000ull, 1000000ull, 1000ull };
    int rc;

    for (size_t k = 0; k < 3; k++) {
        uint64_t q, r;

        if (v < S[k])
            continue;
        q = clarus_udiv64(v, S[k]);
        r = clarus_umod64(v, S[k]);
        if ((rc = scaled(d, q, S[k], b)) != 0)
            return rc;
        if (r == 0)
            return 0;
        if ((rc = sp(b)) != 0 || (S[k] >= 1000000ull && (rc = cat(b, "e ")) != 0))
            return rc;
        return words(d, r, b);
    }
    return below_1000(d, v, b);
}

static bool isd(uint8_t c) { return c >= '0' && c <= '9'; }

static int digits_buf(const clarus_langdata *d, const uint8_t *s, size_t n, clarus_buf *b)
{
    int rc = 0;

    for (size_t i = 0; i < n && rc == 0; i++) {
        if ((rc = sp(b)) == 0)
            rc = it_number_text(d, (uint64_t)(s[i] - '0'), b);
    }
    return rc;
}

static uint64_t value_of(const uint8_t *s, size_t n)
{
    uint64_t v = 0;

    for (size_t k = 0; k < n; k++)
        v = v * 10 + (uint64_t)(s[k] - '0');
    return v;
}

/* Decimal fraction digits: grouped left-to-right in pairs (final 3 if odd >= 3), or digit by digit
   when starting with 0; consecutive number groups join into one word. */
static int fraction(const clarus_langdata *d, const uint8_t *s, size_t n, clarus_buf *b)
{
    size_t i = 0;
    bool joined = false;
    int rc;

    if (s[0] == '0')
        return digits_buf(d, s, n, b);
    while (i < n) {
        size_t g = (n - i == 3 || n - i == 1) ? n - i : 2;

        if (s[i] == '0') {
            if ((rc = digits_buf(d, s + i, g, b)) != 0)
                return rc;
            joined = false;
        } else {
            clarus_buf one = CLARUS_BUF_INIT;

            if ((rc = words(d, value_of(s + i, g), &one)) != 0) {
                clarus_buf_free(&one);
                return rc;
            }
            if (!(joined && g == 2 && strchr((const char *)one.p, ' ') == NULL))
                rc = sp(b);
            if (rc == 0)
                rc = cat(b, (const char *)one.p);
            joined = g == 2;
            clarus_buf_free(&one);
            if (rc != 0)
                return rc;
        }
        i += g;
    }
    return 0;
}

/* ---- the reading of a token that holds digits -------------------------------------------------------- */

typedef struct num {
    uint8_t ip[40];                     /* the integer digits, separators taken out                           */
    size_t  nip;
    size_t  frac, nfrac;                /* the digits after the comma or point: where, how many               */
    uint8_t sep;                        /* 0, ',' or '.'                                                      */
    bool    grouped;
    size_t  end;                        /* the byte after the number                                          */
} num;

/* A number at s[i..n): digits, with full stops as thousands separators when every group after the first has
   three digits and the first one to three, then at most one decimal comma, or a single full stop before digits
   that are not a group of three. 0 if there is none. */
static bool parse_num(const uint8_t *s, size_t n, size_t i, num *r)
{
    size_t a = i, k, first = 0, dots = 0;

    memset(r, 0, sizeof *r);
    if (i >= n || !isd(s[i]))
        return false;
    for (k = i; k < n && (isd(s[k]) || (s[k] == '.' && k + 1 < n && isd(s[k + 1]))); k++)
        dots += s[k] == '.';
    r->end = k;
    for (size_t t = a; t < r->end && s[t] != '.'; t++)
        first++;
    if (dots != 0) {
        bool group = first >= 1 && first <= 3;

        for (size_t t = a + first; group && t < r->end;) {
            if (s[t] != '.' || t + 3 >= r->end || !isd(s[t + 1]) || !isd(s[t + 2]) || !isd(s[t + 3]) ||
                (t + 4 < r->end && s[t + 4] != '.'))
                group = false;
            else
                t += 4;
        }
        if (group) {
            r->grouped = true;
        } else if (dots == 1) {
            r->sep = '.';
            r->frac = a + first + 1;
            r->nfrac = r->end - r->frac;
            for (size_t t = a; t < a + first; t++)
                r->ip[r->nip++] = s[t];
            return r->nip <= sizeof r->ip;
        } else {
            return false;
        }
    }
    for (size_t t = a; t < r->end; t++)
        if (isd(s[t])) {
            if (r->nip >= sizeof r->ip)
                return false;
            r->ip[r->nip++] = s[t];
        }
    if (r->end + 1 < n && s[r->end] == ',' && isd(s[r->end + 1])) {
        r->sep = ',';
        r->frac = r->end + 1;
        for (r->nfrac = 0; r->frac + r->nfrac < n && isd(s[r->frac + r->nfrac]); r->nfrac++)
            ;
        r->end = r->frac + r->nfrac;
    }
    return true;
}

/* The words of the number r read from s: the integer part, and a comma or a point and what follows. one: the
   word to say for a bare 1. */
static int number_words(const clarus_langdata *d, const uint8_t *s, const num *r, const char *one, clarus_buf *b)
{
    int rc;

    if (r->nip > 12 || (r->ip[0] == '0' && r->nip > 1 && !r->grouped)) {
        rc = digits_buf(d, r->ip, r->nip, b);
    } else if (r->nip == 1 && r->ip[0] == '1' && r->sep == 0 && one != NULL) {
        rc = cat(b, one);
    } else {
        rc = words(d, value_of(r->ip, r->nip), b);
    }
    if (rc != 0 || r->sep == 0)
        return rc;
    if ((rc = sp(b)) != 0 || (rc = cat(b, r->sep == ',' ? "virgola" : "punto")) != 0 || (rc = sp(b)) != 0)
        return rc;
    if (r->sep == ',')
        return fraction(d, s + r->frac, r->nfrac, b);
    return s[r->frac] == '0' || r->nfrac > 12 ? digits_buf(d, s + r->frac, r->nfrac, b)
                                              : words(d, value_of(s + r->frac, r->nfrac), b);
}

/* Form of `1` before a following word: `un` before masculine/vowel/h+vowel, `una` before feminine,
   `uno` before s+consonant, z, gn, ps, x, y (does not elide before vowels). */
static const char *one_before(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    uint8_t w[40];
    size_t m = 0;
    clarus_buf nm = CLARUS_BUF_INIT;
    const char *r = "uno";

    for (size_t i = 0; i < n && m < sizeof w; i++) {
        uint8_t c = it_base_letter(s[i]);

        if (c == 0 && (s[i] == '\'' || s[i] == '"' || s[i] == '(' || s[i] == 0x92 || s[i] == 0x93 || s[i] == 0xAB) && m == 0)
            continue;
        if (c == 0)
            break;
        w[m++] = c;
    }
    if (m == 0)
        return "uno";
    if (m == 1 && w[0] != 'a' && w[0] != 'e' && w[0] != 'i' && w[0] != 'o' && w[0] != 'u') {
        if (it_letter_name(d, w[0], &nm) > 0 && nm.len > 0) {            /* a letter: the ending of its name */
            uint8_t last = nm.p[nm.len - 1];

            r = last == 'a' ? "una" : strchr("sz", w[0]) != NULL && false ? "uno" : "un";
        }
        clarus_buf_free(&nm);
        return r;
    }
    if (strchr("aeiou", w[0]) != NULL || (w[0] == 'h' && m > 1 && strchr("aeiou", w[1]) != NULL))
        return "un";
    if (w[m - 1] == 'a' || (m >= 5 && memcmp(w + m - 5, "zione", 5) == 0))
        return "una";
    if ((w[0] == 's' && m > 1 && strchr("aeiou", w[1]) == NULL) || w[0] == 'z' || w[0] == 'x' || w[0] == 'y' ||
        (m > 1 && w[0] == 'g' && w[1] == 'n') || (m > 1 && w[0] == 'p' && w[1] == 's'))
        return "uno";
    return "un";
}

static bool lower_eq(const uint8_t *s, size_t n, const char *t)
{
    if (strlen(t) != n)
        return false;
    for (size_t i = 0; i < n; i++) {
        uint8_t c = s[i];

        if (c >= 'A' && c <= 'Z')
            c = (uint8_t)(c + 32);
        if (c != (uint8_t)t[i])
            return false;
    }
    return true;
}

static bool is_cur(uint8_t c) { return c == 0x80 || c == '$'; }

/* The name of a currency in the amount's number (CLDR), `euro` for any: the table of currencies. */
static int currency_name(const clarus_langdata *d, uint8_t sign, bool one, clarus_buf *b)
{
    const char *code = sign == '$' ? "USD" : "EUR";
    char key[32];
    size_t size = 0, len = 0;
    const clarus_pk_dirent *e = clarus_pack_find(&d->pack, "table/cldr-currency");
    const clarus_pk_table *t;
    int row;
    const uint8_t *cell;

    if (e == NULL)
        return cat(b, sign == '$' ? "dollari" : "euro");
    size = e->size;
    t = (const clarus_pk_table *)clarus_pack_data(&d->pack, e);
    snprintf(key, sizeof key, "%s:name:%s", code, one ? "one" : "other");
    row = clarus_pk_table_find(t, size, (const uint8_t *)key, strlen(key));
    if (row < 0 || (cell = clarus_pk_table_cell(t, size, (uint32_t)row, 1, &len)) == NULL)
        return cat(b, sign == '$' ? "dollari" : "euro");
    return clarus_buf_append(b, cell, len) != 0 ? CLARUS_E_NOMEM : 0;
}

/* The name of month 1 to 12 (CLDR, the format wide form) appended to b. */
static int month_name(const clarus_langdata *d, int m, clarus_buf *b)
{
    char key[24];
    size_t size = 0, len = 0;
    const clarus_pk_dirent *e = clarus_pack_find(&d->pack, "table/cldr-months");
    const clarus_pk_table *t;
    int row;
    const uint8_t *cell;

    if (e == NULL)
        return CLARUS_E_DATA;
    size = e->size;
    t = (const clarus_pk_table *)clarus_pack_data(&d->pack, e);
    snprintf(key, sizeof key, "format:wide:%02d", m);
    row = clarus_pk_table_find(t, size, (const uint8_t *)key, strlen(key));
    if (row < 0 || (cell = clarus_pk_table_cell(t, size, (uint32_t)row, 1, &len)) == NULL)
        return CLARUS_E_DATA;
    return clarus_buf_append(b, cell, len) != 0 ? CLARUS_E_NOMEM : 0;
}

static bool month_word(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    for (int m = 1; m <= 12; m++) {
        clarus_buf b = CLARUS_BUF_INIT;
        bool eq = month_name(d, m, &b) == 0 && b.p != NULL && lower_eq(s, n, (const char *)b.p);

        clarus_buf_free(&b);
        if (eq)
            return true;
    }
    return false;
}

/* The next token, if it can be read together with this one: there is one, and it has no mark after it. */
static bool next_plain(clarus_front *fe, bool look, clarus_tok *nt)
{
    return look && clarus_front_peek(fe, 1, nt) == 1 && nt->len == nt->body && nt->len != 0 &&
           (nt->flags & (CLARUS_TK_TIGHT_PRON | CLARUS_TK_BEFORE_PRON)) == 0;
}

/* ---- the forms: a time, a date ---------------------------------------------------------------------- */

static bool dig_run(const uint8_t *s, size_t n, size_t i, size_t lo, size_t hi, size_t *end)
{
    size_t k = i;

    while (k < n && isd(s[k]))
        k++;
    *end = k;
    return k - i >= lo && k - i <= hi;
}

/* hh:mm or hh:mm:ss time format (hour 0..24, minutes/seconds 00..59). */
static int try_time(clarus_front *fe, const uint8_t *s, size_t n, bool look)
{
    const clarus_langdata *d = clarus_front_data(fe);
    size_t e1, e2, e3 = 0;
    uint64_t h, m, sec = 0;
    clarus_buf b = CLARUS_BUF_INIT;
    clarus_tok nt;
    int rc, ampm = 0;

    if (!dig_run(s, n, 0, 1, 2, &e1) || e1 >= n || s[e1] != ':' || !dig_run(s, n, e1 + 1, 2, 2, &e2))
        return 0;
    if (e2 < n && s[e2] == ':') {
        if (!dig_run(s, n, e2 + 1, 2, 2, &e3) || e3 != n)
            return 0;
        sec = value_of(s + e2 + 1, 2);
    } else if (e2 != n) {
        return 0;
    }
    h = value_of(s, e1);
    m = value_of(s + e1 + 1, 2);
    if (h > 24 || m > 59 || sec > 59)
        return 0;
    if (next_plain(fe, look, &nt) && m != 0 && sec == 0 && nt.len == 2 && ((nt.s[0] | 32) == 'a' || (nt.s[0] | 32) == 'p') &&
        (nt.s[1] | 32) == 'm')
        ampm = (nt.s[0] | 32) == 'a' ? 1 : 2;
    if ((rc = it_number_text(d, h, &b)) == 0 && m != 0 && (rc = cat(&b, " e ")) == 0)
        rc = words(d, m, &b);
    if (rc == 0 && e3 != 0) {
        if ((rc = cat(&b, " e ")) == 0 && (rc = words(d, sec, &b)) == 0)
            rc = cat(&b, " secondi");
    }
    if (rc == 0 && ampm != 0)
        rc = cat(&b, ampm == 1 ? " della mattina" : (h == 9 || h == 10 || h == 11 || h >= 21) ? " della notte" : " della sera");
    if (rc == 0)
        rc = emit(fe, &b);
    clarus_buf_free(&b);
    if (rc == 0 && ampm != 0)
        rc = clarus_front_consume(fe, 1);
    return rc < 0 ? rc : 1;
}

/* d/m/y, d-m-y or d.m.y with a day of 1 to 31, a month of 1 to 12 and a year of two or four digits. */
static int try_date(clarus_front *fe, const uint8_t *s, size_t n)
{
    const clarus_langdata *d = clarus_front_data(fe);
    size_t e1, e2, e3;
    uint64_t day, mon, year;
    uint8_t sep;
    clarus_buf b = CLARUS_BUF_INIT;
    int rc;

    if (!dig_run(s, n, 0, 1, 2, &e1) || e1 >= n || (s[e1] != '/' && s[e1] != '-' && s[e1] != '.'))
        return 0;
    sep = s[e1];
    if (!dig_run(s, n, e1 + 1, 1, 2, &e2) || e2 >= n || s[e2] != sep || !dig_run(s, n, e2 + 1, 2, 4, &e3) || e3 != n ||
        (e3 - e2 - 1 != 2 && e3 - e2 - 1 != 4))
        return 0;
    day = value_of(s, e1);
    mon = value_of(s + e1 + 1, e2 - e1 - 1);
    year = value_of(s + e2 + 1, e3 - e2 - 1);
    if (day < 1 || day > 31 || mon < 1 || mon > 12)
        return 0;
    if (day == 1)
        rc = cat(&b, "il primo");
    else
        rc = words(d, day, &b);
    if (rc == 0 && (rc = sp(&b)) == 0)
        rc = month_name(d, (int)mon, &b);
    if (rc == 0 && !(e3 - e2 - 1 == 2 && year == 0) && (rc = sp(&b)) == 0)
        rc = words(d, year, &b);
    if (rc == 0)
        rc = emit(fe, &b);
    clarus_buf_free(&b);
    return rc < 0 ? rc : 1;
}

/* ---- it_try_number ----------------------------------------------------------------------------------- */

/* Expands a numeric token core (when `look` is true, inspects and consumes adjacent tokens such as
   currency symbols, spaced thousands groups, or agreement words); returns 1 if handled, 0 to pass. */
int it_try_number(clarus_front *fe, const clarus_tok *tok, bool look)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const uint8_t *s = tok->s;
    size_t n = tok->body, i = 0;
    const char *sign = NULL;
    uint8_t cur = 0;
    num r;
    clarus_buf b = CLARUS_BUF_INIT;
    clarus_tok nt;
    int rc = 0, take = 0;
    const char *one = "uno";
    bool money_after = false, percent = false, degree = false, ordinal = false, fem = false;

    if (n == 0)
        return 0;
    if (n > 1 && isd(s[1]) && (s[0] == '-' || s[0] == '+')) {
        sign = s[0] == '-' ? "meno" : "pi\xF9";
        i = 1;
    } else if (n > 1 && is_cur(s[0]) && isd(s[1])) {
        cur = s[0];
        i = 1;
    } else if (n == 1 && is_cur(s[0]) && look && clarus_front_peek(fe, 1, &nt) == 1 && nt.len > 0 && isd(nt.s[0]) &&
               nt.len != nt.body) {
        return 1;                       /* leading currency sign before punctuated numeric token is skipped */
    } else if (n == 1 && is_cur(s[0]) && next_plain(fe, look, &nt) && nt.len > 0 && isd(nt.s[0])) {
        /* a currency sign, a space, the amount: read the amount's token as this one */
        clarus_tok amount = nt;

        if (!parse_num(amount.s, amount.len, 0, &r) || r.end != amount.len)
            return 0;
        rc = number_words(d, amount.s, &r, "un", &b);
        if (rc == 0 && (rc = sp(&b)) == 0)
            rc = currency_name(d, s[0], r.nip == 1 && r.ip[0] == '1' && r.sep == 0, &b);
        if (rc == 0 && (rc = emit(fe, &b)) == 0)
            rc = clarus_front_consume(fe, 1);
        clarus_buf_free(&b);
        return rc < 0 ? rc : 1;
    }
    if (i == 0 && isd(s[0])) {
        if ((rc = try_time(fe, s, n, look)) != 0)
            return rc;
        if ((rc = try_date(fe, s, n)) != 0)
            return rc;
    }
    if (i >= n || !parse_num(s, n, i, &r))
        return 0;
    if (r.end != n) {
        size_t rest = n - r.end;
        const uint8_t *t = s + r.end;

        if (rest == 1 && (t[0] == '%')) {
            percent = true;
        } else if (rest == 1 && t[0] == 0xB0) {
            degree = true;
        } else if (rest == 2 && t[0] == 0xB0 && (t[1] == 'C' || t[1] == 'F')) {
            degree = true;
        } else if (rest == 1 && (t[0] == 0xBA || t[0] == 0xAA || t[0] == 'o' || t[0] == 'a') && r.sep == 0 && sign == NULL &&
                   cur == 0 && r.nip <= 12) {
            ordinal = true;
            fem = t[0] == 0xAA || t[0] == 'a';
        } else {
            return 0;
        }
    }
    if (look && !percent && !degree && !ordinal && sign == NULL && cur == 0 && r.sep == 0 && r.nip == 1 && r.ip[0] == '1' &&
        clarus_front_peek(fe, 1, &nt) == 1) {
        one = month_word(d, nt.s, nt.body) ? "primo" : one_before(d, nt.s, nt.len);
    } else if (look && !ordinal && cur == 0 && r.sep == 0 && !r.grouped && r.nip >= 1 && r.nip <= 3 && r.ip[0] != '0' && r.end == n &&
               next_plain(fe, look, &nt) && nt.len == 3 && isd(nt.s[0]) && isd(nt.s[1]) && isd(nt.s[2])) {
        /* space-separated thousands groups (e.g. 10 000) */
        size_t k = 1;
        clarus_tok more;
        uint8_t digs[12];
        size_t nd = r.nip;

        memcpy(digs, r.ip, r.nip);
        for (;;) {
            if (nd + 3 > sizeof digs)
                break;
            memcpy(digs + nd, nt.s, 3);
            nd += 3;
            if (clarus_front_peek(fe, (int)k + 1, &more) != 1 || more.len != 3 || more.body != 3 || !isd(more.s[0]) || !isd(more.s[1]) ||
                !isd(more.s[2]))
                break;
            k++;
            nt = more;
        }
        if (sign != NULL && (rc = cat(&b, sign)) == 0)
            rc = sp(&b);
        if (rc == 0)
            rc = words(d, value_of(digs, nd), &b);
        if (rc == 0)
            rc = emit(fe, &b);
        clarus_buf_free(&b);
        if (rc == 0)
            rc = clarus_front_consume(fe, (unsigned)k);
        return rc < 0 ? rc : 1;
    }
    if (ordinal) {
        rc = say(d, fem ? "%spellout-ordinal-feminine" : "%spellout-ordinal-masculine", fem ? 26 : 27, value_of(r.ip, r.nip), 0, &b);
        if (rc == 0)
            rc = emit(fe, &b);
        clarus_buf_free(&b);
        return rc < 0 ? rc : 1;
    }
    if (cur == 0 && !percent && !degree && next_plain(fe, look, &nt) && nt.len == 1 && is_cur(nt.s[0])) {
        money_after = true;
        take = 1;
    } else if (cur == 0 && !degree && next_plain(fe, look, &nt) && nt.len == 1 && nt.s[0] == '%') {
        percent = true;
        take = 1;
    }
    if (sign != NULL && (rc = cat(&b, sign)) == 0)
        rc = sp(&b);
    if (cur != 0 || money_after) {
        uint8_t csign = cur != 0 ? cur : nt.s[0];
        bool is_one = r.nip == 1 && r.ip[0] == '1' && r.sep == 0;
        size_t cents = 0;

        /* euro and cents: the decimals of an amount are cents, one digit a tens figure */
        if (r.sep == ',' && r.nfrac <= 2) {
            uint8_t cs[2] = { s[r.frac], r.nfrac == 2 ? s[r.frac + 1] : (uint8_t)'0' };

            r.sep = 0;
            cents = (size_t)value_of(cs, 2);
        }
        if (rc == 0)
            rc = number_words(d, s, &r, "un", &b);
        if (rc == 0 && (rc = sp(&b)) == 0)
            rc = currency_name(d, csign, is_one, &b);
        if (rc == 0 && cents != 0 && (rc = cat(&b, " e ")) == 0 && (rc = words(d, cents, &b)) == 0)
            rc = cat(&b, cents == 1 ? " centesimo" : " centesimi");
    } else {
        if (rc == 0)
            rc = number_words(d, s, &r, one, &b);
        if (rc == 0 && percent)
            rc = cat(&b, " per cento");
        if (rc == 0 && degree) {
            bool one_deg = r.nip == 1 && r.ip[0] == '1' && r.sep == 0;
            size_t rest = n - r.end;

            rc = cat(&b, one_deg ? " grado" : " gradi");
            if (rc == 0 && rest == 2 && (rc = sp(&b)) == 0)     /* the scale by the name of its letter (text-letters.tsv) */
                rc = it_letter_name(d, s[r.end + 1], &b) < 0 ? CLARUS_E_NOMEM : 0;
        }
    }
    if (rc == 0)
        rc = emit(fe, &b);
    clarus_buf_free(&b);
    if (rc == 0 && take != 0)
        rc = clarus_front_consume(fe, (unsigned)take);
    return rc < 0 ? rc : 1;
}
