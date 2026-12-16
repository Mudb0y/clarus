/*
 * lang/pt/src/numfmt.c -- Brazilian Portuguese formatted number reader: dates, times, currency,
 * fractions, space-grouped numbers, Roman numerals, and non-text emoticons.
 *
 * Dates are read day-month-year with Portuguese connectors; times as hours and minutes; currencies
 * as amount plus CLDR currency name (text-cldr-currency.tsv; singular only for 1); mixed numbers as
 * integer + e + ordinal fraction. Standalone Roman numerals I, V, VI, and X stay letters/words to
 * avoid false positives. Number word generation delegates to num.c.
 */
#include <stdio.h>
#include <string.h>

#include "lang/langdata.h"
#include "pack/schema.h"
#include "pt.h"
#include "pt_int.h"

/* ---- helpers --------------------------------------------------------------------------------------- */

static uint32_t digit_end(const clarus_langdata *d, const uint8_t *s, uint32_t i, uint32_t b)
{
    while (i < b && pt_is_digit(d, s[i]))
        i++;
    return i;
}

static bool is_sep(uint8_t c) { return c == '/' || c == '-' || c == '.'; }

static int finish(clarus_front *fe, pt_nc *c, clarus_buf *out)
{
    int rc = c->err;

    if (rc == 0 && out->len != 0)
        rc = clarus_front_emit_text(fe, out->p, out->len, PT_SKIP_ALL);
    clarus_buf_free(out);
    return rc;
}

/* ---- dates ------------------------------------------------------------------------------------------ */

/* day, month and year, written d/m/yyyy, d/m/yy with a month from 1 to 12, the same separator between them: said as the
   day, do, the month, de, the year. The first of the month is the ordinal. */
static int try_date(clarus_front *fe, const uint8_t *s, uint32_t a, uint32_t b)
{
    const clarus_langdata *d = clarus_front_data(fe);
    uint32_t p[4], e;
    clarus_buf out = CLARUS_BUF_INIT;
    pt_nc c;
    unsigned day, month;
    int rc;

    p[0] = a;
    e = digit_end(d, s, a, b);
    if (e == a || e - a > 2 || e >= b || !is_sep(s[e]))
        return 0;
    p[1] = e + 1;
    {
        uint32_t e1 = digit_end(d, s, p[1], b);

        if (e1 == p[1] || e1 - p[1] > 2 || e1 >= b || s[e1] != s[e])
            return 0;
        p[2] = e1 + 1;
        {
            uint32_t e2 = digit_end(d, s, p[2], b);

            if (e2 != b || (e2 - p[2] != 2 && e2 - p[2] != 4))
                return 0;
            p[3] = e2;
        }
        day = (unsigned)pt_digits_value(s + p[0], e - p[0]);
        month = (unsigned)pt_digits_value(s + p[1], e1 - p[1]);
        if (month > 12)
            return 0;
        if (pt_nc_init(&c, d, &out) != 0)
            return CLARUS_E_DATA;
        if (day == 1)
            pt_nc_ord(&c, 1, false);
        else
            pt_nc_card(&c, day, false);
        pt_nc_z(&c, " do ");
        pt_nc_card(&c, month, false);
        pt_nc_z(&c, " de ");
        pt_nc_run(&c, s + p[2], p[3] - p[2], false);
    }
    rc = finish(fe, &c, &out);
    return rc < 0 ? rc : 1;
}

/* ---- times ------------------------------------------------------------------------------------------ */

/* hh:mm, hhHmm and hhH: hours, and e and the minutes, or horas. Thirty minutes are meia. The hours one and two are feminine. */
static int try_time(clarus_front *fe, const uint8_t *s, uint32_t a, uint32_t b)
{
    const clarus_langdata *d = clarus_front_data(fe);
    uint32_t e = digit_end(d, s, a, b), m0, m1;
    clarus_buf out = CLARUS_BUF_INIT;
    pt_nc c;
    unsigned h, mm = 0;
    bool minutes = false;
    int rc;

    if (e == a || e - a > 2 || e >= b)
        return 0;
    if (s[e] != ':' && s[e] != 'h' && s[e] != 'H')
        return 0;
    h = (unsigned)pt_digits_value(s + a, e - a);
    m0 = e + 1;
    if (m0 == b) {
        if (s[e] == ':')
            return 0;
    } else {
        m1 = digit_end(d, s, m0, b);
        if (m1 - m0 != 2)
            return 0;
        mm = (unsigned)pt_digits_value(s + m0, 2);
        minutes = true;
        if (m1 != b) {
            if (!(b - m1 == 3 && (s[m1] == 'm' || s[m1] == 'M') && (s[m1 + 1] == 'i' || s[m1 + 1] == 'I') &&
                  (s[m1 + 2] == 'n' || s[m1 + 2] == 'N')))
                return 0;
        }
    }
    if (pt_nc_init(&c, d, &out) != 0)
        return CLARUS_E_DATA;
    pt_nc_card(&c, h, h == 1 || h == 2);
    if (minutes && mm == 30) {
        pt_nc_z(&c, " e meia");
    } else if (minutes && mm != 0) {
        pt_nc_z(&c, " e ");
        pt_nc_card(&c, mm, false);
    } else {
        pt_nc_z(&c, h == 1 ? " hora" : " horas");
    }
    rc = finish(fe, &c, &out);
    return rc < 0 ? rc : 1;
}

/* ---- money ------------------------------------------------------------------------------------------ */

/* The currency's name in the singular or the plural: the first word of CLDR's display name, in small letters. */
static void currency_name(pt_nc *c, const char *code, bool plural)
{
    char key[24];
    const uint8_t *nm;
    size_t n;

    snprintf(key, sizeof key, "%s:name:%s", code, plural ? "other" : "one");
    if (!pt_cell(c->d, "cldr-currency", (const uint8_t *)key, strlen(key), 1, &nm, &n))
        return;
    for (size_t i = 0; i < n && nm[i] != ' '; i++) {
        char ch = (char)pt_lower(c->d, nm[i]);

        pt_nc_add(c, &ch, 1);
    }
}

/* The cent: the annotation of the cent sign, in the plural unless one. */
static void cents_name(pt_nc *c, bool plural)
{
    const uint8_t *nm;
    size_t n;
    uint8_t sign = 0xA2;

    if (!pt_symbol_name(c->d, sign, &nm, &n))
        return;
    pt_nc_add(c, (const char *)nm, n);
    if (plural)
        pt_nc_z(c, "s");
}

/* Is the word a scale word of the number table (mil, a million, and so on), singular or plural? */
static bool scale_word(const clarus_langdata *d, const uint8_t *w, size_t n, bool *thousand)
{
    static const char *const K[] = { "s:1000", "s:1000000", "s:1000000000", "s:1000000000000", "s:1000000000000000" };

    for (unsigned i = 0; i < sizeof K / sizeof K[0]; i++)
        for (uint32_t col = 1; col <= 2; col++) {
            const uint8_t *f;
            size_t len;

            if (pt_cell(d, "num", (const uint8_t *)K[i], strlen(K[i]), col, &f, &len) && len == n && memcmp(f, w, n) == 0) {
                *thousand = i == 0;
                return true;
            }
        }
    return false;
}

/* The amount that starts at s[a]: whole digits (grouped by full stops or not), and a comma with the cents. Fills the digits
   of the whole part, and the decimals after the comma. Returns the end of the amount, or 0 if there is no amount there. */
static uint32_t amount_at(const clarus_langdata *d, const uint8_t *s, uint32_t a, uint32_t b, uint8_t *whole, size_t *nw,
                          uint8_t *dec, size_t *nd)
{
    uint32_t i = a, e = digit_end(d, s, a, b);
    size_t k = 0;
    bool dots = false;

    *nw = *nd = 0;
    if (e == a)
        return 0;
    for (; i < e && k < 40; i++)
        whole[k++] = s[i];
    while (e + 3 < b + 0 && s[e] == '.' && digit_end(d, s, e + 1, b) == e + 4 && (e + 4 >= b || !pt_is_digit(d, s[e + 4]))) {
        for (uint32_t j = e + 1; j < e + 4 && k < 40; j++)
            whole[k++] = s[j];
        e += 4;
        dots = true;
    }
    (void)dots;
    if (e + 1 < b && s[e] == ',' && pt_is_digit(d, s[e + 1])) {
        uint32_t f = digit_end(d, s, e + 1, b);

        for (uint32_t j = e + 1; j < f && *nd < 20; j++)
            dec[(*nd)++] = s[j];
        e = f;
    }
    *nw = k;
    return e;
}

/* A currency symbol with an amount: in one token (R$5,00) or in two (R$ and the amount). The amount is said, then the name of the
   currency: the singular for one, else the plural; the cents after an e. */
static int try_money(clarus_front *fe, const clarus_tok *tok, uint32_t a, uint32_t b)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const uint8_t *s = tok->s;
    uint32_t n = 0, e;
    char code[4];
    clarus_tok nx;
    const uint8_t *amt;
    uint32_t aa, ab;
    uint8_t whole[48], dec[24];
    size_t nw, nd;
    bool two = false;
    clarus_buf out = CLARUS_BUF_INIT;
    pt_nc c;
    unsigned long long iv, cv = 0;
    int rc;

    /* Avoid scanning the currency table for ordinary words. An amount must end
       this token in a digit, or start the next token immediately after the symbol. */
    bool next_amount = tok->len == b && clarus_front_peek(fe, 1, &nx) == 1 && nx.len != 0 && pt_is_digit(d, nx.s[0]);

    if (!pt_is_digit(d, s[b - 1]) && !next_amount)
        return 0;
    if (!pt_currency_symbol(d, s, a, b, code, &n))
        return 0;
    if (a + n == b) {                                   /* the symbol alone: the amount is the next token's */
        if (!next_amount)
            return 0;
        amt = nx.s;
        aa = 0;
        ab = nx.body;
        while (ab > 0 && (nx.s[ab - 1] == '.' || nx.s[ab - 1] == ',' || nx.s[ab - 1] == ';' || nx.s[ab - 1] == ':'))
            ab--;
        two = true;
    } else {
        amt = s;
        aa = a + n;
        ab = b;
    }
    e = amount_at(d, amt, aa, ab, whole, &nw, dec, &nd);
    if (e != ab || nw == 0 || nw > 15)
        return 0;
    iv = pt_digits_value(whole, nw);
    if (nd != 0 && nd != 2)
        return 0;                                       /* one decimal or three: not an amount of money */
    if (nd == 2)
        cv = pt_digits_value(dec, 2);
    if (pt_nc_init(&c, d, &out) != 0)
        return CLARUS_E_DATA;
    {
        bool plural_scale = false;
        clarus_tok sc;
        uint8_t w[32];
        size_t nwd = 0;
        bool thousand = false, have_scale = false;

        if (nd == 0 && clarus_front_peek(fe, two ? 2 : 1, &sc) == 1) {
            while (nwd < sc.len && nwd < sizeof w && pt_is_letter(d, sc.s[nwd])) {
                w[nwd] = pt_lower(d, sc.s[nwd]);
                nwd++;
            }
            have_scale = nwd > 0 && nwd < sizeof w && nwd == sc.body && scale_word(d, w, nwd, &thousand);
        }
        if (have_scale) {
            pt_nc_card(&c, iv, false);
            pt_nc_z(&c, " ");
            pt_nc_add(&c, (const char *)w, nwd);
            if (!thousand)
                pt_nc_z(&c, " de ");
            else
                pt_nc_z(&c, " ");
            plural_scale = true;
            currency_name(&c, code, plural_scale);
            if ((rc = c.err) == 0 && out.len != 0)
                rc = clarus_front_emit_text(fe, out.p, out.len, PT_SKIP_ALL);
            clarus_buf_free(&out);
            if (rc < 0)
                return rc;
            if ((rc = clarus_front_consume(fe, two ? 2u : 1u)) != 0)
                return rc;
            if (two) {
                if (nx.len > ab && (rc = pt_tail(fe, &nx, ab)) != 0)
                    return rc;
            }
            if (sc.len > nwd && (rc = pt_tail(fe, &sc, (uint32_t)nwd)) != 0)
                return rc;
            return 1;
        }
    }
    if (cv == 0) {
        pt_nc_card(&c, iv, false);
        pt_nc_z(&c, " ");
        if (iv >= 1000000 && iv % 1000000 == 0)
            pt_nc_z(&c, "de ");
        currency_name(&c, code, iv != 1);
    } else {
        if (iv != 0) {
            pt_nc_card(&c, iv, false);
            pt_nc_z(&c, " ");
            currency_name(&c, code, iv != 1);
            pt_nc_z(&c, " e ");
        }
        pt_nc_card(&c, cv, false);
        pt_nc_z(&c, " ");
        cents_name(&c, cv != 1);
    }
    if ((rc = c.err) == 0)
        rc = clarus_front_emit_text(fe, out.p, out.len, PT_SKIP_ALL);
    clarus_buf_free(&out);
    if (rc < 0)
        return rc;
    if (two) {
        if ((rc = clarus_front_consume(fe, 1)) != 0)
            return rc;
        if (nx.len > ab && (rc = pt_tail(fe, &nx, ab)) != 0)
            return rc;
    }
    return 1;
}

/* ---- fractions -------------------------------------------------------------------------------------- */

/* The fraction num/den by the ordinal of its denominator: a half, a third, a quarter and the ordinals after: the plural for
   a numerator above one. */
static void say_fraction(pt_nc *c, unsigned num, unsigned den)
{
    if (den == 2) {
        pt_nc_z(c, num == 1 ? "meio" : "meios");
        return;
    }
    pt_nc_card(c, num, false);
    pt_nc_z(c, " ");
    if (den == 3) {
        pt_nc_z(c, num == 1 ? "ter\xE7o" : "ter\xE7os");
        return;
    }
    pt_nc_ord(c, den, false);
    if (num != 1)
        pt_nc_z(c, "s");
}

/* The signs of a quarter, a half and three quarters, and a whole number and a fraction (1 1/2) written with a space. */
static int try_fraction(clarus_front *fe, const clarus_tok *tok, uint32_t a, uint32_t b)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const uint8_t *s = tok->s;
    clarus_buf out = CLARUS_BUF_INIT;
    pt_nc c;
    int rc;

    if (b == a + 1 && (s[a] == 0xBC || s[a] == 0xBD || s[a] == 0xBE)) {
        if (pt_nc_init(&c, d, &out) != 0)
            return CLARUS_E_DATA;
        if (s[a] == 0xBC) say_fraction(&c, 1, 4);
        else if (s[a] == 0xBD) say_fraction(&c, 1, 2);
        else say_fraction(&c, 3, 4);
        rc = finish(fe, &c, &out);
        return rc < 0 ? rc : 1;
    }
    /* N and then a/b with b from 2 to 9 and a below b */
    {
        clarus_tok nx;
        uint32_t e = digit_end(d, s, a, b);
        unsigned num, den;

        if (e != b || b != tok->len || b - a > 6 || s[a] == '0' || clarus_front_peek(fe, 1, &nx) != 1)
            return 0;
        if (nx.body != 3 || !pt_is_digit(d, nx.s[0]) || nx.s[1] != '/' || !pt_is_digit(d, nx.s[2]))
            return 0;
        num = (unsigned)(nx.s[0] - '0');
        den = (unsigned)(nx.s[2] - '0');
        if (den < 2 || num < 1 || num >= den)
            return 0;
        if (pt_nc_init(&c, d, &out) != 0)
            return CLARUS_E_DATA;
        pt_nc_card(&c, pt_digits_value(s + a, b - a), false);
        pt_nc_z(&c, " e ");
        say_fraction(&c, num, den);
        if ((rc = c.err) == 0)
            rc = clarus_front_emit_text(fe, out.p, out.len, PT_SKIP_ALL);
        clarus_buf_free(&out);
        if (rc < 0)
            return rc;
        if ((rc = clarus_front_consume(fe, 1)) != 0)
            return rc;
        if (nx.len > nx.body && (rc = pt_tail(fe, &nx, nx.body)) != 0)
            return rc;
        return 1;
    }
}

/* A number written with spaces for thousands: 1 000, 12 345 678: the groups after the first of three digits. */
static int try_spaced(clarus_front *fe, const clarus_tok *tok, uint32_t a, uint32_t b)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const uint8_t *s = tok->s;
    uint8_t digits[40];
    size_t n = 0;
    int ngroups = 0;
    clarus_tok g, last = { 0 };
    clarus_buf out = CLARUS_BUF_INIT;
    pt_nc c;
    bool fem;
    uint8_t w[40];
    size_t nwd;
    bool cap;
    int rc;

    if (digit_end(d, s, a, b) != b || b != tok->len || b - a > 3 || s[a] == '0')
        return 0;
    memcpy(digits, s + a, b - a);
    n = b - a;
    for (int i = 1; i <= 4; i++) {
        bool marks = true;

        if (clarus_front_peek(fe, i, &g) != 1 || digit_end(d, g.s, 0, g.len) != 3)
            break;
        for (uint32_t j = 3; j < g.len; j++)
            if (!(g.s[j] == '.' || g.s[j] == ',' || g.s[j] == ';' || g.s[j] == ':' || g.s[j] == '!' || g.s[j] == '?'))
                marks = false;
        if (!marks || n + 3 > sizeof digits)
            break;
        memcpy(digits + n, g.s, 3);
        n += 3;
        ngroups = i;
        last = g;
        if (g.len > 3)
            break;                                      /* a mark after a group ends the number */
    }
    if (ngroups == 0)
        return 0;
    if (pt_nc_init(&c, d, &out) != 0)
        return CLARUS_E_DATA;
    fem = last.len == 3 && pt_next_word(fe, ngroups + 1, w, sizeof w, &nwd, &cap) && pt_fem_ending(d, w, nwd);
    pt_nc_run(&c, digits, n, fem);
    if ((rc = c.err) == 0)
        rc = clarus_front_emit_text(fe, out.p, out.len, PT_SKIP_ALL);
    clarus_buf_free(&out);
    if (rc < 0)
        return rc;
    if ((rc = clarus_front_consume(fe, (unsigned)ngroups)) != 0)
        return rc;
    if (last.len > 3 && (rc = pt_tail(fe, &last, 3)) != 0)
        return rc;
    return 1;
}

/* ---- Roman numerals --------------------------------------------------------------------------------- */

static int roman_digit(uint8_t c)
{
    switch (c) {
    case 'I': return 1; case 'V': return 5; case 'X': return 10; case 'L': return 50;
    case 'C': return 100; case 'D': return 500; case 'M': return 1000;
    default: return 0;
    }
}

/* The value of s[a..b) if it is a Roman numeral written in the canonical way, else 0. */
static unsigned roman_value(const uint8_t *s, uint32_t a, uint32_t b)
{
    unsigned v = 0, last_run = 0;
    uint32_t i = a;
    char rebuilt[32];
    size_t rn = 0;

    (void)last_run;
    while (i < b) {
        int x = roman_digit(s[i]), y;

        if (x == 0)
            return 0;
        y = i + 1 < b ? roman_digit(s[i + 1]) : 0;
        if (y > x) {
            v += (unsigned)(y - x);
            i += 2;
        } else {
            v += (unsigned)x;
            i++;
        }
    }
    /* canonical: write the value back and compare */
    {
        static const struct { unsigned v; const char *r; } T[] = {
            { 1000, "M" }, { 900, "CM" }, { 500, "D" }, { 400, "CD" }, { 100, "C" }, { 90, "XC" }, { 50, "L" },
            { 40, "XL" }, { 10, "X" }, { 9, "IX" }, { 5, "V" }, { 4, "IV" }, { 1, "I" }
        };
        unsigned t = v;

        for (unsigned k = 0; k < sizeof T / sizeof T[0] && t != 0; k++)
            while (t >= T[k].v && rn + 4 < sizeof rebuilt) {
                size_t l = strlen(T[k].r);

                memcpy(rebuilt + rn, T[k].r, l);
                rn += l;
                t -= T[k].v;
            }
    }
    if (rn != b - a || memcmp(rebuilt, s + a, rn) != 0)
        return 0;
    return v;
}

/* A letter token that is a Roman numeral in its context. */
int pt_roman(clarus_front *fe, const uint8_t *s, uint32_t a, uint32_t b, bool whole)
{
    const clarus_langdata *d = clarus_front_data(fe);
    unsigned v;
    bool ordinal, fem = false, cap = false;
    uint8_t w[40];
    size_t nw = 0;
    clarus_buf out = CLARUS_BUF_INIT;
    pt_nc c;
    int rc;

    if (!whole || b <= a)
        return 0;
    for (uint32_t i = a; i < b; i++)
        if (!pt_is_upper(d, s[i]))
            return 0;
    v = roman_value(s, a, b);
    if (v == 0 || v > 39)
        return 0;
    pt_next_word(fe, 1, w, sizeof w, &nw, &cap);
    if (!cap)
        nw = 0;
    fem = nw != 0 && pt_fem_ending(d, w, nw);
    if (v == 1 || v == 5 || v == 6 || v == 10)
        return 0;                                       /* a letter or a word as well: read as one */
    ordinal = v < 10;                                   /* 2 to 4, 7 to 9 */
    if (pt_nc_init(&c, d, &out) != 0)
        return CLARUS_E_DATA;
    if (ordinal)
        pt_nc_ord(&c, v, fem);
    else
        pt_nc_card(&c, v, fem);
    rc = c.err;
    if (rc == 0)
        rc = clarus_front_emit_text(fe, out.p, out.len, PT_SKIP_ALL);
    clarus_buf_free(&out);
    return rc < 0 ? rc : 1;
}

/* ---- the entry -------------------------------------------------------------------------------------- */

/* Eyes, a nose that may be left out, a mouth: a face in characters says nothing. */
bool pt_emoticon(const uint8_t *s, uint32_t a, uint32_t b)
{
    uint32_t n = b - a;

    if (n < 2 || n > 3)
        return false;
    if (s[a] != ':' && s[a] != ';' && s[a] != '=')
        return false;
    if (n == 3 && s[a + 1] != '-' && s[a + 1] != 'o' && s[a + 1] != '^')
        return false;
    return strchr(")(DPp|*", s[b - 1]) != NULL;
}

int pt_fmt_core(clarus_front *fe, const clarus_tok *tok, uint32_t a, uint32_t b)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const uint8_t *s = tok->s;
    int rc;

    if (a >= b)
        return 0;
    if (pt_is_digit(d, s[a])) {
        if ((rc = try_date(fe, s, a, b)) != 0)
            return rc;
        if ((rc = try_time(fe, s, a, b)) != 0)
            return rc;
        if ((rc = try_fraction(fe, tok, a, b)) != 0)
            return rc;
        if ((rc = try_spaced(fe, tok, a, b)) != 0)
            return rc;
    }
    if ((rc = try_money(fe, tok, a, b)) != 0)
        return rc;
    if (b == a + 1 && (s[a] == 0xBC || s[a] == 0xBD || s[a] == 0xBE))
        return try_fraction(fe, tok, a, b);
    return 0;
}
