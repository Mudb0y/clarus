/*
 * lang/de/src/num.c -- German number and formatted-token expansion: cardinals, grouped thousands,
 * decimals, hundred-style years, ordinals, dates, times, fractions, ranges, ratios, currencies,
 * decade forms, units of area/volume/speed, and bracketed say-as types (ord, card, tel, telpunc,
 * cur, bool, dates, time). Number words come from table/num and CLDR tables.
 *
 * Numbers below 100 form one word, hundreds plus multiplier one word (and remainder another),
 * thousands plus multiplier one word (unless multiplier >= 100), and million+ scale words stand
 * separately. Numbers with a leading zero or >= 13 digits are spoken digit by digit.
 *
 * Emitted number words are marked for word.c: `^` marks a numeral, `=` separates compound parts,
 * and `~` marks unstressed linking `und`. Telephone numbers are spoken as cardinals.
 */
#include <stdio.h>
#include <string.h>

#include "base/scratch.h"
#include "de.h"

typedef struct nb {
    const clarus_langdata *L;
    clarus_front          *fe;
    char                w[160];          /* the word being built */
    size_t              n;
    char                pend[160];       /* with hold: the last word made, not yet said */
    size_t              pn;
    bool                hold;
} nb;

static bool word_of(const clarus_langdata *L, const char *key, const uint8_t **s, size_t *len)
{
    const clarus_pk_dirent *e = L != NULL ? clarus_pack_find(&L->pack, "table/num") : NULL;
    const clarus_pk_table *t;
    int row;

    if (e == NULL)
        return false;
    t = (const clarus_pk_table *)clarus_pack_data(&L->pack, e);
    if ((row = clarus_pk_table_find(t, e->size, key, strlen(key))) < 0)
        return false;
    *s = clarus_pk_table_cell(t, e->size, (uint32_t)row, 1, len);
    return *s != NULL;
}

/* Appends a number component from table/num: `=` separates compound parts, `~` marks unstressed
   parts, and ordinal endings attach directly without a compound break (Eisenberg 2020). */
static void app(nb *b, const char *key)
{
    const uint8_t *s;
    size_t n;
    bool ending = strcmp(key, "oste") == 0 || strcmp(key, "ote") == 0;

    if (!word_of(b->L, key, &s, &n))
        return;
    if (b->n > 0 && !ending && b->n < sizeof b->w - 2) {
        b->w[b->n++] = '=';
        if (strcmp(key, "und") == 0)
            b->w[b->n++] = '~';
    }
    for (size_t i = 0; i < n && b->n < sizeof b->w; i++) {
        if (!ending && i > 0 && i + 4 == n && n > 4 && s[i] == 'z' && s[i + 1] == 'e' && s[i + 2] == 'h' && s[i + 3] == 'n')
            b->w[b->n++] = '=';
        else if (!ending && i == 5 && n > 8 && memcmp(s, "Milli", 5) == 0 && s[5] == 'a')
            b->w[b->n++] = '=';                     /* Milli-arde: a compound of its own parts */
        b->w[b->n++] = (char)de_lower(s[i]);
    }
}

static void app_lit(nb *b, const char *s)
{
    while (*s != 0 && b->n < sizeof b->w)
        b->w[b->n++] = *s++;
}

/* A word of a number is emitted with `^` before its letters: the analysis of the plan reads it as a numeral,
   a content word of the lowest weight, whatever its letters are (a numeral that ends in -t is not a verb). */
static int emit_numeral(clarus_front *fe, const char *w, size_t n)
{
    uint8_t t[170];

    if (n + 1 > sizeof t)
        n = sizeof t - 1;
    t[0] = '^';
    memcpy(t + 1, w, n);
    return clarus_front_emit_word(fe, t, n + 1, 0);
}

static int flush(nb *b)
{
    int rc = 0;

    if (b->n == 0)
        return 0;
    if (b->hold) {
        if (b->pn != 0)
            rc = emit_numeral(b->fe, b->pend, b->pn);
        memcpy(b->pend, b->w, b->n);
        b->pn = b->n;
    } else {
        rc = emit_numeral(b->fe, b->w, b->n);
    }
    b->n = 0;
    return rc < 0 ? rc : 0;
}

static void unit(nb *b, int d, bool ein)
{
    char k[8];

    if (d == 1 && ein) {
        app(b, "ein");
        return;
    }
    k[0] = 'c';
    k[1] = (char)('0' + d);
    k[2] = 0;
    app(b, k);
}

/* One to ninety-nine as a word. `ein` gives ein for one (before und and before tausend). */
static void below100(nb *b, int n, bool ein)
{
    char k[8];

    if (n <= 12 || n == 16 || n == 17) {
        k[0] = 'c';
        k[1] = 0;
        if (n >= 10) {
            k[1] = (char)('0' + n / 10);
            k[2] = (char)('0' + n % 10);
            k[3] = 0;
            app(b, k);
        } else {
            unit(b, n, ein);
        }
        return;
    }
    if (n < 20) {
        unit(b, n - 10, false);
        app(b, "c10");
        return;
    }
    if (n % 10 != 0) {
        unit(b, n % 10, true);
        app(b, "und");
    }
    k[0] = 't';
    k[1] = (char)('0' + n / 10);
    k[2] = '0';
    k[3] = 0;
    app(b, k);
}

static int hundreds(nb *b, int h)               /* h in 1..9: the word of h hundred */
{
    unit(b, h, true);
    app(b, "hundert");
    return flush(b);
}

/* The words of one group of three digits v (1..999) before the scale word `scale` (0: none). */
static int group(nb *b, int v, int scale, bool final_eins, bool next_capital)
{
    int r = v % 100, rc;

    if (v >= 100 && (rc = hundreds(b, v / 100)) != 0)
        return rc;
    if (scale == 0) {
        if (r > 0) {
            below100(b, r, r == 1 && next_capital ? true : (r == 1 ? !final_eins : false));
            if (r == 1 && final_eins && !next_capital) {
                b->n = 0;
                app(b, "c1");
            }
            return flush(b);
        }
        return 0;
    }
    if (scale == 1) {
        if (r > 0)
            below100(b, r, true);
        app(b, "tausend");
        return flush(b);
    }
    {
        const char *name = scale == 2 ? "million" : scale == 3 ? "milliarde" : "billion";
        char k[16];

        if (r > 0) {
            if (r == 1 && v < 100) {
                app(b, "eine");
            } else {
                below100(b, r, false);
            }
            if ((rc = flush(b)) != 0)
                return rc;
        }
        k[0] = 0;
        strcat(k, name);
        strcat(k, v == 1 ? "1" : "2");
        app(b, k);
        return flush(b);
    }
}

/* The cardinal of the digit string d[0..n) (no leading nought, n <= 15) as words. */
static int cardinal(nb *b, const uint8_t *d, size_t n, bool next_capital)
{
    int g[5] = { 0, 0, 0, 0, 0 };
    int rc;

    for (size_t i = 0; i < n; i++) {
        size_t from_end = n - 1 - i;
        int grp = (int)(from_end / 3), pos = (int)(from_end % 3);
        int mul = pos == 0 ? 1 : pos == 1 ? 10 : 100;

        if (grp < 5)
            g[grp] += (d[i] - '0') * mul;
    }
    if (n == 1 && d[0] == '0') {
        app(b, "c0");
        return flush(b);
    }
    for (int s = 4; s >= 0; s--)
        if (g[s] > 0 && (rc = group(b, g[s], s, true, next_capital)) != 0)
            return rc;
    return 0;
}

static int digits_singly(nb *b, const uint8_t *d, size_t n, bool ein_last)
{
    for (size_t i = 0; i < n; i++) {
        unit(b, d[i] - '0', ein_last && i + 1 == n);
        int rc = flush(b);

        if (rc != 0)
            return rc;
    }
    return 0;
}

/* Returns true if the preceding word is a dative/genitive/masculine-accusative determiner or
   contracted preposition requiring weak -en on a following ordinal (Eisenberg 2013). */
bool de_en_before(clarus_front *fe)
{
    static const char *const list[] = { "dem", "den", "des", "am", "im", "zum", "vom", "beim", "ans", "ins" };
    static const char *const det[] = { "ein", "kein", "dies", "jed", "jen", "mein", "dein", "sein", "ihr", "unser",
                                       "euer", "manch", "welch", "solch", "all" };
    const uint8_t *s;
    size_t n;

    if (clarus_front_prev_word(fe, &s, &n) != 0 || s == NULL)
        return false;
    for (size_t i = 0; i < sizeof list / sizeof *list; i++)
        if (strlen(list[i]) == n && memcmp(list[i], s, n) == 0)
            return true;
    for (size_t i = 0; i < sizeof det / sizeof *det; i++) {
        size_t k = strlen(det[i]);

        if (n >= k + 2 && memcmp(det[i], s, k) == 0 && s[n - 2] == 'e' && (s[n - 1] == 'm' || s[n - 1] == 'n' || s[n - 1] == 's') &&
            n - k <= 3)
            return true;
    }
    return false;
}

/* Speaks a cardinal number as an ordinal with suffix `end` (-e, -en, or -er). */
static int ordinal(nb *b, const uint8_t *d, size_t n, const char *end)
{
    long long v = 0;
    int r, rc;

    for (size_t i = 0; i < n; i++)
        v = v * 10 + (d[i] - '0');
    r = (int)clarus_smod64(v, 100);
    if (v == 0) {
        app(b, "o0");
        b->n--;
        app_lit(b, end);
        return flush(b);
    }
    if (r == 0) {                                   /* ...hundert, ...tausend: the last word takes -ste */
        b->hold = true;
        rc = cardinal(b, d, n, false);
        b->hold = false;
        if (rc != 0)
            return rc;
        memcpy(b->w, b->pend, b->pn);
        b->n = b->pn;
        b->pn = 0;
        app(b, "oste");
        app_lit(b, end + 1);                        /* the ending te or ste has its e already */
        return flush(b);
    }
    if (v > r) {
        uint8_t hi[16];
        size_t hn = 0;
        char t[24];

        snprintf(t, sizeof t, "%lld", v - r);
        for (size_t i = 0; t[i]; i++)
            hi[hn++] = (uint8_t)t[i];
        if ((rc = cardinal(b, hi, hn, false)) != 0)
            return rc;
    }
    if (r <= 8) {
        char k[4] = { 'o', (char)('0' + r), 0, 0 };

        app(b, k);
        b->n--;                                     /* the word ends in e: the ending follows */
    } else {
        below100(b, r, false);
        app(b, r >= 20 ? "oste" : "ote");
    }
    app_lit(b, r <= 8 ? end : end + 1);
    return flush(b);
}

/* ---- the token --------------------------------------------------------------------------------- */

static bool dg(int c)
{
    return c >= '0' && c <= '9';
}

static size_t digit_run(const uint8_t *s, size_t n, size_t i)
{
    while (i < n && dg(s[i]))
        i++;
    return i;
}


/* A word of the grammar that is no numeral (bis, zu, ja): said as the word it is. */
static int say_gram(nb *b, const char *w)
{
    int rc = clarus_front_emit_word(b->fe, (const uint8_t *)w, strlen(w), 0);

    return rc < 0 ? rc : 0;
}

static int say_key(nb *b, const char *k)
{
    app(b, k);
    return flush(b);
}

static int say_text(nb *b, const uint8_t *t, size_t n)
{
    return clarus_front_emit_text(b->fe, t, n, DE_SKIP_DICT) < 0 ? CLARUS_E_INTERNAL : 0;
}

/* Speaks d[0..n): digit-by-digit for leading zeros or >= 13 digits, hundred-style for 1100..1999
   when `hundreds` (number mode 1) is enabled, otherwise as a cardinal. */
static int say_number(nb *b, const uint8_t *d, size_t n, bool next_cap, bool hundreds)
{
    if (n > 1 && d[0] == '0')
        return digits_singly(b, d, n, next_cap);
    if (n >= 13)
        return digits_singly(b, d, n, next_cap);
    if (hundreds && n == 4 && d[0] == '1' && d[1] >= '1') {
        int hi = (d[0] - '0') * 10 + (d[1] - '0'), lo = (d[2] - '0') * 10 + (d[3] - '0'), rc;

        below100(b, hi, false);
        app(b, "hundert");
        if ((rc = flush(b)) != 0)
            return rc;
        if (lo > 0) {
            below100(b, lo, false);
            return flush(b);
        }
        return 0;
    }
    return cardinal(b, d, n, next_cap);
}

/* Speaks a number with an attached suffix (e.g. decade form: achtziger). */
static int say_suffixed(nb *b, const uint8_t *d, size_t n, const char *suffix)
{
    int rc;

    if (n > 1 && d[0] == '0')
        return digits_singly(b, d, n, false);
    b->hold = true;
    rc = cardinal(b, d, n, false);
    b->hold = false;
    if (rc != 0)
        return rc;
    if (b->pn == 0)
        return 0;
    memcpy(b->w, b->pend, b->pn);
    b->n = b->pn;
    b->pn = 0;
    app_lit(b, suffix);
    return flush(b);
}

static int month_name(nb *b, int m)
{
    char k[4] = { 'm', (char)('0' + m / 10), (char)('0' + m % 10), 0 };

    return say_key(b, k);
}

static bool next_token(clarus_front *fe, clarus_tok *t)
{
    return clarus_front_peek(fe, 1, t) == 1;
}

static bool is_cap_tok(const clarus_tok *t)
{
    size_t i = 0;

    while (i < t->len && (t->s[i] == '"' || t->s[i] == '(' || t->s[i] == 0x84 || t->s[i] == 0x93 || t->s[i] == 0xBB))
        i++;
    return i < t->len && de_is_upper(t->s[i]);
}

/* A token that is exactly the word `w` (small letters), the marks after it ignored. */
static bool tok_is(const clarus_tok *t, const char *w)
{
    size_t k = strlen(w);

    if (t->body != k)
        return false;
    for (size_t i = 0; i < k; i++)
        if (de_lower(t->s[i]) != (uint8_t)w[i])
            return false;
    return true;
}

/* The marks after a consumed token: the stop that is a sentence end makes its break as ever. */
static int consumed_marks(clarus_front *fe, const clarus_tok *t)
{
    return t->len > t->body ? de_marks(fe, t->s + t->body, t->len - t->body) : 0;
}

/* ---- money --------------------------------------------------------------------------------------- */

static const char *sign_code(int c)
{
    switch (c) {
    case 0x80: return "EUR";
    case '$': return "USD";
    case 0xA3: return "GBP";
    case 0xA5: return "JPY";
    default: return NULL;
    }
}

/* The currency a token names: a currency sign, or an ISO code of three capitals the CLDR has a name for. */
static bool currency_tok(const clarus_langdata *L, const clarus_tok *t, int *sign, char code[4])
{
    size_t n;

    *sign = 0;
    code[0] = 0;
    if (t->body == 1 && sign_code(t->s[0]) != NULL) {
        *sign = t->s[0];
        strcpy(code, sign_code(t->s[0]));
        return true;
    }
    if (t->body == 3 && de_is_upper(t->s[0]) && de_is_upper(t->s[1]) && de_is_upper(t->s[2])) {
        char key[16];

        memcpy(code, t->s, 3);
        code[3] = 0;
        snprintf(key, sizeof key, "%s:name:-", code);
        return de_cell(L, "cldr-currency", key, strlen(key), 1, &n) != NULL;
    }
    return false;
}

static int say_currency(nb *b, int sign, const char code[4], bool one)
{
    const clarus_langdata *L = b->L;
    const uint8_t *nm;
    size_t n;
    char key[24];

    if (sign == 0) {
        /* a code whose symbol is one character is said by that character's name (Euro, Dollar) */
        size_t sn;
        const uint8_t *sy;

        snprintf(key, sizeof key, "%s:symbol", code);
        sy = de_cell(L, "cldr-currency", key, strlen(key), 1, &sn);
        if (sy != NULL && sn == 1 && !de_is_letter(sy[0]))
            sign = sy[0];
    }
    if (sign != 0) {
        uint8_t c = (uint8_t)sign;

        if ((nm = de_cell(L, "cldr-annot", &c, 1, 1, &n)) != NULL)
            return say_text(b, nm, n);
    }
    snprintf(key, sizeof key, "%s:name:%s", code, one ? "one" : "other");
    if ((nm = de_cell(L, "cldr-currency", key, strlen(key), 1, &n)) == NULL) {
        snprintf(key, sizeof key, "%s:name:-", code);
        nm = de_cell(L, "cldr-currency", key, strlen(key), 1, &n);
    }
    return nm == NULL ? 0 : say_text(b, nm, n);
}

static int say_cent(nb *b)
{
    uint8_t c = 0xA2;
    const uint8_t *nm;
    size_t n;

    nm = de_cell(b->L, "cldr-annot", &c, 1, 1, &n);
    return nm == NULL ? 0 : say_text(b, nm, n);
}

/* Speaks a monetary amount: whole part, currency name, and minor unit (or minor unit + cent when whole is 0). */
static int say_money(nb *b, const uint8_t *d, size_t dn, const uint8_t *frac, size_t fn, int sign, const char code[4])
{
    bool zero = dn == 1 && d[0] == '0', one = dn == 1 && d[0] == '1';
    int rc;

    if (zero && fn == 2 && !(frac[0] == '0' && frac[1] == '0')) {
        if (frac[0] == '0')
            unit(b, frac[1] - '0', true);
        else
            below100(b, (frac[0] - '0') * 10 + (frac[1] - '0'), true);
        if ((rc = flush(b)) != 0)
            return rc;
        return say_cent(b);
    }
    if (dn > 1 && d[0] == '0')
        rc = digits_singly(b, d, dn, false);
    else
        rc = say_number(b, d, dn, true, false);
    if (rc != 0)
        return rc;
    if ((rc = say_currency(b, sign, code, one)) != 0)
        return rc;
    if (fn == 2 && !(frac[0] == '0' && frac[1] == '0')) {
        if (frac[0] == '0')
            unit(b, frac[1] - '0', true);
        else
            below100(b, (frac[0] - '0') * 10 + (frac[1] - '0'), true);
        return flush(b);
    }
    return 0;
}

/* ---- the shapes of a number written in digits ------------------------------------------------------ */

typedef struct num {
    uint8_t whole[48];
    size_t  wn;
    uint8_t frac[48];
    size_t  fn;
    char    mark;                   /* ',' or '.' before the fraction, 0 for none */
    bool    sep;                    /* thousands separators were read             */
} num;

/* 1.234.567: dot-separated three-digit groups after an initial 1-3 nonzero digits. */
static bool thousands_ok(const uint8_t *s, size_t n)
{
    size_t i = 0, groups = 0;

    while (i < n) {
        size_t j = digit_run(s, n, i);

        if (groups == 0 ? (j - i < 1 || j - i > 3 || s[i] == '0') : j - i != 3)
            return false;
        groups++;
        if (j < n && s[j] != '.')
            return false;
        if (j >= n)
            break;
        i = j + 1;
    }
    return groups >= 2;
}

/* Scans a plain number (integer with optional dot thousands separators and comma/dot fraction). */
static size_t scan_plain(const uint8_t *s, size_t n, size_t i, num *r, bool stop_after)
{
    size_t p = digit_run(s, n, i), q;

    memset(r, 0, sizeof *r);
    if (p == i)
        return 0;
    /* groups joined by full stops or spaces are not collected here: a space joins tokens, see de_try_number */
    if (p < n && s[p] == '.') {
        size_t e = p;

        while (e + 1 < n && s[e] == '.' && dg(s[e + 1]))
            e = digit_run(s, n, e + 1);
        if (e > p && thousands_ok(s + i, e - i)) {
            for (size_t k = i; k < e && r->wn < sizeof r->whole; k++)
                if (s[k] != '.')
                    r->whole[r->wn++] = s[k];
            r->sep = true;
            p = e;
        }
    }
    if (!r->sep) {
        for (size_t k = i; k < p && r->wn < sizeof r->whole; k++)
            r->whole[r->wn++] = s[k];
    }
    (void)stop_after;
    if (p + 1 < n && (s[p] == ',' || s[p] == '.') && dg(s[p + 1])) {
        q = digit_run(s, n, p + 1);
        r->mark = (char)s[p];
        for (size_t k = p + 1; k < q && r->fn < sizeof r->frac; k++)
            r->frac[r->fn++] = s[k];
        p = q;
    }
    return p;
}

/* Speaks a scanned plain number. */
static int say_plain(nb *b, const num *r, bool next_cap, bool hundreds)
{
    int rc;

    if (r->wn == 1 && r->whole[0] == '0' && r->fn > 0 && false)
        return 0;
    rc = say_number(b, r->whole, r->wn, r->mark != 0 ? false : next_cap, hundreds && r->mark == 0 && !r->sep);
    if (rc != 0 || r->mark == 0)
        return rc;
    if ((rc = say_key(b, r->mark == ',' ? "komma" : "s:punkt")) != 0)
        return rc;
    if (r->fn <= 2 && r->frac[0] != '0') {
        if (r->fn == 1)
            unit(b, r->frac[0] - '0', false);
        else
            below100(b, (r->frac[0] - '0') * 10 + (r->frac[1] - '0'), false);
        return flush(b);
    }
    return digits_singly(b, r->frac, r->fn, false);
}

/* Validates time H:MM (hour 0..24, two-digit minute 00..59). */
static bool time_ok(const uint8_t *s, size_t a, size_t b2, size_t c, size_t d)
{
    int h = 0, m;

    if (b2 - a < 1 || b2 - a > 2 || d - c != 2)
        return false;
    for (size_t i = a; i < b2; i++)
        h = h * 10 + (s[i] - '0');
    m = (s[c] - '0') * 10 + (s[c + 1] - '0');
    return h <= 24 && m <= 59;
}

static int say_time(nb *b, const uint8_t *s, size_t a, size_t b2, size_t c)
{
    int h = 0, m = (s[c] - '0') * 10 + (s[c + 1] - '0'), rc;

    for (size_t i = a; i < b2; i++)
        h = h * 10 + (s[i] - '0');
    if (h == 0)
        rc = say_key(b, "c0");
    else {
        below100(b, h, true);
        rc = flush(b);
    }
    if (rc != 0 || (rc = say_key(b, "uhr")) != 0)
        return rc;
    if (m > 0) {
        below100(b, m, false);
        return flush(b);
    }
    return 0;
}

/* Speaks a date D.M., D.M.YY, or D.M.YYYY (ordinal day, month name, optional year). */
static int say_date(nb *b, int day, int month, const uint8_t *y, size_t yn)
{
    char dd[4];
    int rc;

    snprintf(dd, sizeof dd, "%d", day);
    rc = ordinal(b, (const uint8_t *)dd, strlen(dd), de_en_before(b->fe) ? "en" : "er");
    if (rc != 0 || (rc = month_name(b, month)) != 0)
        return rc;
    if (yn > 0)
        return say_number(b, y, yn, false, b->fe != NULL && clarus_front_state(b->fe)->number_mode == 1);
    return 0;
}

/* Speaks a one-digit fraction over denominator 2..9 (numerator + ordinal stem + -l). */
static int say_fraction(nb *b, int num_d, int den)
{
    static const char *const ord[] = { "", "", "halb", "dritte", "vierte", "f\xFCnfte", "sechste", "siebte", "achte", "neunte" };
    int rc;

    if (den == 2 && num_d != 1) {
        app_lit(b, "halbe");                        /* plural halbe without repeating the numerator */
        return flush(b);
    }
    unit(b, num_d, true);
    if (den == 2) {
        app_lit(b, "halb");
    } else {
        for (const char *p = ord[den]; *p != 0 && b->n < sizeof b->w; p++)
            b->w[b->n++] = *p;
        app_lit(b, "l");
    }
    rc = flush(b);
    return rc;
}

static bool vulgar(uint8_t c, int *nu, int *de)
{
    switch (c) {
    case 0xBD: *nu = 1; *de = 2; return true;
    case 0xBC: *nu = 1; *de = 4; return true;
    case 0xBE: *nu = 3; *de = 4; return true;
    default: return false;
    }
}

/* ---- the reading of a token that begins with a digit, or a sign and a digit ------------------------- */

/* Reads the letters, symbols and what follows a number inside one token. */
static int say_rest(clarus_front *fe, int depth, const uint8_t *s, size_t n)
{
    return n == 0 ? 0 : de_read_run_depth(fe, s, n, false, depth + 1);
}

/* Consumes trailing "Uhr" after a time expression that already spoke it. */
static int eat_uhr(clarus_front *fe, const clarus_tok *next)
{
    int rc;

    if (next == NULL || !tok_is(next, "uhr"))
        return 1;
    rc = clarus_front_consume(fe, 1);
    if (rc < 0)
        return rc;
    return consumed_marks(fe, next) == 0 ? 1 : CLARUS_E_INTERNAL;
}

/* One number of a token: what de_try_number does for the token t, except that a number that a sign
   or a dash joins to the next is said and the next is put in *chain (whose s is otherwise NULL) for
   the caller to read in turn, so that a token of many joined numbers costs no stack. b and r are
   the reading's buffers. */
static int try_one(clarus_front *fe, const clarus_tok *t, int stop, int depth, clarus_tok *chain, nb *b, num *r)
{
    const clarus_langdata *L = clarus_front_data(fe);
    const clarus_text_state *ts = clarus_front_state(fe);
    const uint8_t *s = t->s;
    size_t n = t->len, p;
    bool ord = (stop & 1) != 0, has_stop = (stop & 2) != 0;
    bool hundreds = ts->number_mode == 1;
    clarus_tok next;
    int rc, nu, de;
    bool next_cap = false, have_next;

    if (n == 0)
        return 0;
    memset(b, 0, sizeof *b);
    b->L = L;
    b->fe = fe;
    have_next = next_token(fe, &next);
    if (have_next && next.len > 0)
        next_cap = is_cap_tok(&next);

    /* a currency sign in front: €5,50 */
    if (n > 1 && sign_code(s[0]) != NULL && dg(s[1])) {
        const char *code = sign_code(s[0]);
        num m;

        p = scan_plain(s, n, 1, &m, false);
        if (p == n && m.wn <= 12 && (m.mark == 0 || m.mark == ',' || m.mark == '.'))
            return say_money(b, m.whole, m.wn, m.frac, m.fn, s[0], code) == 0 ? 1 : CLARUS_E_INTERNAL;
        return 0;
    }
    if (n == 1 && vulgar(s[0], &nu, &de))
        return say_fraction(b, nu, de) == 0 ? 1 : CLARUS_E_INTERNAL;
    /* a sign in front */
    if (n > 1 && (s[0] == '-' || s[0] == '+') && dg(s[1])) {
        clarus_tok rest = *t;

        rc = s[0] == '-' ? say_key(b, "minus") : say_gram(b, "plus");
        if (rc != 0)
            return rc;
        rest.s = s + 1;
        rest.len = (uint32_t)(n - 1);
        rest.body = rest.len;
        *chain = rest;                  /* the number after the sign: the caller goes round again */
        return 0;
    }
    if (!dg(s[0]))
        return 0;

    p = digit_run(s, n, 0);

    /* a time, or a ratio: 12:30  3:2 */
    if (p < n && s[p] == ':' && p + 1 < n && dg(s[p + 1])) {
        size_t q = digit_run(s, n, p + 1);

        if (time_ok(s, 0, p, p + 1, q)) {
            size_t e = q;

            rc = say_time(b, s, 0, p, p + 1);
            if (rc != 0)
                return rc;
            if (e + 2 < n + 0 && s[e] == ':' && e + 3 == n && dg(s[e + 1]) && dg(s[e + 2]) && false)
                return 1;
            if (have_next && tok_is(&next, "uhr") && e + 3 <= n && s[e] == ':' && dg(s[e + 1]) && dg(s[e + 2]) && e + 3 == n) {
                /* seconds, then Uhr: zwölf Uhr dreißig und fünfzehn Sekunden */
                int sec = (s[e + 1] - '0') * 10 + (s[e + 2] - '0');

                say_gram(b, "und");
                below100(b, sec, false);
                flush(b);
                say_text(b, (const uint8_t *)"Sekunden", 8);
                rc = clarus_front_consume(fe, 1);
                if (rc < 0)
                    return rc;
                return consumed_marks(fe, &next) == 0 ? 1 : CLARUS_E_INTERNAL;
            }
            if (e < n)
                return say_rest(fe, depth, s + e, n - e) == 0 ? 1 : CLARUS_E_INTERNAL;
            return eat_uhr(fe, have_next ? &next : NULL);
        }
        {
            /* not a time: zu */
            uint8_t a[40], c2[40];
            size_t an = 0, cn = 0;

            if (q != n)
                return 0;
            for (size_t k = 0; k < p && an < sizeof a; k++)
                a[an++] = s[k];
            for (size_t k = p + 1; k < q && cn < sizeof c2; k++)
                c2[cn++] = s[k];
            if ((rc = say_number(b, a, an, false, false)) != 0 || (rc = say_gram(b, "zu")) != 0)
                return rc;
            rc = say_number(b, c2, cn, next_cap, false);
            return rc == 0 ? 1 : CLARUS_E_INTERNAL;
        }
    }
    /* a time written with a full stop before Uhr: 12.30 Uhr */
    if (p < n && s[p] == '.' && have_next && tok_is(&next, "uhr") && p + 3 == n && dg(s[p + 1]) && dg(s[p + 2]) &&
        time_ok(s, 0, p, p + 1, p + 3)) {
        rc = say_time(b, s, 0, p, p + 1);
        return rc == 0 ? eat_uhr(fe, &next) : CLARUS_E_INTERNAL;
    }
    /* a date: D.M. D.M.YY D.M.YYYY */
    if (p < n && s[p] == '.' && p - 0 <= 2) {
        size_t m1 = digit_run(s, n, p + 1), y1;

        if (m1 > p + 1 && m1 - (p + 1) <= 2) {
            int day = 0, month = 0;

            for (size_t k = 0; k < p; k++)
                day = day * 10 + (s[k] - '0');
            for (size_t k = p + 1; k < m1; k++)
                month = month * 10 + (s[k] - '0');
            if (day >= 1 && day <= 31 && month >= 1 && month <= 12) {
                if (m1 < n && s[m1] == '.' && m1 + 1 < n && dg(s[m1 + 1])) {
                    y1 = digit_run(s, n, m1 + 1);
                    if (y1 - (m1 + 1) == 2 || y1 - (m1 + 1) == 4) {
                        rc = say_date(b, day, month, s + m1 + 1, y1 - (m1 + 1));
                        if (rc != 0)
                            return rc;
                        if (y1 < n)
                            return say_rest(fe, depth, s + y1, n - y1) == 0 ? 1 : CLARUS_E_INTERNAL;
                        return 1;
                    }
                } else if (m1 == n && has_stop) {
                    rc = say_date(b, day, month, NULL, 0);
                    return rc == 0 ? 1 : CLARUS_E_INTERNAL;
                }
            }
        }
    }
    /* a fraction n/d: one digit over denominator 2 to 9 */
    if (p == 1 && p + 2 == n + 0 - 0 && false)
        return 0;
    if (p < n && s[p] == '/' && p + 1 < n && dg(s[p + 1])) {
        size_t q = digit_run(s, n, p + 1);

        if (p == 1 && q == p + 2 && s[0] != '0' && s[p + 1] >= '2' && s[p + 1] <= '9') {
            rc = say_fraction(b, s[0] - '0', s[p + 1] - '0');
            if (rc != 0)
                return rc;
            return q < n ? (say_rest(fe, depth, s + q, n - q) == 0 ? 1 : CLARUS_E_INTERNAL) : 1;
        }
        /* the slash is named, the two numbers read as numbers */
        {
            uint8_t a[40], c2[40];
            size_t an = 0, cn = 0;

            for (size_t k = 0; k < p && an < sizeof a; k++)
                a[an++] = s[k];
            for (size_t k = p + 1; k < q && cn < sizeof c2; k++)
                c2[cn++] = s[k];
            if ((rc = say_number(b, a, an, false, false)) != 0 || (rc = say_key(b, "s:schraegstrich")) != 0)
                return rc;
            rc = say_number(b, c2, cn, false, false);
            if (rc != 0)
                return rc;
            if (q < n) {
                if (s[q] == '/' && q + 1 < n && dg(s[q + 1])) {
                    size_t q2 = digit_run(s, n, q + 1);

                    say_key(b, "s:schraegstrich");
                    say_number(b, s + q + 1, q2 - q - 1, false, false);
                    q = q2;
                }
                if (q < n)
                    return say_rest(fe, depth, s + q, n - q) == 0 ? 1 : CLARUS_E_INTERNAL;
            }
            return 1;
        }
    }
    /* the ordinary number: whole, separators, a fraction */
    p = scan_plain(s, n, 0, r, has_stop);
    if (p == 0)
        return 0;
    if (r->wn > 40)
        return 0;
    /* space-separated groups of three digits (e.g. 1 234 567) */
    if (p == n && r->mark == 0 && !r->sep && r->wn >= 1 && r->wn <= 3 && r->whole[0] != '0' && (stop & 6) == 0 && have_next) {
        clarus_tok g[5];
        int k = 0;
        uint8_t all[48];
        size_t an = r->wn;

        memcpy(all, r->whole, an);
        while (k < 4 && clarus_front_peek(fe, k + 1, &g[k]) == 1 && g[k].body == 3 && digit_run(g[k].s, 3, 0) == 3) {
            bool marks = g[k].len > g[k].body;

            memcpy(all + an, g[k].s, 3);
            an += 3;
            k++;
            if (marks)
                break;
        }
        if (k > 0) {
            clarus_tok after;
            bool cap = clarus_front_peek(fe, k + 1, &after) == 1 && after.len > 0 && is_cap_tok(&after) && g[k - 1].len == g[k - 1].body;

            if ((rc = say_number(b, all, an, cap, false)) != 0)
                return rc;
            rc = clarus_front_consume(fe, (unsigned)k);
            if (rc < 0)
                return rc;
            return consumed_marks(fe, &g[k - 1]) == 0 ? 1 : CLARUS_E_INTERNAL;
        }
    }
    /* more groups joined by full stops (1.2.3): each group a number, the stops named */
    if (p < n && s[p] == '.' && p + 1 < n && dg(s[p + 1])) {
        uint8_t g[48];
        size_t gn;

        rc = say_plain(b, r, false, false);
        while (rc == 0 && p < n && s[p] == '.' && p + 1 < n && dg(s[p + 1])) {
            size_t q = digit_run(s, n, p + 1);

            gn = 0;
            for (size_t k = p + 1; k < q && gn < sizeof g; k++)
                g[gn++] = s[k];
            if ((rc = say_key(b, "s:punkt")) != 0)
                break;
            rc = gn >= 3 ? digits_singly(b, g, gn, false) : say_number(b, g, gn, false, false);
            p = q;
        }
        if (rc == 0 && p < n)
            rc = say_rest(fe, depth, s + p, n - p);
        return rc == 0 ? 1 : CLARUS_E_INTERNAL;
    }
    /* a range: 5-10, a dash tight between numbers */
    if (p + 1 < n && (s[p] == '-' || s[p] == 0x96) && dg(s[p + 1]) && r->mark == 0) {
        clarus_tok second = *t;
        bool years = p == 4 && digit_run(s, n, p + 1) - (p + 1) == 4 && r->wn == 4;

        rc = say_plain(b, r, false, hundreds && years);
        if (rc != 0)
            return rc;
        if (s[p] == '-') {
            if ((rc = (years ? say_gram(b, "bis") : say_key(b, "s:bindestrich"))) != 0)
                return rc;
        }
        second.s = s + p + 1;
        second.len = (uint32_t)(n - p - 1);
        second.body = second.len;
        *chain = second;                /* the second number: the caller goes round again */
        return 0;
    }
    /* what follows: nothing, or a suffix */
    {
        const uint8_t *rest = s + p;
        size_t rn = n - p;
        bool plain = r->mark == 0;
        bool money = false;
        int sign = 0;
        char code[4];

        /* an amount before a currency, written after it as a token or in the same token: 5,50 €  5€  5,-EUR */
        {
            bool dash = rn >= 2 && rest[0] == ',' && (rest[1] == '-' || rest[1] == 0x96);
            size_t cn = dash ? 2 : 0;
            clarus_tok attached;
            bool next_cur = false, att_cur = false;

            memset(&attached, 0, sizeof attached);
            attached.s = rest + cn;
            attached.len = attached.body = (uint32_t)(rn - cn);
            if (rn > cn && currency_tok(L, &attached, &sign, code))
                att_cur = true;
            else if (rn == cn && have_next && currency_tok(L, &next, &sign, code))
                next_cur = true;
            if ((att_cur || next_cur) && r->wn <= 12 && !(r->wn > 1 && r->whole[0] == '0') &&
                (r->mark == 0 || r->mark == ',') && (r->fn == 0 || r->fn == 2) && !(dash && r->mark != 0)) {
                rc = say_money(b, r->whole, r->wn, dash ? NULL : r->frac, dash ? 0 : r->fn, sign, code);
                if (rc != 0)
                    return rc;
                if (next_cur) {
                    rc = clarus_front_consume(fe, 1);
                    if (rc < 0)
                        return rc;
                    return consumed_marks(fe, &next) == 0 ? 1 : CLARUS_E_INTERNAL;
                }
                return 1;
            }
        }
        (void)money;
        /* an ordinal: the stop is the ordinal's */
        if (rn == 0 && ord && plain && !r->sep) {
            char end[3] = "e";
            const char *e = de_ordinal_end(fe, have_next ? &next : NULL);

            strcpy(end, e);
            if ((r->wn > 1 && r->whole[0] == '0') || r->wn > 12)
                return 0;
            return ordinal(b, r->whole, r->wn, end) == 0 ? 1 : CLARUS_E_INTERNAL;
        }
        /* the decade form: 80er */
        if (plain && !r->sep && rn >= 2 && rest[0] == 'e' && rest[1] == 'r' && (rn == 2 || (rn == 3 && (rest[2] == 'n' || rest[2] == 's'))) &&
            r->wn <= 4) {
            char suf[4] = { 'e', 'r', 0, 0 };

            if (rn == 3)
                suf[2] = (char)rest[2];
            return say_suffixed(b, r->whole, r->wn, suf) == 0 ? 1 : CLARUS_E_INTERNAL;
        }
        /* a number before a compound unit such as m² or km/h */
        rc = say_plain(b, r, next_cap && rn == 0, hundreds);
        if (rc != 0)
            return rc;
        if (rn > 0)
            return say_rest(fe, depth, rest, rn) == 0 ? 1 : CLARUS_E_INTERNAL;
        if (have_next && next.len > 0 && de_unit_token(fe, &next, r->wn == 1 && r->whole[0] == '1' && r->mark == 0) > 0) {
            rc = clarus_front_consume(fe, 1);
            if (rc < 0)
                return rc;
            return consumed_marks(fe, &next) == 0 ? 1 : CLARUS_E_INTERNAL;
        }
    }
    return 1;
}

/* How deep the reading of what follows a number (say_rest) may take the number reader into itself:
   12:30:12:30... goes one level deeper at each colon. Past it, the digits are spelled, as digits
   the number reader does not take always are. */
enum { DE_NUM_DEPTH_MAX = 6 };

/* the buffers of one number, on the scratch stack (base/scratch.h) */
typedef struct try_tmp {
    nb  b;
    num r;
} try_tmp;

int de_try_number_depth(clarus_front *fe, const clarus_tok *t, int stop, int depth)
{
    clarus_tok cur = *t;
    bool chained = false;
    size_t mark;
    try_tmp *tmp;
    int rc;

    if (depth > DE_NUM_DEPTH_MAX)
        return 0;
    mark = clarus_scratch_mark();
    tmp = CLARUS_SCRATCH_NEW(try_tmp, 1);
    if (tmp == NULL) {
        clarus_scratch_release(mark);
        return CLARUS_E_NOMEM;
    }
    for (;;) {
        clarus_tok next;

        next.s = NULL;
        rc = try_one(fe, &cur, stop, depth, &next, &tmp->b, &tmp->r);
        if (rc != 0 || next.s == NULL)
            break;
        cur = next;
        chained = true;
    }
    /* a joined number the reader did not take: the rest of the token, read on as it stands */
    if (chained && rc == 0)
        rc = say_rest(fe, depth, cur.s, cur.len) == 0 ? 1 : CLARUS_E_INTERNAL;
    clarus_scratch_release(mark);
    return rc;
}

int de_try_number(clarus_front *fe, const clarus_tok *t, int stop)
{
    return de_try_number_depth(fe, t, stop, 0);
}

/* A sign that stands alone and that the number reader names: percent, euro, dollar, paragraph. */
int de_try_sign(clarus_front *fe, const clarus_tok *t)
{
    nb b;
    int nu, de;

    if (t->len != 1)
        return 0;
    memset(&b, 0, sizeof b);
    b.L = clarus_front_data(fe);
    b.fe = fe;
    if (vulgar(t->s[0], &nu, &de))
        return say_fraction(&b, nu, de) == 0 ? 1 : CLARUS_E_INTERNAL;
    switch (t->s[0]) {
    case '%': app(&b, "s:prozent"); break;
    case 0x80: app(&b, "s:euro"); break;
    case '$': app(&b, "s:dollar"); break;
    case 0xA7: app(&b, "s:paragraf"); break;
    default: return 0;
    }
    return flush(&b) == 0 ? 1 : CLARUS_E_INTERNAL;
}

/* The cardinal of the digit string d[0..n) as words (a Roman numeral's value). */
int de_say_cardinal(clarus_front *fe, const uint8_t *d, size_t n)
{
    nb b;

    memset(&b, 0, sizeof b);
    b.L = clarus_front_data(fe);
    b.fe = fe;
    return say_number(&b, d, n, false, false);
}

/* ---- ordinal inflection -------------------------------------------------------------------------- */

static bool noun_ends(const clarus_tok *t, const char *const *list, size_t k)
{
    for (size_t i = 0; i < k; i++) {
        size_t m = strlen(list[i]);

        if (t->body >= m + 2 && memcmp(t->s + t->body - m, list[i], m) == 0)
            return true;
    }
    return false;
}

/* The ending the ordinal takes: -en after a dative, genitive or masculine accusative form or a contracted
   preposition, after der before a noun of the feminine or plural endings and after die before a plural
   ending; -e otherwise. Which noun is feminine or plural is read off its ending, as the grammar's
   classes of nouns give them (Eisenberg 2013): -ung, -heit, -keit, -schaft, -ion, -ik, -ur and -e are
   feminine; -n, -en, -er and -s end plurals. */
const char *de_ordinal_end(clarus_front *fe, const clarus_tok *next)
{
    static const char *const fem[] = { "e", "ung", "heit", "keit", "schaft", "ion", "ik", "ur", "in", "t\xE4t" };
    static const char *const pl[] = { "n", "en", "er", "s" };
    const uint8_t *p;
    size_t pn;

    if (de_en_before(fe))
        return "en";
    if (clarus_front_prev_word(fe, &p, &pn) == 0 && p != NULL && next != NULL && next->len > 0 && is_cap_tok(next)) {
        if (pn == 3 && memcmp(p, "der", 3) == 0 &&
            (noun_ends(next, fem, sizeof fem / sizeof *fem) || noun_ends(next, pl, sizeof pl / sizeof *pl)))
            return "en";
        if (pn == 3 && memcmp(p, "die", 3) == 0 && noun_ends(next, pl, sizeof pl / sizeof *pl) &&
            !noun_ends(next, fem, 1))
            return "en";
    }
    return "e";
}

/* ---- units with a superscript or a slash --------------------------------------------------------- */

/* A token after a number that is the short form of a unit of the CLDR that has a superscript or a slash
   (m², m³, km/h): said as the unit's long name, in the singular after one. 1 if it was said. */
int de_unit_token(clarus_front *fe, const clarus_tok *t, bool one)
{
    const clarus_langdata *L = clarus_front_data(fe);
    const clarus_pk_dirent *e = clarus_pack_find(&L->pack, "table/cldr-units");
    const clarus_pk_table *tab;
    bool special = false;

    if (e == NULL || t->body == 0 || t->body > 16)
        return 0;
    for (uint32_t i = 0; i < t->body; i++)
        if (t->s[i] == 0xB2 || t->s[i] == 0xB3 || t->s[i] == '/')
            special = true;
    if (!special)
        return 0;
    tab = (const clarus_pk_table *)clarus_pack_data(&L->pack, e);
    for (uint32_t row = 0; row < tab->nrow; row++) {
        size_t kn, vn;
        const uint8_t *k = clarus_pk_table_cell(tab, e->size, row, 0, &kn);
        const uint8_t *v = clarus_pk_table_cell(tab, e->size, row, 1, &vn);

        if (k == NULL || v == NULL || kn < 12 || memcmp(k, "short:", 6) != 0 || kn < 7 || memcmp(k + kn - 6, ":other", 6) != 0)
            continue;
        if (vn > 4 && memcmp(v, "{0} ", 4) == 0 && vn - 4 == t->body && memcmp(v + 4, t->s, t->body) == 0) {
            char key[96];
            size_t un = kn - 6 - 6;
            size_t ln;
            const uint8_t *lv;

            if (un + 16 > sizeof key)
                return 0;
            memcpy(key, "long:", 5);
            memcpy(key + 5, k + 6, un);
            memcpy(key + 5 + un, one ? ":one" : ":other", one ? 4 : 6);
            lv = de_cell(L, "cldr-units", key, 5 + un + (one ? 4 : 6), 1, &ln);
            if (lv != NULL && ln > 4 && memcmp(lv, "{0} ", 4) == 0)
                return clarus_front_emit_text(fe, lv + 4, ln - 4, DE_SKIP_DICT) < 0 ? 0 : 1;
            return 0;
        }
    }
    return 0;
}

/* ---- bracketed say-as readers -------------------------------------------------------------------- */

/* The digits and the first separator of a field: the digits of s[0..n) with everything else left out. */
static size_t only_digits(const uint8_t *s, size_t n, uint8_t *out, size_t max)
{
    size_t k = 0;

    for (size_t i = 0; i < n && k < max; i++)
        if (dg(s[i]))
            out[k++] = s[i];
    return k;
}

/* Splits s[0..n) at the characters of `seps` into at most `max` fields of digits. */
static int fields(const uint8_t *s, size_t n, const char *seps, size_t from[], size_t len[], int max)
{
    int k = 0;
    size_t i = 0;

    while (i < n && k < max) {
        size_t j = i;

        while (j < n && strchr(seps, s[j]) == NULL)
            j++;
        from[k] = i;
        len[k] = j - i;
        k++;
        i = j + 1;
    }
    return k;
}

static int num_of(const uint8_t *s, size_t n)
{
    int v = 0;

    for (size_t i = 0; i < n && dg(s[i]); i++)
        v = v * 10 + (s[i] - '0');
    return v;
}

static int say_date_field(nb *b, int kind, const uint8_t *s, const size_t from[], const size_t len[], int nf)
{
    /* kind: positions of day, month, year in the given order; -1 for none */
    int pos_d = -1, pos_m = -1, pos_y = -1, rc;
    int day = 0, month = 0;
    const uint8_t *y = NULL;
    size_t yn = 0;

    switch (kind) {
    case CLARUS_SA_DATE_MDY: pos_m = 0; pos_d = 1; pos_y = 2; break;
    case CLARUS_SA_DATE_DMY: pos_d = 0; pos_m = 1; pos_y = 2; break;
    case CLARUS_SA_DATE_YMD: pos_y = 0; pos_m = 1; pos_d = 2; break;
    case CLARUS_SA_DATE_YDM: pos_y = 0; pos_d = 1; pos_m = 2; break;
    case CLARUS_SA_DATE_MY: pos_m = 0; pos_y = 1; break;
    case CLARUS_SA_DATE_YM: pos_y = 0; pos_m = 1; break;
    case CLARUS_SA_DATE_MD: pos_m = 0; pos_d = 1; break;
    case CLARUS_SA_DATE_DM: pos_d = 0; pos_m = 1; break;
    case CLARUS_SA_DATE_D: pos_d = 0; break;
    case CLARUS_SA_DATE_M: pos_m = 0; break;
    case CLARUS_SA_DATE_Y: pos_y = 0; break;
    default: return 0;
    }
    if ((pos_d >= nf) || (pos_m >= nf) || (pos_y >= nf))
        return 0;
    if (pos_d >= 0) {
        day = num_of(s + from[pos_d], len[pos_d]);
        if (day < 1 || day > 31)
            return 0;
    }
    if (pos_m >= 0) {
        month = num_of(s + from[pos_m], len[pos_m]);
        if (month < 1 || month > 12)
            return 0;
    }
    if (pos_y >= 0) {
        y = s + from[pos_y];
        yn = len[pos_y];
    }
    if (pos_d >= 0) {
        char dd[4];

        snprintf(dd, sizeof dd, "%d", day);
        if ((rc = ordinal(b, (const uint8_t *)dd, strlen(dd), "er")) != 0)
            return rc;
    }
    if (pos_m >= 0 && (rc = month_name(b, month)) != 0)
        return rc;
    if (pos_y >= 0)
        return say_number(b, y, yn, false, b->fe != NULL && clarus_front_state(b->fe)->number_mode == 1);
    return 0;
}

/* de_say_as with its word builder on the scratch stack (base/scratch.h), *b made ready. */
static int say_as_with(clarus_front *fe, int kind, const uint8_t *txt, size_t n, nb *b)
{
    uint8_t d[48];
    size_t from[4], len[4], dn;
    int rc = 0, nf;

    switch (kind) {
    case CLARUS_SA_ORD:
        dn = only_digits(txt, n, d, sizeof d);
        if (dn == 0 || dn > 12 || (dn > 1 && d[0] == '0'))
            return CLARUS_E_NOSYS;
        return ordinal(b, d, dn, "en");
    case CLARUS_SA_CARD: {
        num r;
        size_t p = scan_plain(txt, n, 0, &r, false);

        if (p != n || r.wn == 0)
            return CLARUS_E_NOSYS;
        if (r.mark != 0 || (r.wn > 1 && r.whole[0] == '0')) {
            if ((rc = digits_singly(b, r.whole, r.wn, false)) != 0)
                return rc;
            if (r.mark != 0) {
                if ((rc = say_key(b, "komma")) != 0)
                    return rc;
                return digits_singly(b, r.frac, r.fn, false);
            }
            return 0;
        }
        return say_number(b, r.whole, r.wn, false, false);
    }
    case CLARUS_SA_TELPUNC:
        for (size_t i = 0; i < n && rc == 0; i++) {
            if (dg(txt[i]))
                rc = de_say_digit(fe, txt[i]) < 0 ? CLARUS_E_INTERNAL : 0;
            else
                rc = de_say_mark(fe, txt[i]) < 0 ? CLARUS_E_INTERNAL : 0;
        }
        return rc;
    case CLARUS_SA_TEL: {
        size_t i = 0;

        for (size_t k = 0; k < n; k++)
            if (txt[k] == '(' || txt[k] == ')')
                return 0;
        while (i < n && (dg(txt[i]) || txt[i] == '+'))
            i++;
        if (i < n && (txt[i] == ' ' || txt[i] == '-')) {
            size_t j = i + 1;

            dn = only_digits(txt, i, d, sizeof d);
            if (dn == 3 && d[0] == '0') {
                if ((rc = say_key(b, "c0")) != 0)
                    return rc;
                below100(b, (d[1] - '0') * 10 + (d[2] - '0'), false);
                if ((rc = flush(b)) != 0)
                    return rc;
            } else if ((rc = digits_singly(b, d, dn, false)) != 0) {
                return rc;
            }
            if ((rc = clarus_front_emit_break(fe, CLARUS_BK_COMMA, CLARUS_MS_MODEL, ",")) < 0)
                return rc;
            dn = only_digits(txt + j, n - j, d, sizeof d);
            return digits_singly(b, d, dn, false);
        }
        dn = only_digits(txt, n, d, sizeof d);
        return digits_singly(b, d, dn, false);
    }
    case CLARUS_SA_CUR: {
        int sign = 0;
        size_t i = 0;
        num r;
        const char *code = NULL;

        while (i < n && !dg(txt[i])) {
            if (sign_code(txt[i]) != NULL) {
                sign = txt[i];
                code = sign_code(txt[i]);
            }
            i++;
        }
        if (sign == 0 || i >= n) {
            size_t p = scan_plain(txt, n, i, &r, false);

            if (p == 0 || r.wn == 0)
                return CLARUS_E_NOSYS;
            return say_plain(b, &r, false, false) == 0 ? 0 : CLARUS_E_INTERNAL;
        }
        if (scan_plain(txt, n, i, &r, false) == 0)
            return CLARUS_E_NOSYS;
        return say_money(b, r.whole, r.wn, r.frac, r.fn, sign, code);
    }
    case CLARUS_SA_BOOL:
        if (n == 4 && strncmp((const char *)txt, "true", 4) == 0)
            return say_gram(b, "ja");
        if (n == 5 && strncmp((const char *)txt, "false", 5) == 0)
            return say_gram(b, "nein");
        return CLARUS_E_NOSYS;
    case CLARUS_SA_TIME: {
        size_t f[3], l[3];
        int k = fields(txt, n, ":", f, l, 3), h, m;

        if (k < 2 || l[0] < 1 || l[0] > 2 || l[1] != 2)
            return CLARUS_E_NOSYS;
        h = num_of(txt + f[0], l[0]);
        m = num_of(txt + f[1], l[1]);
        if (h > 24 || m > 59)
            return CLARUS_E_NOSYS;
        if ((rc = say_time(b, txt, f[0], f[0] + l[0], f[1])) != 0)
            return rc;
        if (k == 3 && l[2] > 0) {
            if ((rc = say_key(b, "s:doppelpunkt")) != 0)
                return rc;
            return say_number(b, txt + f[2], l[2], false, false);
        }
        return 0;
    }
    default:
        nf = fields(txt, n, "/.-", from, len, 4);
        if (nf < 1)
            return CLARUS_E_NOSYS;
        rc = say_date_field(b, kind, txt, from, len, nf);
        return rc == 0 ? 0 : CLARUS_E_NOSYS;
    }
}

int de_say_as(clarus_front *fe, int kind, const uint8_t *txt, size_t n)
{
    size_t mark;
    nb *b;
    int rc;

    if (n == 0 || n > 64)
        return CLARUS_E_NOSYS;
    mark = clarus_scratch_mark();
    b = CLARUS_SCRATCH_NEW(nb, 1);
    if (b == NULL) {
        rc = CLARUS_E_NOMEM;
    } else {
        memset(b, 0, sizeof *b);
        b->L = clarus_front_data(fe);
        b->fe = fe;
        rc = say_as_with(fe, kind, txt, n, b);
    }
    clarus_scratch_release(mark);
    return rc;
}
