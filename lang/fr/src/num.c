/*
 * lang/fr/src/num.c -- French number and formatted-token expansion.
 *
 * Cardinals follow Grevisse and Goosse (2016) using vocabulary from table/num (CLDR): 0..16
 * simple, 17..19 dix+unit, 20..60 with `-et-un`, 70..79 soixante+10..19 (`-et-onze`), 80..99
 * quatre-vingt+1..19, `cent` (plural without trailing number), `mille` (never `un mille`),
 * plural `million`/`milliard` nouns. Hyphenated parts below 100 form one compound word; numbers
 * > 12 digits or with a leading zero are read digit by digit. Also handles decimals, signs,
 * space-separated thousands, ordinals, times (`h`/`:`), dates (`/` or `.`), percentages,
 * degrees, currency, CLDR units, numeric ranges, paired telephone numbers, and alphanumeric runs.
 */
#include <stdio.h>
#include <string.h>

#include "fr.h"
#include "fr_chars.h"

/* ---- the vocabulary ------------------------------------------------------------------------------ */

static const clarus_pk_table *table_of(const clarus_langdata *d, const char *name, size_t *size)
{
    const clarus_pk_dirent *ent = d != NULL ? clarus_pack_find(&d->pack, name) : NULL;

    if (ent == NULL || ent->size < sizeof(clarus_pk_table))
        return NULL;
    *size = ent->size;
    return (const clarus_pk_table *)clarus_pack_data(&d->pack, ent);
}

static const char *vocab(const clarus_langdata *d, const char *key, size_t *len)
{
    size_t size;
    const clarus_pk_table *t = table_of(d, "table/num", &size);
    int row;

    if (t == NULL || (row = clarus_pk_table_find(t, size, key, strlen(key))) < 0)
        return NULL;
    return (const char *)clarus_pk_table_cell(t, size, (uint32_t)row, 1, len);
}

/* A field of a CLDR table by its key, copied into out (zero-terminated); false if there is none. */
static bool cldr_get(const clarus_langdata *d, const char *tab, const char *key, char *out, size_t cap)
{
    size_t size, len = 0;
    const clarus_pk_table *t = table_of(d, tab, &size);
    const uint8_t *v;
    int row;

    if (t == NULL || (row = clarus_pk_table_find(t, size, key, strlen(key))) < 0 ||
        (v = clarus_pk_table_cell(t, size, (uint32_t)row, 1, &len)) == NULL || len + 1 > cap)
        return false;
    memcpy(out, v, len);
    out[len] = 0;
    return true;
}

typedef struct nbuf { clarus_buf b; bool err, hy; } nbuf;

static void put_sep(nbuf *o, bool hyphen)
{
    if (o->b.len != 0 && clarus_buf_putc(&o->b, hyphen ? '-' : ' ') != 0)
        o->err = true;
}

static void put_str(nbuf *o, const char *s, size_t n)
{
    if (clarus_buf_append(&o->b, s, n) != 0)
        o->err = true;
}

/* A word of the vocabulary; hyphen-joined to the one before it if this is not the first of its chunk. */
static void say(const clarus_langdata *d, nbuf *o, const char *key)
{
    size_t n = 0;
    const char *w = vocab(d, key, &n);

    if (w == NULL)
        return;
    put_sep(o, o->hy);
    o->hy = true;
    put_str(o, w, n);
}

static void say_num(const clarus_langdata *d, nbuf *o, unsigned n)
{
    char k[16];

    snprintf(k, sizeof k, "%u", n);
    say(d, o, k);
}

static void say_une(nbuf *o)
{
    put_sep(o, o->hy);
    o->hy = true;
    put_str(o, "une", 3);
}

/* 1 to 99 as one hyphenated chunk. fem: une for a final one. */
static void below100(const clarus_langdata *d, nbuf *o, unsigned n, bool fem)
{
    unsigned t = n / 10, u = n % 10;

    o->hy = false;
    if (n < 17) {
        if (n == 1 && fem)
            say_une(o);
        else
            say_num(d, o, n);
    } else if (n < 20) {
        say_num(d, o, 10);
        say_num(d, o, u);
    } else if (t < 7) {
        say_num(d, o, t * 10);
        if (u == 1) {
            say(d, o, "et");
            if (fem)
                say_une(o);
            else
                say_num(d, o, 1);
        } else if (u != 0) {
            say_num(d, o, u);
        }
    } else if (t == 7) {
        say_num(d, o, 60);
        if (n == 71) {
            say(d, o, "et");
            say_num(d, o, 11);
        } else if (n < 77) {
            say_num(d, o, 10 + u);
        } else {
            say_num(d, o, 10);
            say_num(d, o, u);
        }
    } else {
        unsigned r = (t == 9 ? 10 : 0) + u;

        say_num(d, o, 80);
        if (r != 0) {
            if (r < 17) {
                say_num(d, o, r);
            } else {
                say_num(d, o, 10);
                say_num(d, o, r - 10);
            }
        }
    }
}

static void below1000(const clarus_langdata *d, nbuf *o, unsigned n, bool final, bool fem)
{
    unsigned h = n / 100, r = n % 100;

    if (h >= 2) {
        o->hy = false;
        say_num(d, o, h);
    }
    if (h >= 1) {
        o->hy = false;
        say_num(d, o, 100);
        if (h >= 2 && r == 0 && final)
            put_str(o, "s", 1);
    }
    if (r != 0) {
        below100(d, o, r, fem);
        if (r == 80 && final)
            put_str(o, "s", 1);
    }
}

static void digits_one_by_one(const clarus_langdata *d, nbuf *o, const uint8_t *s, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        o->hy = false;
        say_num(d, o, (unsigned)(s[i] - '0'));
        put_str(o, "=", 1);                         /* each digit is said as before a pause */
    }
}

/* A run of digits as a cardinal. fem: une for a final one. */
static void whole(const clarus_langdata *d, nbuf *o, const uint8_t *s, size_t n, bool fem)
{
    unsigned g[4] = { 0, 0, 0, 0 };         /* units, thousands, millions, milliards                 */
    size_t at = n;

    if (n > 12 || (n > 1 && s[0] == '0')) {
        digits_one_by_one(d, o, s, n);
        return;
    }
    for (int k = 0; k < 4 && at > 0; k++) {
        size_t from = at >= 3 ? at - 3 : 0;
        unsigned v = 0;

        for (size_t i = from; i < at; i++)
            v = v * 10 + (unsigned)(s[i] - '0');
        g[k] = v;
        at = from;
    }
    if (g[3] != 0) {
        below1000(d, o, g[3], false, false);
        o->hy = false;
        say(d, o, "1000000000");
        if (g[3] > 1)
            put_str(o, "s", 1);
    }
    if (g[2] != 0) {
        below1000(d, o, g[2], false, false);
        o->hy = false;
        say(d, o, "1000000");
        if (g[2] > 1)
            put_str(o, "s", 1);
    }
    if (g[1] != 0) {
        if (g[1] != 1)
            below1000(d, o, g[1], false, false);
        o->hy = false;
        say(d, o, "1000");
    }
    if (g[0] != 0)
        below1000(d, o, g[0], true, fem);
    if (g[0] == 0 && g[1] == 0 && g[2] == 0 && g[3] == 0)
        say_num(d, o, 0);
}

/* ---- the words, read as text --------------------------------------------------------------------- */

/* The pieces of the words of a number, apart by spaces: a hyphenated piece (vingt-et-un) and a digit said
   alone (cinq=) are one word each, the rest is read as text. */
static int emit_pieces(clarus_front *fe, const uint8_t *s, size_t n)
{
    const clarus_langdata *d = clarus_front_data(fe);
    size_t at = 0;
    int rc = 0;

    while (at < n && rc >= 0) {
        size_t e = at;
        bool hy = false, letters_only = true;

        while (e < n && s[e] != ' ')
            e++;
        for (size_t q = at; q < e; q++) {
            hy = hy || s[q] == '-';
            letters_only = letters_only && (is_letter(d, s[q]) || s[q] == '-' || s[q] == '=');
        }
        if (e > at && letters_only && s[e - 1] == '=') {
            rc = clarus_front_emit_word(fe, s + at, e - at - 1, CLARUS_EW_NO_ROOT | CLARUS_EW_LETTER) < 0 ? CLARUS_E_NOMEM : 0;   /* a digit said by name */
        } else if (e > at && letters_only && hy) {
            rc = clarus_front_emit_word(fe, s + at, e - at, CLARUS_EW_NO_ROOT) < 0 ? CLARUS_E_NOMEM : 0;
        } else if (e > at) {
            rc = clarus_front_emit_text(fe, s + at, e - at, (1u << CLARUS_DICT_MAIN) | (1u << CLARUS_DICT_ROOT) | (1u << CLARUS_DICT_ABBV));
        }
        at = e + 1;
    }
    return rc;
}

static int flush(clarus_front *fe, nbuf *o)
{
    int rc = 0;

    if (o->err)
        rc = CLARUS_E_NOMEM;
    else if (o->b.len != 0)
        rc = emit_pieces(fe, o->b.p, o->b.len);
    clarus_buf_free(&o->b);
    memset(&o->b, 0, sizeof o->b);
    o->hy = false;
    return rc < 0 ? rc : 0;
}

static void say_text(nbuf *o, const char *s)
{
    put_sep(o, false);
    put_str(o, s, strlen(s));
    o->hy = false;
}

/* A decimal fraction: the mark, then one to three digits as a number after their noughts, or more
   digits one by one. */
static void fraction(const clarus_langdata *d, nbuf *o, const uint8_t *frac, size_t nfrac)
{
    o->hy = false;
    say(d, o, "virgule");
    if (nfrac > 3) {
        digits_one_by_one(d, o, frac, nfrac);
    } else {
        size_t z = 0;

        while (z < nfrac && frac[z] == '0')
            z++;
        for (size_t i = 0; i < z; i++) {
            o->hy = false;
            say_num(d, o, 0);
        }
        if (z < nfrac)
            whole(d, o, frac + z, nfrac - z, false);
    }
}

int fl_number(clarus_front *fe, const uint8_t *s, size_t n, const uint8_t *frac, size_t nfrac, bool has_frac)
{
    const clarus_langdata *d = clarus_front_data(fe);
    nbuf o;

    memset(&o, 0, sizeof o);
    whole(d, &o, s, n, false);
    if (has_frac)
        fraction(d, &o, frac, nfrac);
    return flush(fe, &o);
}

/* ---- ordinals ------------------------------------------------------------------------------------- */

/* The ordinal of the cardinal in o: its last word takes the ending of the ordinal (the e goes, cinq
   and neuf change, the s of a plural goes). */
static void ordinalise(nbuf *o)
{
    const char *p = (const char *)o->b.p;
    size_t n = o->b.len;

    if (n >= 2 && p[n - 1] == 's' && (p[n - 2] == 't' || p[n - 2] == 'n'))
        n--;                                                    /* cents, vingts, quatre-vingts, millions */
    if (n >= 1 && p[n - 1] == 'e')
        n--;                                                    /* quatre, onze, trente ...               */
    else if (n >= 1 && p[n - 1] == 'q')
        o->b.len = n, put_str(o, "u", 1), n = o->b.len;         /* cinquième                              */
    else if (n >= 1 && p[n - 1] == 'f')
        n--, o->b.len = n, put_str(o, "v", 1), n = o->b.len;    /* neuvième                               */
    o->b.len = n;
    put_str(o, "i\xE8me", 5);
}

static int emit_ordinal(clarus_front *fe, const clarus_langdata *d, const uint8_t *s, size_t n, const uint8_t *suf, size_t nsuf)
{
    nbuf o;
    bool fem = nsuf >= 2 && ((suf[0] == 'r' && suf[1] == 'e') || (suf[0] == 0xE8 && suf[1] == 'r'));
    bool first = nsuf >= 2 && suf[0] == 'e' && suf[1] == 'r';

    memset(&o, 0, sizeof o);
    if (n == 1 && s[0] == '1' && (first || fem)) {
        put_str(&o, fem ? "premi\xE8re" : "premier", fem ? 8 : 7);
        if (nsuf == 3 && suf[2] == 's')
            put_str(&o, "s", 1);
        return flush(fe, &o);
    }
    whole(d, &o, s, n, false);
    if (o.b.len != 0)
        ordinalise(&o);
    return flush(fe, &o);
}

/* ---- the pieces of a token ------------------------------------------------------------------------ */

static unsigned value_of(const uint8_t *s, size_t n)
{
    unsigned v = 0;

    for (size_t i = 0; i < n && i < 9; i++)
        v = v * 10 + (unsigned)(s[i] - '0');
    return v;
}

static void month_name(const clarus_langdata *d, unsigned m, nbuf *o)
{
    char key[24], name[48];

    snprintf(key, sizeof key, "format:wide:%02u", m);
    if (cldr_get(d, "table/cldr-months", key, name, sizeof name))
        say_text(o, name);
}

/* The name of a currency in CLDR (count one or other) by its code. */
static bool currency_name(const clarus_langdata *d, const char *code, bool one, char *out, size_t cap)
{
    char key[24];

    snprintf(key, sizeof key, "%s:name:%s", code, one ? "one" : "other");
    return cldr_get(d, "table/cldr-currency", key, out, cap);
}

static const char *currency_code(uint8_t sign)
{
    switch (sign) {
    case 0x80: return "EUR";
    case '$': return "USD";
    case 0xA3: return "GBP";
    case 0xA5: return "JPY";
    default: return NULL;
    }
}

/* The long name of a unit whose short name (its symbol) is sym, from CLDR's unit names, for the one or
   the other plural, with its number taken out: "kilomètres" for km. */
static bool unit_name(const clarus_langdata *d, const uint8_t *sym, size_t n, bool one, char *out, size_t cap)
{
    size_t size, len = 0;
    const clarus_pk_table *t = table_of(d, "table/cldr-units", &size);

    if (t == NULL)
        return false;
    for (uint32_t r = 0; r < t->nrow; r++) {
        const uint8_t *k = clarus_pk_table_cell(t, size, r, 0, &len);
        size_t klen = len, vlen = 0;
        const uint8_t *v;
        char key[96];
        size_t at = 0;

        if (k == NULL || klen < 11 || memcmp(k, "short:", 6) != 0 || memcmp(k + klen - 5, ":name", 5) != 0)
            continue;
        if ((v = clarus_pk_table_cell(t, size, r, 1, &vlen)) == NULL || vlen != n || memcmp(v, sym, n) != 0)
            continue;
        if (klen - 11 + 24 > sizeof key)
            continue;
        snprintf(key, sizeof key, "long:%.*s:%s", (int)(klen - 11), (const char *)k + 6, one ? "one" : "other");
        if (!cldr_get(d, "table/cldr-units", key, out, cap))
            continue;
        if (memcmp(out, "{0} ", 4) == 0)
            at = 4;
        memmove(out, out + at, strlen(out + at) + 1);
        return out[0] != 0;
    }
    return false;
}

/* Is s one of the words of a cardinal: a word of table/num, or et? */
bool fl_numeral_word(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    size_t size, len = 0;
    const clarus_pk_table *t = table_of(d, "table/num", &size);

    if (t == NULL || n == 0)
        return false;
    for (uint32_t r = 0; r < t->nrow; r++) {
        const uint8_t *k = clarus_pk_table_cell(t, size, r, 0, &len);
        const uint8_t *v;
        size_t vlen = 0;

        if (k != NULL && len == 7 && memcmp(k, "virgule", 7) == 0)
            continue;
        if ((v = clarus_pk_table_cell(t, size, r, 1, &vlen)) != NULL && vlen == n && memcmp(v, s, n) == 0)
            return true;
    }
    return false;
}

static bool two_digits(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    return n == 2 && is_digit(d, s[0]) && is_digit(d, s[1]);
}

/* ---- the token ------------------------------------------------------------------------------------ */

/* The token after the one being read, as written; only a token with no mark on it joins. */
static bool next_tok(clarus_front *fe, int i, clarus_tok *t)
{
    return clarus_front_peek(fe, i, t) == 1;
}

static bool plain_tok(const clarus_tok *t) { return t->body == t->len; }

/* What the token after a number is, if it reads with the number. */
enum { NX_NONE = 0, NX_PERCENT, NX_DEGREE, NX_CURRENCY, NX_UNIT };

static int classify_next(const clarus_langdata *d, const clarus_tok *t, uint8_t *sym, size_t *nsym)
{
    size_t n = t->body;

    if (n == 0)
        return NX_NONE;
    if (n == 1 && t->s[0] == '%')
        return NX_PERCENT;
    if (t->s[0] == 0xB0)
        return NX_DEGREE;
    if (n == 1 && currency_code(t->s[0]) != NULL) {
        sym[0] = t->s[0];
        *nsym = 1;
        return NX_CURRENCY;
    }
    if (n == 3 && is_upper(d, t->s[0]) && is_upper(d, t->s[1]) && is_upper(d, t->s[2])) {
        memcpy(sym, t->s, 3);
        *nsym = 3;
        return NX_CURRENCY;
    }
    if (n <= 3 && is_letter(d, t->s[0])) {
        for (size_t i = 0; i < n; i++)
            if (!is_letter(d, t->s[i]))
                return NX_NONE;
        memcpy(sym, t->s, n);
        *nsym = n;
        return NX_UNIT;
    }
    return NX_NONE;
}

static int say_now(clarus_front *fe, nbuf *o, const char *text)
{
    say_text(o, text);
    return flush(fe, o);
}

/* The words of the per cent sign after a number: CLDR's long name of the unit percent. */
static int say_percent(clarus_front *fe, nbuf *o)
{
    char name[64];
    size_t at = 0;

    if (!cldr_get(clarus_front_data(fe), "table/cldr-units", "long:concentr-percent:other", name, sizeof name))
        return fl_spell(fe, (const uint8_t *)"%", 1);
    if (memcmp(name, "{0} ", 4) == 0)
        at = 4;
    return say_now(fe, o, name + at);
}

/* The token c[0..n), which has a digit in it. can_join: it has no mark on it, so the tokens after it may
   be read with it (and *consumed says how many were). */
int fl_digits(clarus_front *fe, const clarus_tok *tok, const uint8_t *c, uint32_t n, bool can_join, unsigned *consumed, bool *handled)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const clarus_text_state *ts = clarus_front_state(fe);
    bool dict = ts != NULL && ts->abbreviations != 0;

    (void)tok;                          /* the token's marks; its parts are read from c and n */
    /* Each part of the token after the first is read by going round again: a token of many parts
       (a hash, 1-2-3-4...) costs no stack. */
    for (;;) {
        nbuf o;
        size_t i = 0;
        uint8_t sym[8];
        size_t nsym = 0;
        clarus_tok nt;
        int rc;

        *handled = true;
        *consumed = 0;
        memset(&o, 0, sizeof o);

        /* a sign, or a currency sign, before a number */
        if (n >= 2 && (c[0] == '-' || c[0] == '+') && is_digit(d, c[1])) {
            if ((rc = say_now(fe, &o, c[0] == '-' ? "moins" : "plus")) != 0)
                return rc;
            {
                c += 1;
                n -= 1;
                continue;
            }
        }
        if (n >= 2 && currency_code(c[0]) != NULL && is_digit(d, c[1])) {
            char name[64];

            if (currency_name(d, currency_code(c[0]), n == 2 && c[1] == '1', name, sizeof name) && (rc = say_now(fe, &o, name)) != 0)
                return rc;
            {
                c += 1;
                n -= 1;
                continue;
            }
        }
        while (i < n && is_digit(d, c[i]))
            i++;
        if (i == 0) {
            /* letters before the digits (A4, B12, H2O, mp3): the letters one by one, then the rest */
            size_t e = 0;

            while (e < n && is_letter(d, c[e]))
                e++;
            if (e == 0 || e >= n || !is_digit(d, c[e])) {
                *handled = false;
                return 0;
            }
            if ((rc = fl_spell(fe, c, e)) != 0)
                return rc;
            {
                c += e;
                n -= (uint32_t)e;
                can_join = false;
                continue;
            }
        }
        /* a date: day, month and year with slashes or dots */
        if (i < n && i <= 2 && (c[i] == '/' || c[i] == '.')) {
            size_t j = i + 1, k = j;
            uint8_t sep = c[i];

            while (k < n && is_digit(d, c[k]))
                k++;
            if (k > j && k - j <= 2 && k < n && c[k] == sep) {
                size_t m2 = k + 1, e = m2;

                while (e < n && is_digit(d, c[e]))
                    e++;
                if (e == n && e - m2 >= 2 && e - m2 <= 4) {
                    unsigned day = value_of(c, i), mon = value_of(c + j, k - j), year = value_of(c + m2, e - m2);

                    if (day >= 1 && day <= 31 && mon >= 1 && mon <= 12) {
                        char ys[16], ds[8];

                        if (e - m2 == 2)
                            year += year < 30 ? 2000u : 1900u;
                        snprintf(ys, sizeof ys, "%u", year);
                        snprintf(ds, sizeof ds, "%u", day);
                        if (day == 1)
                            say_text(&o, "premier");
                        else
                            whole(d, &o, (const uint8_t *)ds, strlen(ds), false);
                        month_name(d, mon, &o);
                        o.hy = false;
                        put_sep(&o, false);
                        whole(d, &o, (const uint8_t *)ys, strlen(ys), false);
                        return flush(fe, &o);
                    }
                }
            }
        }
        /* digits, a decimal mark and more digits */
        if (i + 1 < n && (c[i] == ',' || c[i] == '.') && is_digit(d, c[i + 1])) {
            size_t f = i + 1;

            while (f < n && is_digit(d, c[f]))
                f++;
            if (f == n) {
                if ((rc = fl_number(fe, c, i, c + i + 1, f - i - 1, true)) != 0)
                    return rc;
                i = n;
                goto number_read;
            }
        }
        if (i < n) {
            static const char *const endings[] = { "er", "re", "\xE8re", "e", "\xE8me", "es", "ers" };

            /* an ordinal: er, re, ere, e, eme, es, ers after the digits */
            for (size_t k = 0; k < sizeof endings / sizeof endings[0]; k++) {
                size_t m = strlen(endings[k]);

                if (n - i == m && memcmp(c + i, endings[k], m) == 0)
                    return emit_ordinal(fe, d, c, i, c + i, m);
            }
            /* a time: H h MM, H : MM */
            if (i <= 2 && (c[i] == 'h' || c[i] == 'H' || c[i] == ':')) {
                size_t j = i + 1, k = j;
                unsigned h = value_of(c, i);

                while (k < n && is_digit(d, c[k]))
                    k++;
                if (k == n && k - j <= 2 && (c[i] != ':' || k - j == 2) && h < 25) {
                    unsigned mi = k > j ? value_of(c + j, k - j) : 0;
                    char hs[16];

                    snprintf(hs, sizeof hs, "%u", h);
                    whole(d, &o, (const uint8_t *)hs, strlen(hs), h == 1);
                    say_text(&o, h <= 1 ? "heure" : "heures");
                    if (mi != 0) {
                        char ms[16];

                        if (fl_dialect_of(d) == FL_CA && (mi == 15 || mi == 30)) {
                            say_text(&o, mi == 15 ? "et quart" : "et demie");
                        } else {
                            snprintf(ms, sizeof ms, "%u", mi);
                            put_sep(&o, false);
                            whole(d, &o, (const uint8_t *)ms, strlen(ms), false);
                        }
                    }
                    return flush(fe, &o);
                }
            }
            /* digits and a sign or letters that go with them */
            if (c[i] == '%' && i + 1 == n) {
                if ((rc = fl_number(fe, c, i, NULL, 0, false)) != 0)
                    return rc;
                return say_percent(fe, &o);
            }
            if (c[i] == 0xB0) {
                if ((rc = fl_number(fe, c, i, NULL, 0, false)) != 0 || (rc = say_now(fe, &o, "degr\xE9")) != 0)
                    return rc;
                return i + 1 < n ? fl_spell(fe, c + i + 1, n - i - 1) : 0;
            }
            if (currency_code(c[i]) != NULL && i + 1 == n) {
                char name[64];

                if ((rc = fl_number(fe, c, i, NULL, 0, false)) != 0)
                    return rc;
                if (currency_name(d, currency_code(c[i]), i == 1 && c[0] == '1', name, sizeof name))
                    return say_now(fe, &o, name);
                return 0;
            }
            if ((c[i] == '-' || c[i] == 0x96) && i + 1 < n && is_digit(d, c[i + 1])) {
                size_t e = i + 1;
                bool range;

                while (e < n && is_digit(d, c[e]))
                    e++;
                range = i == 4 && e - i - 1 == 4;
                if ((rc = fl_number(fe, c, i, NULL, 0, false)) != 0)
                    return rc;
                if (range) {
                    rc = say_now(fe, &o, "\xE0");                    /* two years: a range                */
                } else {
                    clarus_buf b = CLARUS_BUF_INIT;                         /* otherwise the mark's CLDR name    */

                    rc = fl_char_name(fe, c[i], 0, &b);
                    if (rc == 0 && b.len != 0)
                        rc = clarus_buf_putc(&b, 0) != 0 ? CLARUS_E_NOMEM : say_now(fe, &o, (const char *)b.p);
                    clarus_buf_free(&b);
                }
                if (rc != 0)
                    return rc;
                {
                    c += i + 1;
                    n -= (uint32_t)i + 1;
                    can_join = false;
                    continue;
                }
            }
            if (c[i] == '/' && i + 1 < n && is_digit(d, c[i + 1])) {
                if ((rc = fl_number(fe, c, i, NULL, 0, false)) != 0 || (rc = fl_spell(fe, (const uint8_t *)"/", 1)) != 0)
                    return rc;
                {
                    c += i + 1;
                    n -= (uint32_t)i + 1;
                    can_join = false;
                    continue;
                }
            }
            /* the digits and then letters or other marks: each part by its own rule */
            if ((rc = fl_number(fe, c, i, NULL, 0, false)) != 0)
                return rc;
            if (is_letter(d, c[i])) {
                size_t e = i;
                uint8_t low[48];
                bool vowel = false;

                while (e < n && is_letter(d, c[e]))
                    e++;
                for (size_t q = i; q < e && q - i < sizeof low; q++) {
                    low[q - i] = lower_of(d, c[q]);
                    vowel = vowel || fl_vowel_letter(low[q - i]);
                }
                if (vowel && e - i >= 3 && e - i < sizeof low) {
                    if (clarus_front_emit_word(fe, low, e - i, 0) < 0)
                        return CLARUS_E_NOMEM;
                } else if ((rc = fl_spell(fe, c + i, e - i)) != 0) {
                    return rc;
                }
                if (e >= n)
                    return 0;
                c += e;
                n -= (uint32_t)e;
                can_join = false;
                continue;
            }
            return fl_spell(fe, c + i, n - i);
        }
        /* digits only */
        if (can_join) {
            /* a telephone number: two digits beginning with 0, then four more pairs */
            if (two_digits(d, c, n) && c[0] == '0') {
                uint8_t pairs[5][2];
                bool phone = true;
                clarus_tok pt, prev;

                pairs[0][0] = c[0];
                pairs[0][1] = c[1];
                for (int q = 1; q <= 4 && phone; q++) {
                    phone = next_tok(fe, q, &pt) && two_digits(d, pt.s, pt.body) && (q == 4 || plain_tok(&pt)) &&
                            (q == 1 || (next_tok(fe, q - 1, &prev) && plain_tok(&prev)));
                    if (phone) {
                        pairs[q][0] = pt.s[0];
                        pairs[q][1] = pt.s[1];
                    }
                }
                if (phone) {
                    for (int q = 0; q < 5; q++) {
                        if (pairs[q][0] == '0') {
                            say_text(&o, "z\xE9ro");
                            whole(d, &o, pairs[q] + 1, 1, false);
                        } else {
                            whole(d, &o, pairs[q], 2, false);
                        }
                        if ((rc = flush(fe, &o)) != 0)
                            return rc;
                        if (q < 4 && (rc = clarus_front_emit_break(fe, CLARUS_BK_COMMA, CLARUS_MS_MODEL, ",")) < 0)
                            return rc;
                    }
                    *consumed = 4;
                    return 0;
                }
            }
            /* groups of three digits after an ASCII space are the thousands of one number */
            if (n <= 3 && c[0] != '0') {
                uint8_t acc[24];
                size_t m = n;
                unsigned g = 0;

                memcpy(acc, c, n);
                for (int q = 1; q <= 4; q++) {
                    clarus_tok prev;

                    if (!next_tok(fe, q, &nt) || nt.body != 3 || !is_digit(d, nt.s[0]) || !is_digit(d, nt.s[1]) || !is_digit(d, nt.s[2]) ||
                        m + 3 > sizeof acc)
                        break;
                    if (q > 1 && (!next_tok(fe, q - 1, &prev) || !plain_tok(&prev)))
                        break;
                    memcpy(acc + m, nt.s, 3);
                    m += 3;
                    g = (unsigned)q;
                    if (!plain_tok(&nt))
                        break;
                }
                if (g != 0) {
                    *consumed = g;
                    if ((rc = fl_number(fe, acc, m, NULL, 0, false)) != 0)
                        return rc;
                    goto number_read2;
                }
            }
        }
        if ((rc = fl_number(fe, c, n, NULL, 0, false)) != 0)
            return rc;
    number_read:
    number_read2:
        /* a number, and perhaps a sign or a unit in the token after it */
        if (can_join && *consumed == 0 && next_tok(fe, 1, &nt) && i == n) {
            int kind = classify_next(d, &nt, sym, &nsym);
            bool one = n == 1 && c[0] == '1';

            if (kind == NX_PERCENT) {
                *consumed = 1;
                return say_percent(fe, &o);
            }
            if (kind == NX_DEGREE) {
                *consumed = 1;
                if ((rc = say_now(fe, &o, "degr\xE9")) != 0)
                    return rc;
                return nt.body > 1 ? fl_spell(fe, nt.s + 1, nt.body - 1) : 0;
            }
            if (kind == NX_CURRENCY) {
                char name[96], code3[4] = { 0 };
                const char *code = nsym == 1 ? currency_code(sym[0]) : NULL;

                if (code == NULL && nsym == 3) {
                    memcpy(code3, sym, 3);
                    code = code3;
                }
                if (code != NULL && currency_name(d, code, one, name, sizeof name)) {
                    *consumed = 1;
                    return say_now(fe, &o, name);
                }
            }
            if (kind == NX_UNIT && dict) {
                char name[96];

                if (unit_name(d, sym, nsym, one, name, sizeof name)) {
                    *consumed = 1;
                    return say_now(fe, &o, name);
                }
            }
        }
        return 0;
    }
}

/* ---- bracketed say-as readers (frfr) ------------------------------------------------------------ */

static void emit_day(const clarus_langdata *d, nbuf *o, unsigned day)
{
    char ds[16];

    if (day == 1) {
        say_text(o, "premier");
        return;
    }
    snprintf(ds, sizeof ds, "%u", day);
    put_sep(o, false);
    whole(d, o, (const uint8_t *)ds, strlen(ds), false);
}

static void emit_unsigned(const clarus_langdata *d, nbuf *o, unsigned v)
{
    char ds[16];

    snprintf(ds, sizeof ds, "%u", v);
    put_sep(o, false);
    whole(d, o, (const uint8_t *)ds, strlen(ds), false);
}

int fl_say_as(clarus_front *fe, int kind, const uint8_t *txt, size_t n)
{
    const clarus_langdata *d = clarus_front_data(fe);
    unsigned num[4] = { 0, 0, 0, 0 };
    size_t len[4] = { 0, 0, 0, 0 };
    const uint8_t *at[4] = { NULL, NULL, NULL, NULL };
    int nn = 0;
    nbuf o;

    memset(&o, 0, sizeof o);
    for (size_t i = 0; i < n && nn < 4;) {
        if (is_digit(d, txt[i])) {
            size_t e = i;

            while (e < n && is_digit(d, txt[e]))
                e++;
            at[nn] = txt + i;
            len[nn] = e - i;
            num[nn] = value_of(txt + i, e - i);
            nn++;
            i = e;
        } else {
            i++;
        }
    }
    switch (kind) {
    case CLARUS_SA_ORD:
        if (nn >= 1)
            return emit_ordinal(fe, d, at[0], len[0], (const uint8_t *)"e", 1);
        break;
    case CLARUS_SA_CARD:
        if (nn >= 1)
            return fl_number(fe, at[0], len[0], NULL, 0, false);
        break;
    case CLARUS_SA_BOOL:
        if (n >= 4 && (txt[0] == 't' || txt[0] == 'T'))
            return say_now(fe, &o, "oui");
        return say_now(fe, &o, "non");
    case CLARUS_SA_DATE_DMY: case CLARUS_SA_DATE_MDY: case CLARUS_SA_DATE_YMD: case CLARUS_SA_DATE_YDM:
        if (nn >= 3) {
            unsigned day, mon, year;
            size_t ylen;

            switch (kind) {
            case CLARUS_SA_DATE_DMY: day = num[0], mon = num[1], year = num[2], ylen = len[2]; break;
            case CLARUS_SA_DATE_MDY: mon = num[0], day = num[1], year = num[2], ylen = len[2]; break;
            case CLARUS_SA_DATE_YMD: year = num[0], mon = num[1], day = num[2], ylen = len[0]; break;
            default:              year = num[0], day = num[1], mon = num[2], ylen = len[0]; break;
            }
            if (ylen <= 2)
                year += year < 30 ? 2000u : 1900u;
            if (mon >= 1 && mon <= 12) {
                emit_day(d, &o, day);
                month_name(d, mon, &o);
                emit_unsigned(d, &o, year);
                return flush(fe, &o);
            }
        }
        break;
    case CLARUS_SA_DATE_MY: case CLARUS_SA_DATE_YM:
        if (nn >= 2) {
            unsigned mon = kind == CLARUS_SA_DATE_MY ? num[0] : num[1], year = kind == CLARUS_SA_DATE_MY ? num[1] : num[0];

            if (mon >= 1 && mon <= 12) {
                month_name(d, mon, &o);
                emit_unsigned(d, &o, year);
                return flush(fe, &o);
            }
        }
        break;
    case CLARUS_SA_DATE_MD: case CLARUS_SA_DATE_DM:
        if (nn >= 2) {
            unsigned mon = kind == CLARUS_SA_DATE_MD ? num[0] : num[1], day = kind == CLARUS_SA_DATE_MD ? num[1] : num[0];

            if (mon >= 1 && mon <= 12) {
                emit_day(d, &o, day);
                month_name(d, mon, &o);
                return flush(fe, &o);
            }
        }
        break;
    case CLARUS_SA_DATE_D:
        if (nn >= 1) {
            emit_day(d, &o, num[0]);
            return flush(fe, &o);
        }
        break;
    case CLARUS_SA_DATE_M:
        if (nn >= 1 && num[0] >= 1 && num[0] <= 12) {
            month_name(d, num[0], &o);
            return flush(fe, &o);
        }
        break;
    case CLARUS_SA_DATE_Y:
        if (nn >= 1) {
            emit_unsigned(d, &o, num[0]);
            return flush(fe, &o);
        }
        break;
    case CLARUS_SA_TIME:
        if (nn >= 1) {
            char hs[16];

            snprintf(hs, sizeof hs, "%u", num[0]);
            whole(d, &o, (const uint8_t *)hs, strlen(hs), num[0] == 1);
            say_text(&o, num[0] <= 1 ? "heure" : "heures");
            if (nn >= 2 && num[1] != 0)
                emit_unsigned(d, &o, num[1]);
            return flush(fe, &o);
        }
        break;
    default:
        break;
    }
    /* telephone numbers and what the other readers do not know: the text, as text */
    return clarus_front_emit_text(fe, txt, n, 0) < 0 ? CLARUS_E_NOMEM : 0;
}
