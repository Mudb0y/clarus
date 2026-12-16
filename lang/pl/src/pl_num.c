/*
 * lang/pl/src/pl_num.c -- Polish number, date, unit, and currency reader.
 *
 * Contract: pl.h. Lexical forms come from Unicode CLDR (lang/plpl/data/text-num.tsv, text-month.tsv,
 * text-unit.tsv, text-money.tsv); numeral agreement follows Grzegorczykowa, Laskowski and Wróbel,
 * Gramatyka współczesnego języka polskiego, Morfologia (1984).
 *
 * CARDINALS. A number is said by its groups of three digits from the largest, each as its hundreds, its tens and
 * its units, followed by the noun of its place (tysiąc, milion, miliard) in the form its count asks for: alone for
 * one, the few form after two to four (not twelve to fourteen), the other form after the rest; the count of one is
 * not said. A number of more than twelve digits and one with a leading zero are read digit by digit. A number
 * says the gender of the noun it counts in a one or a two that ends it (known for a unit and a currency by the
 * ending of the name, for any other noun only after a one), and the case the preposition before it governs or the
 * ending of the noun after it shows (context).
 *
 * WHAT ELSE IS A NUMBER. An ordinal written as a number, a hyphen and its ending (the gender and case the ending
 * shows); a clock time H:MM (the hour a feminine ordinal, the minutes a cardinal); a date D.M.YYYY (and with / or -)
 * or a day before the name of a month (ordinals of the genitive, the month by name); a four-digit year before the
 * noun rok (an ordinal); a fraction N/M (a feminine cardinal and an ordinal); a Roman numeral of I, V and X read as
 * an ordinal; a number with the sign of a unit or of a currency (the name for its count); a stop between groups of
 * three digits joins them; a comma is the decimal mark; a hyphen or a plus before a number with nothing before it
 * is its sign; a token of letters and digits is cut where one gives way to the other.
 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "lang/langdata.h"
#include "pl.h"
#include "text/dict.h"

enum { SKIP_ALL_NUM = (1u << CLARUS_DICT_MAIN) | (1u << CLARUS_DICT_ROOT) | (1u << CLARUS_DICT_ABBV) };

static bool dig(uint8_t b) { return b >= '0' && b <= '9'; }

static uint8_t lowb(const clarus_langdata *d, uint8_t b)
{
    if (d != NULL && d->charset != NULL)
        return d->charset[b].lower;
    return b >= 'A' && b <= 'Z' ? (uint8_t)(b + 32) : b;
}

static bool letterb(const clarus_langdata *d, uint8_t b)
{
    if (d != NULL && d->charset != NULL)
        return d->charset[b].klass == CLARUS_CH_LETTER;
    return clarus_is_alpha(b);
}

/* ---- tables --------------------------------------------------------------------------------------- */

/* The cell `col` of the row of `section` whose key is key[0..klen): NULL if there is none. */
static const uint8_t *tcell(const clarus_langdata *d, const char *section, const void *key, size_t klen, uint32_t col, size_t *len)
{
    size_t size;
    const clarus_pk_table *t = pl_table(d, section, &size);
    int row;

    if (t == NULL || (row = clarus_pk_table_find(t, size, key, klen)) < 0)
        return NULL;
    return clarus_pk_table_cell(t, size, (uint32_t)row, col, len);
}

/* The word of a key of table/num, appended to *out; 1 if there is one. */
static int num_word(const clarus_langdata *d, const char *key, clarus_buf *out)
{
    size_t len = 0;
    const uint8_t *w = tcell(d, "table/num", key, strlen(key), 1, &len);

    return w != NULL && len != 0 && clarus_buf_append(out, w, len) == 0;
}

int pl_digit_word(const clarus_langdata *d, uint8_t digit, clarus_buf *out)
{
    char k[2] = { (char)digit, 0 };

    return dig(digit) && num_word(d, k, out) ? 1 : 0;
}

/* ---- the reader's state --------------------------------------------------------------------------- */

typedef struct nr {
    clarus_front *fe;
    const clarus_langdata *d;
    uint8_t prefix[8];
    size_t nprefix;
    unsigned off;                               /* tokens consumed after the one `expand` was given */
    const clarus_tok *tok;
    int rc;
} nr;

/* A word of bytes to the front end, with the pending preposition in front of it. */
static void say_bytes(nr *r, const uint8_t *s, size_t n)
{
    uint8_t buf[160];

    if (r->rc < 0 || n == 0)
        return;
    if (n + r->nprefix >= sizeof buf) {
        r->rc = CLARUS_E_DATA;
        return;
    }
    memcpy(buf, r->prefix, r->nprefix);
    for (size_t i = 0; i < n; i++)
        buf[r->nprefix + i] = lowb(r->d, s[i]);
    r->rc = clarus_front_emit_word(r->fe, buf, r->nprefix + n, CLARUS_EW_NO_ROOT);
    if (r->rc >= 0)
        r->rc = 0;
    r->nprefix = 0;
}

/* Words of a name written with spaces, each said as a word. */
static void say_name(nr *r, const uint8_t *s, size_t n)
{
    size_t i = 0;

    while (i < n && r->rc >= 0) {
        size_t j = i;

        while (j < n && s[j] != ' ')
            j++;
        say_bytes(r, s + i, j - i);
        i = j + 1;
    }
}

static void say(nr *r, const char *key)
{
    clarus_buf w = CLARUS_BUF_INIT;

    if (r->rc < 0)
        return;
    if (!num_word(r->d, key, &w))
        r->rc = CLARUS_E_DATA;
    else
        say_bytes(r, w.p, w.len);
    clarus_buf_free(&w);
}

/* The word of a key written by a format. */
#if defined(__GNUC__) || defined(__clang__)
static void sayk(nr *r, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
#endif

static void sayk(nr *r, const char *fmt, ...)
{
    char k[32];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(k, sizeof k, fmt, ap);
    va_end(ap);
    say(r, k);
}

/* ---- forms ---------------------------------------------------------------------------------------- */

typedef struct form {
    char g;                                     /* gender: m f n */
    char c;                                     /* case: n g d i l */
} form;

static const form F_MN = { 'm', 'n' };

/* The prefix of the keys of a case: nothing for the nominative, `g:` and the like for the others. */
static const char *cprefix(form f, char out[3])
{
    out[0] = f.c == 'n' ? 0 : f.c;
    out[1] = f.c == 'n' ? 0 : ':';
    out[2] = 0;
    return out;
}

/* A group of 1 to 999 standing in the number; last: the number's last group; alone: the number is nothing else. */
static void group(nr *r, unsigned g, form f, bool last, bool alone)
{
    unsigned h = g / 100, rest = g % 100;
    char pre[3];

    cprefix(f, pre);
    if (h != 0)
        sayk(r, "%s%u", pre, h * 100);
    if (rest == 0)
        return;
    if (f.c == 'n') {
        unsigned ones = rest < 20 ? rest : rest % 10;

        if (rest >= 20)
            sayk(r, "%u", rest / 10 * 10);
        if (rest >= 20 && ones == 0)
            return;
        if (last && f.g != 'm' && (ones == 2 || (rest == 1 && alone && h == 0)))
            sayk(r, "%c%u", f.g, ones);
        else
            sayk(r, "%u", ones);
        return;
    }
    if (alone && (g == 1 || g == 2)) {
        sayk(r, "%s%u%c", pre, g, f.g);
        return;
    }
    if (rest < 20) {
        sayk(r, "%s%u", pre, rest);
    } else {
        sayk(r, "%s%u", pre, rest / 10 * 10);
        if (rest % 10 != 0)
            sayk(r, "%s%u", pre, rest % 10);
    }
}

/* The cardinal of v (0 to 999 999 999 999) in the form. */
static void cardinal_v(nr *r, uint64_t v, form f)
{
    unsigned g[4];
    static const char tag[4] = { 0, 'k', 'm', 'g' };
    char pre[3];

    cprefix(f, pre);
    for (int i = 0; i < 4; i++) {
        uint64_t d = 1;

        for (int k = 0; k < 3 * i; k++)
            d *= 10;
        g[i] = (unsigned)clarus_umod64(clarus_udiv64(v, d), 1000);
    }
    if (v == 0) {
        sayk(r, "%s0", pre);
        return;
    }
    for (int i = 3; i >= 1; i--) {
        unsigned c = g[i];

        if (c == 0)
            continue;
        if (c == 1) {
            sayk(r, "%s%c1", pre, tag[i]);
            continue;
        }
        group(r, c, (form){ 'm', f.c }, false, false);
        if (f.c == 'n')
            sayk(r, "%c%c", tag[i], (c % 10 >= 2 && c % 10 <= 4 && !(c % 100 >= 12 && c % 100 <= 14)) ? '2' : '5');
        else
            sayk(r, "%s%cp", pre, tag[i]);
    }
    if (g[0] != 0)
        group(r, g[0], f, true, v == g[0]);
}

/* The ordinal of v in the form code (two letters: gender and case; or p, q for the plurals). */
static void ordinal_v(nr *r, uint64_t v, const char *code)
{
    unsigned k = (unsigned)clarus_udiv64(v, 1000), rr = (unsigned)clarus_umod64(v, 1000), h, rest;

    if (v == 0 || v > 999999 || (rr == 0 && k >= 10)) {
        cardinal_v(r, v, F_MN);
        return;
    }
    if (k != 0 && rr == 0) {
        sayk(r, "o%s:K%u", code, k);
        return;
    }
    if (k != 0)
        cardinal_v(r, (uint64_t)k * 1000, F_MN);
    h = rr / 100;
    rest = rr % 100;
    if (h != 0 && rest == 0) {
        sayk(r, "o%s:%u", code, h * 100);
        return;
    }
    if (h != 0)
        sayk(r, "%u", h * 100);
    if (rest == 0)
        return;
    if (rest < 20) {
        sayk(r, "o%s:%u", code, rest);
        return;
    }
    sayk(r, "o%s:%u", code, rest / 10 * 10);
    if (rest % 10 != 0)
        sayk(r, "o%s:%u", code, rest % 10);
}

static void digitwise(nr *r, const uint8_t *s, size_t n)
{
    for (size_t i = 0; i < n; i++)
        sayk(r, "%c", (char)s[i]);
}

static uint64_t value_of(const uint8_t *s, size_t n)
{
    uint64_t v = 0;

    for (size_t i = 0; i < n; i++)
        v = v * 10 + (uint64_t)(s[i] - '0');
    return v;
}

static void whole(nr *r, const uint8_t *s, size_t n, form f)
{
    if (n > 12 || (n > 1 && s[0] == '0'))
        digitwise(r, s, n);
    else
        cardinal_v(r, value_of(s, n), f);
}

/* The fraction: its leading zeros one by one, the rest as a cardinal (digit by digit when long). */
static void fraction(nr *r, const uint8_t *s, size_t n)
{
    size_t z = 0;

    while (z < n && s[z] == '0')
        z++;
    digitwise(r, s, z);
    if (z < n) {
        if (n - z > 9)
            digitwise(r, s + z, n - z);
        else
            cardinal_v(r, value_of(s + z, n - z), F_MN);
    }
}

/* ---- what stands round a number -------------------------------------------------------------------- */

/* The core of a neighbouring token: [*a, *b) without the openers and quotation marks before it and the marks,
   brackets and quotation marks after it. */
static bool core_of(const clarus_tok *t, uint32_t *a, uint32_t *b)
{
    pl_tok_core(t, a, b);
    return *b > *a;
}

/* 1 to 12 if the word is the name of a month in the genitive, or the abbreviation of one (text-abbr.tsv, class m). */
static unsigned month_of(const clarus_langdata *d, const uint8_t *w, size_t n)
{
    uint8_t low[24];
    char key[8];
    size_t cl = 0, el = 0;
    const uint8_t *cls;

    if (n == 0 || n >= sizeof low)
        return 0;
    for (size_t i = 0; i < n; i++)
        low[i] = lowb(d, w[i]);
    if ((cls = tcell(d, "table/abbr", low, n, 1, &cl)) != NULL && cl == 1 && cls[0] == 'm') {
        const uint8_t *ex = tcell(d, "table/abbr", low, n, 2, &el);

        if (ex != NULL && el < sizeof low) {
            uint8_t full[24];

            memcpy(full, ex, el);
            n = el;
            memcpy(low, full, el);
        }
    }
    for (unsigned m = 1; m <= 12; m++) {
        size_t len = 0;
        const uint8_t *c;

        snprintf(key, sizeof key, "%02u", m);
        c = tcell(d, "table/month", key, 2, 1, &len);
        if (c != NULL && len == n && memcmp(c, low, n) == 0)
            return m;
    }
    return 0;
}

bool pl_is_month_token(const clarus_front *fe, const clarus_tok *t)
{
    uint32_t a, b;

    return core_of(t, &a, &b) && month_of(clarus_front_data(fe), t->s + a, b - a) != 0;
}

/* The class of a word in the table of government (text-gov.tsv): 'g' 'd' 'l' for a preposition that governs the
   genitive, the dative, the locative; 'o' for w, which governs the locative where a year or a century stands; 'y'
   for the nouns after which a number is an ordinal. 0 if it is none. */
static char gov_of(const clarus_langdata *d, const uint8_t *w, size_t n)
{
    uint8_t low[24];
    size_t len = 0;
    const uint8_t *c;

    if (n == 0 || n >= sizeof low)
        return 0;
    for (size_t i = 0; i < n; i++)
        low[i] = lowb(d, w[i]);
    c = tcell(d, "table/gov", low, n, 1, &len);
    return c != NULL && len == 1 ? (char)c[0] : 0;
}

static bool ends(const uint8_t *w, size_t n, const char *e)
{
    size_t l = strlen(e);

    return n >= l && memcmp(w + n - l, e, l) == 0;
}

/* The gender and the case a noun's form shows: the plural endings ami, ach and om, the instrumental, the locative
   and the dative; a singular ending in a is feminine, in o or e or um neuter, else masculine (the only evidence
   spelling gives). */
static form noun_form(const clarus_langdata *d, const uint8_t *w, size_t n)
{
    uint8_t low[40];
    form f = F_MN;

    if (n == 0 || n >= sizeof low)
        return f;
    for (size_t i = 0; i < n; i++)
        low[i] = lowb(d, w[i]);
    if (n >= 5 && ends(low, n, "ami"))
        f.c = 'i';
    else if (n >= 5 && ends(low, n, "ach"))
        f.c = 'l';
    else if (n >= 5 && ends(low, n, "om"))
        f.c = 'd';
    if (low[n - 1] == 'a')
        f.g = 'f';
    else if (low[n - 1] == 'o' || low[n - 1] == 'e' || low[n - 1] == PL_E_OGONEK || ends(low, n, "um"))
        f.g = 'n';
    return f;
}

/* What a unit or a currency symbol is: the four names for a count (one, few, many, other) of its row. */
static int unit_cells(const clarus_langdata *d, const uint8_t *sym, size_t n, const uint8_t *cells[4], size_t lens[4])
{
    static const char *const sections[2] = { "table/unit", "table/money" };

    for (int s = 0; s < 2; s++) {
        size_t size;
        const clarus_pk_table *t = pl_table(d, sections[s], &size);
        int row;

        if (t == NULL || (row = clarus_pk_table_find(t, size, sym, n)) < 0)
            continue;
        for (uint32_t k = 0; k < 4; k++) {
            cells[k] = clarus_pk_table_cell(t, size, (uint32_t)row, k + 1, &lens[k]);
            if (cells[k] == NULL)
                return 0;
        }
        return 1;
    }
    return 0;
}

static char unit_gender(const uint8_t *one, size_t n)
{
    size_t w = 0;

    while (w < n && one[w] != ' ')
        w++;
    if (w == 0)
        return 'm';
    if (one[w - 1] == 'a')
        return 'f';
    if (one[w - 1] == 'o' || one[w - 1] == 'e')
        return 'n';
    return 'm';
}

/* Which of the four names a count asks for: 0 one, 1 few, 2 many, 3 other (after a fraction). */
static int plural_class(const uint8_t *ip, size_t ni, bool frac)
{
    unsigned last2 = 0;

    if (frac)
        return 3;
    for (size_t i = ni > 2 ? ni - 2 : 0; i < ni; i++)
        last2 = last2 * 10 + (unsigned)(ip[i] - '0');
    if (ni > 12)
        return 2;
    if (ni == 1 && ip[0] == '1')
        return 0;
    if (last2 % 10 >= 2 && last2 % 10 <= 4 && !(last2 >= 12 && last2 <= 14))
        return 1;
    return 2;
}

/* What follows the number: the token after it (a token consumed with the one before it, the preposition that
   merged, is no longer counted by clarus_front_peek). */
typedef enum { N_NONE, N_WORD, N_UNIT, N_MONTH, N_YEAR } next_kind;

typedef struct ctx {
    next_kind next;
    form f;                                     /* the form of a cardinal that is not one */
    char noun_g;                                /* the gender of the noun that follows */
    char ocase;                                 /* the case an ordinal takes here */
    char ogender;
    bool prev_month;                            /* the token before is the name of a month */
} ctx;

static ctx context(nr *r, bool look)
{
    const clarus_langdata *d = r->d;
    ctx c;
    clarus_tok nt, pt;
    uint32_t a, b;
    char gov = 0;

    memset(&c, 0, sizeof c);
    c.f = F_MN;
    c.noun_g = 'm';
    c.ocase = 'n';
    c.ogender = 'm';
    if (r->nprefix != 0) {
        gov = gov_of(d, r->prefix, r->nprefix);
    } else if (r->off == 0 && clarus_front_peek(r->fe, -1, &pt) == 1 && core_of(&pt, &a, &b)) {
        gov = gov_of(d, pt.s + a, b - a);
        c.prev_month = month_of(d, pt.s + a, b - a) != 0;
    }
    if (gov == 'g' || gov == 'd' || gov == 'l')
        c.f.c = gov;
    if (look && clarus_front_peek(r->fe, 1, &nt) == 1 && core_of(&nt, &a, &b)) {
        const uint8_t *w = nt.s + a;
        size_t n = b - a;
        const uint8_t *cells[4];
        size_t lens[4];

        if (month_of(d, w, n) != 0) {
            c.next = N_MONTH;
        } else if (unit_cells(d, w, n, cells, lens)) {
            c.next = N_UNIT;
            c.f.g = unit_gender(cells[0], lens[0]);
            c.noun_g = c.f.g;
        } else if (letterb(d, w[0]) && n >= 2) {
            char y = gov_of(d, w, n);
            form nf = noun_form(d, w, n);

            if (y == 'y') {
                c.next = N_YEAR;
                c.ocase = ends(w, n, "iem") ? 'i' : ends(w, n, "owi") ? 'd' : ends(w, n, "u") ? 'g' : 'n';
                if (gov == 'o' && c.ocase == 'g')
                    c.ocase = 'l';
            } else {
                c.next = N_WORD;
                c.noun_g = nf.g;
                if (nf.c != 'n')
                    c.f.c = nf.c;
                c.ogender = nf.g;
                c.ocase = nf.c;
                if (ends(w, n, "u") && n >= 3) {        /* a masculine in the genitive or the locative */
                    c.ocase = gov == 'o' ? 'l' : 'g';
                    c.ogender = 'm';
                }
            }
        }
    }
    if (gov == 'o' && c.next != N_YEAR && c.ocase == 'n')
        c.ocase = 'l';
    return c;
}

static void say_unit_name(nr *r, const uint8_t *sym, size_t n, int cls)
{
    const uint8_t *cells[4];
    size_t lens[4];

    if (unit_cells(r->d, sym, n, cells, lens))
        say_name(r, cells[cls], lens[cls]);
}

static const char *ordinal_code(char g, char c, char buf[3])
{
    buf[0] = g;
    buf[1] = c;
    buf[2] = 0;
    return buf;
}

/* ---- the shapes of a number token ------------------------------------------------------------------- */

/* A number as one token: digits, with groups of three after stops. Sets the places of the integer's digits
   (stripped of the stops) and of the fraction; *end is where the number stops. */
static bool parse(const uint8_t *s, size_t n, uint8_t *ip, size_t *in, size_t *fb, size_t *fn, size_t *end)
{
    size_t i = 0, m = 0, grp = 0, ngrp = 0;

    *fb = *fn = 0;
    if (n == 0 || !dig(s[0]))
        return false;
    while (i < n && (dig(s[i]) || (s[i] == '.' && i + 1 < n && dig(s[i + 1])))) {
        if (s[i] == '.') {
            if (ngrp == 0 ? (grp < 1 || grp > 3) : grp != 3)
                return false;                           /* not a stop between groups of three */
            ngrp++;
            grp = 0;
        } else {
            if (m >= 24)
                return false;
            ip[m++] = s[i];
            grp++;
        }
        i++;
    }
    if (ngrp != 0 && grp != 3)
        return false;
    *in = m;
    if (i < n && s[i] == ',' && i + 1 < n && dig(s[i + 1])) {
        size_t j = i + 1;

        while (j < n && dig(s[j]))
            j++;
        *fb = i + 1;
        *fn = j - (i + 1);
        i = j;
    }
    *end = i;
    return true;
}

/* H:MM, with the hour 0 to 24 and the minutes 00 to 59. */
static bool try_time(nr *r, const uint8_t *s, size_t n)
{
    unsigned h, m;
    size_t hl;

    for (hl = 0; hl < n && dig(s[hl]); hl++)
        ;
    if (hl < 1 || hl > 2 || n != hl + 3 || s[hl] != ':' || !dig(s[hl + 1]) || !dig(s[hl + 2]))
        return false;
    h = (unsigned)value_of(s, hl);
    m = (unsigned)value_of(s + hl + 1, 2);
    if (h > 24 || m > 59)
        return false;
    if (h == 0)
        say(r, "0");
    else
        ordinal_v(r, h, "fn");
    if (m != 0) {
        if (m < 10)
            say(r, "0");
        cardinal_v(r, m, F_MN);
    }
    return true;
}

/* D.M.YYYY with . / or - alike between: a day to 31, a month to 12, four digits of year. */
static bool try_date(nr *r, const uint8_t *s, size_t n)
{
    size_t p, dl, ml;
    unsigned day, mon, year;
    uint8_t sep;
    char key[8];
    size_t len = 0;
    const uint8_t *c;

    for (dl = 0; dl < n && dig(s[dl]); dl++)
        ;
    if (dl < 1 || dl > 2 || dl >= n)
        return false;
    sep = s[dl];
    if (sep != '.' && sep != '/' && sep != '-')
        return false;
    p = dl + 1;
    for (ml = 0; p + ml < n && dig(s[p + ml]); ml++)
        ;
    if (ml < 1 || ml > 2 || p + ml >= n || s[p + ml] != sep || n - (p + ml + 1) != 4)
        return false;
    for (size_t k = p + ml + 1; k < n; k++)
        if (!dig(s[k]))
            return false;
    day = (unsigned)value_of(s, dl);
    mon = (unsigned)value_of(s + p, ml);
    year = (unsigned)value_of(s + p + ml + 1, 4);
    if (day < 1 || day > 31 || mon < 1 || mon > 12)
        return false;
    ordinal_v(r, day, "mg");
    snprintf(key, sizeof key, "%02u", mon);
    c = tcell(r->d, "table/month", key, 2, 1, &len);
    if (c == NULL)
        r->rc = CLARUS_E_DATA;
    else
        say_bytes(r, c, len);
    ordinal_v(r, year, "mg");
    return true;
}

/* N/M: a feminine cardinal and a feminine ordinal, in the plural. */
static bool try_fraction(nr *r, const uint8_t *s, size_t n)
{
    size_t a, b;
    unsigned num, den;

    for (a = 0; a < n && dig(s[a]); a++)
        ;
    if (a < 1 || a > 3 || a + 1 >= n || s[a] != '/')
        return false;
    for (b = a + 1; b < n && dig(s[b]); b++)
        ;
    if (b != n || n - a - 1 > 3 || s[0] == '0' || s[a + 1] == '0')
        return false;
    num = (unsigned)value_of(s, a);
    den = (unsigned)value_of(s + a + 1, n - a - 1);
    if (den < 2)
        return false;
    cardinal_v(r, num, (form){ 'f', 'n' });
    if (num == 1)
        ordinal_v(r, den, "fn");
    else
        ordinal_v(r, den, (num % 10 >= 2 && num % 10 <= 4 && !(num % 100 >= 12 && num % 100 <= 14)) ? "p" : "q");
    return true;
}

/* The gender and case an ordinal's written ending shows (5-ty, 21-go, 2-ga); false if it is no such ending. */
static bool suffix_form(const clarus_langdata *d, const uint8_t *w, size_t n, char *g, char *c, bool *plural)
{
    uint8_t low[8];

    if (n < 1 || n > 4)
        return false;
    for (size_t i = 0; i < n; i++) {
        if (!letterb(d, w[i]))
            return false;
        low[i] = lowb(d, w[i]);
    }
    *plural = false;
    *g = 'm';
    *c = 'n';
    if (ends(low, n, "ych") || ends(low, n, "ich")) {
        *plural = true;
    } else if (ends(low, n, "go")) {
        *c = 'g';
    } else if (ends(low, n, "mu")) {
        *c = 'd';
    } else if (ends(low, n, "ej")) {
        *g = 'f';
        *c = 'g';
    } else if (ends(low, n, "m")) {
        *c = 'i';
    } else if (low[n - 1] == PL_A_OGONEK) {
        *g = 'f';
        *c = 'i';
    } else if (low[n - 1] == 'a') {
        *g = 'f';
    } else if (low[n - 1] == 'e') {
        *g = 'n';
    } else if (low[n - 1] != 'y' && low[n - 1] != 'i') {
        return false;
    }
    return true;
}

static bool try_hyphen_ordinal(nr *r, const uint8_t *s, size_t n)
{
    size_t k;
    char g, c, code[3];
    bool pl;
    uint64_t v;

    for (k = 0; k < n && dig(s[k]); k++)
        ;
    if (k < 1 || k > 6 || k + 2 > n || s[k] != '-' || s[0] == '0')
        return false;
    if (!suffix_form(r->d, s + k + 1, n - k - 1, &g, &c, &pl))
        return false;
    v = value_of(s, k);
    ordinal_v(r, v, pl ? "q" : ordinal_code(g, c, code));
    return true;
}

/* A Roman numeral of I, V and X, 2 to 39, read as an ordinal when a word that is not a capital follows it or a
   capitalised word stands before it. */
static bool try_roman(nr *r, const uint8_t *s, size_t n)
{
    unsigned v = 0, prev = 0;
    char code[3];
    ctx c;
    clarus_tok nt, pt;
    uint32_t a, b;
    bool by_next = false, by_prev = false;

    if (n < 2 || n > 6)
        return false;
    for (size_t i = n; i > 0; i--) {
        unsigned x = s[i - 1] == 'I' ? 1 : s[i - 1] == 'V' ? 5 : s[i - 1] == 'X' ? 10 : 0;

        if (x == 0)
            return false;
        v = x < prev ? v - x : v + x;
        if (x >= prev)
            prev = x;
    }
    {   /* the canonical spelling of the value, or it is no numeral (IIII, VX, IC) */
        char canon[12];
        size_t m = 0;
        unsigned t = v;

        while (t >= 10 && m < 4) { canon[m++] = 'X'; t -= 10; }
        if (t == 9) { canon[m++] = 'I'; canon[m++] = 'X'; t = 0; }
        if (t >= 5) { canon[m++] = 'V'; t -= 5; }
        if (t == 4) { canon[m++] = 'I'; canon[m++] = 'V'; t = 0; }
        while (t > 0 && t < 4) { canon[m++] = 'I'; t--; }
        if (v < 2 || v > 39 || m != n || memcmp(canon, s, n) != 0)
            return false;
    }
    if (r->tok->len == r->tok->body && clarus_front_peek(r->fe, 1, &nt) == 1 && core_of(&nt, &a, &b) &&
        letterb(r->d, nt.s[a]) && lowb(r->d, nt.s[a]) == nt.s[a])
        by_next = true;
    if (r->off == 0 && clarus_front_peek(r->fe, -1, &pt) == 1 && core_of(&pt, &a, &b) && letterb(r->d, pt.s[a]) &&
        lowb(r->d, pt.s[a]) != pt.s[a] && b - a >= 2 && (pt.flags & CLARUS_TK_FIRST) == 0 && pt.len == pt.body)
        by_prev = true;
    if (!by_next && !by_prev)
        return false;
    c = context(r, r->tok->len == r->tok->body);
    ordinal_v(r, v, ordinal_code(c.ogender, c.ocase, code));
    return true;
}

/* ---- the entry ------------------------------------------------------------------------------------- */

/* A sign before the number (minus, plus), said. */
static void say_sign(nr *r, bool minus, bool plus)
{
    if (minus)
        say(r, "minus");
    if (plus) {
        clarus_buf nm = CLARUS_BUF_INIT;

        if (pl_name_of(r->d, '+', false, &nm) == 1 && r->rc >= 0)
            r->rc = clarus_front_emit_text(r->fe, nm.p, nm.len, SKIP_ALL_NUM);
        clarus_buf_free(&nm);
    }
}

/* A token of letters and digits: each run read as what it is. 0 if it is not one. */
static int mixed_token(nr *r, const uint8_t *s, size_t n)
{
    bool has_d = false, has_l = false, only = true;

    for (size_t i = 0; i < n; i++) {
        bool dg = dig(s[i]);

        has_d = has_d || dg;
        has_l = has_l || (!dg && clarus_is_alpha(s[i])) || s[i] >= 0x80;
        only = only && (dg || clarus_is_alpha(s[i]) || s[i] >= 0x80);
    }
    if (!(has_d && has_l && only))
        return 0;
    for (size_t i = 0; i < n && r->rc >= 0;) {
        size_t j = i;
        bool dg = dig(s[i]);

        while (j < n && dig(s[j]) == dg)
            j++;
        if (dg) {
            if (j - i > 12 || (j - i > 1 && s[i] == '0'))
                digitwise(r, s + i, j - i);
            else
                cardinal_v(r, value_of(s + i, j - i), F_MN);
        } else {
            r->rc = clarus_front_emit_text(r->fe, s + i, j - i, SKIP_ALL_NUM);
        }
        i = j;
    }
    return r->rc < 0 ? r->rc : 1;
}

int pl_try_number(clarus_front *fe, const clarus_tok *tok, const uint8_t *prefix, size_t nprefix, unsigned off)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const uint8_t *s = tok->s;
    size_t n = tok->body, k = 0, ni = 0, fb = 0, fn = 0, end = 0, ps = 0;
    uint8_t ip[32];
    nr r;
    bool sign = false, plus = false, tail = tok->len != tok->body;
    bool stop = tail && s[tok->body] == '.';
    const uint8_t *cells[4];
    size_t lens[4];
    char code[3];

    memset(&r, 0, sizeof r);
    r.fe = fe;
    r.d = d;
    r.off = off;
    r.tok = tok;
    if (prefix != NULL && nprefix < sizeof r.prefix) {
        memcpy(r.prefix, prefix, nprefix);
        r.nprefix = nprefix;
    }
    if (n >= 2 && (s[0] == '-' || s[0] == '+') && dig(s[1])) {
        sign = s[0] == '-';
        plus = s[0] == '+';
        k = 1;
    }
    if (!sign && !plus) {                       /* the shapes that are not a plain number */
        if (try_time(&r, s, n) || try_date(&r, s, n) || try_fraction(&r, s, n) || try_hyphen_ordinal(&r, s, n) ||
            try_roman(&r, s, n) || r.rc < 0)
            return r.rc < 0 ? r.rc : 1;
    }
    /* a currency sign before the digits */
    while (k + ps < n && !dig(s[k + ps]) && !letterb(d, s[k + ps]) && ps < 3)
        ps++;
    if (ps == 0 || k + ps >= n || !dig(s[k + ps]) || !unit_cells(d, s + k, ps, cells, lens))
        ps = 0;
    if (!parse(s + k + ps, n - k - ps, ip, &ni, &fb, &fn, &end)) {
        return mixed_token(&r, s, n);
    }
    if (k + ps + end != n) {
        /* a number followed by the sign of a unit or of a currency: 5%, 5km, 5zł, -5°C */
        size_t un = n - k - ps - end;

        if (ps != 0 || !unit_cells(d, s + k + end, un, cells, lens))
            return mixed_token(&r, s, n);
        say_sign(&r, sign, plus);
        whole(&r, ip, ni, (form){ fn != 0 ? 'm' : unit_gender(cells[0], lens[0]), 'n' });
        if (fn != 0) {
            say(&r, "comma");
            fraction(&r, s + k + fb, fn);
        }
        say_unit_name(&r, s + k + end, un, plural_class(ip, ni, fn != 0));
        return r.rc < 0 ? r.rc : 1;
    }
    if (ps != 0) {                              /* €5, $5,50 */
        say_sign(&r, sign, plus);
        whole(&r, ip, ni, (form){ fn != 0 ? 'm' : unit_gender(cells[0], lens[0]), 'n' });
        if (fn != 0) {
            say(&r, "comma");
            fraction(&r, s + k + ps + fb, fn);
        }
        say_unit_name(&r, s + k, ps, plural_class(ip, ni, fn != 0));
        return r.rc < 0 ? r.rc : 1;
    }
    {   /* a plain number */
        bool intnum = fn == 0 && ni <= 12 && !(ni > 1 && ip[0] == '0') && !sign && !plus && n - k == ni;
        uint64_t v = intnum ? value_of(ip, ni) : 0;
        ctx c = context(&r, !tail || stop);

        say_sign(&r, sign, plus);
        if (intnum && c.next == N_MONTH && v >= 1 && v <= 31 && (!tail || stop)) {
            ordinal_v(&r, v, "mg");                             /* 5 maja, 5. maja */
        } else if (intnum && c.prev_month && ni == 4 && !tail) {
            ordinal_v(&r, v, "mg");                             /* maja 2020 */
        } else if (intnum && c.next == N_YEAR && ni == 4 && !tail) {
            ordinal_v(&r, v, ordinal_code('m', c.ocase, code)); /* w 2020 roku */
        } else {
            form f = c.f;

            f.g = fn != 0 ? 'm' : c.next == N_UNIT ? c.f.g : (v == 1 ? c.noun_g : 'm');
            whole(&r, ip, ni, f);
            if (fn != 0) {
                say(&r, "comma");
                fraction(&r, s + k + fb, fn);
            }
        }
    }
    return r.rc < 0 ? r.rc : 1;
}

/* The core of tok is the symbol of a unit or a currency standing after a number: its name for the count. */
int pl_try_unit(clarus_front *fe, const clarus_tok *tok)
{
    const clarus_langdata *d = clarus_front_data(fe);
    clarus_tok pt;
    uint32_t a, b, pa, pb;
    uint8_t ip[24];
    size_t ni = 0;
    bool frac = false, seen_digit = false;
    const uint8_t *cells[4];
    size_t lens[4];
    nr r;

    if (!core_of(tok, &a, &b) || clarus_front_peek(fe, -1, &pt) != 1 || !core_of(&pt, &pa, &pb))
        return 0;
    if (!dig(pt.s[pb - 1]) || pt.len != pt.body)
        return 0;
    for (uint32_t i = pa; i < pb; i++) {         /* the previous token is a number: digits, stops, a comma */
        uint8_t ch = pt.s[i];

        if (dig(ch)) {
            seen_digit = true;
            if (!frac && ni < sizeof ip)
                ip[ni++] = ch;
        } else if (ch == ',' && seen_digit) {
            frac = true;
        } else if (ch == '/' && seen_digit && !frac) {
            frac = true;                         /* a fraction: the name for a fraction */
            break;
        } else if (!(ch == '.' || (i == pa && (ch == '-' || ch == '+')))) {
            return 0;
        }
    }
    if (ni == 0 || !unit_cells(d, tok->s + a, b - a, cells, lens))
        return 0;
    memset(&r, 0, sizeof r);
    r.fe = fe;
    r.d = d;
    r.tok = tok;
    say_unit_name(&r, tok->s + a, b - a, plural_class(ip, ni, frac));
    return r.rc < 0 ? r.rc : 1;
}

/* An abbreviation CLDR gives (text-abbr.tsv): a day of the week or an era written with its closing stop, or the
   abbreviation of a month after the number of a day. The core of the token is said as its words; the stop is left to
   the reader, which does not end the sentence at it when a word that is not a capital follows (pl_is_abbr_dot). */
int pl_try_abbr(clarus_front *fe, const clarus_tok *tok, const uint8_t *prefix, size_t nprefix)
{
    const clarus_langdata *d = clarus_front_data(fe);
    uint8_t low[24];
    uint32_t a, b;
    size_t cl = 0, el = 0;
    const uint8_t *cls, *ex;
    nr r;

    if (!core_of(tok, &a, &b) || b - a >= sizeof low)
        return 0;
    for (uint32_t i = a; i < b; i++)
        low[i - a] = lowb(d, tok->s[i]);
    cls = tcell(d, "table/abbr", low, b - a, 1, &cl);
    if (cls == NULL || cl != 1)
        return 0;
    if (cls[0] == 'd' || cls[0] == 'e') {
        if (tok->len <= b || tok->s[b] != '.')
            return 0;
    } else {
        clarus_tok pt;
        uint32_t pa, pb;
        unsigned v = 0;

        if (clarus_front_peek(fe, -1, &pt) != 1 || pt.len != pt.body || !core_of(&pt, &pa, &pb) || pb - pa > 2)
            return 0;
        for (uint32_t i = pa; i < pb; i++) {
            if (!dig(pt.s[i]))
                return 0;
            v = v * 10 + (unsigned)(pt.s[i] - '0');
        }
        if (v < 1 || v > 31)
            return 0;
    }
    ex = tcell(d, "table/abbr", low, b - a, 2, &el);
    if (ex == NULL)
        return 0;
    memset(&r, 0, sizeof r);
    r.fe = fe;
    r.d = d;
    r.tok = tok;
    if (prefix != NULL && nprefix < sizeof r.prefix) {
        memcpy(r.prefix, prefix, nprefix);
        r.nprefix = nprefix;
    }
    say_name(&r, ex, el);
    return r.rc < 0 ? r.rc : 1;
}

bool pl_is_abbr_dot(const clarus_front *fe, const clarus_tok *tok)
{
    const clarus_langdata *d = clarus_front_data(fe);
    uint8_t low[24];
    uint32_t a, b;
    size_t cl = 0;
    const uint8_t *cls;

    if (!core_of(tok, &a, &b) || b - a >= sizeof low || tok->len != b + 1 || tok->s[b] != '.')
        return false;
    for (uint32_t i = a; i < b; i++)
        low[i - a] = lowb(d, tok->s[i]);
    cls = tcell(d, "table/abbr", low, b - a, 1, &cl);
    return cls != NULL && cl == 1 && (cls[0] == 'd' || cls[0] == 'e');
}
