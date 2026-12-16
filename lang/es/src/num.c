/*
 * lang/es/src/num.c -- Spanish number and formatted-token expansion: cardinals, grouping separators,
 * decimals, currency/signs, percentages, ordinals, times, and dates.
 *
 * Number vocabulary comes from table/num, ord, months, numsign, and sym (from Unicode CLDR),
 * assembled according to Spanish grammar (RAE/ASALE, Nueva gramática, ch. 21; Ortografía):
 *   - three-digit groups; `mil` without `un mil`; plural millions followed by `de` before a noun;
 *   - feminine hours with minutes after `y`; fractions `un medio`, `un cuarto`, `tres cuartos`;
 *   - `un`/`una` agreement with following noun gender inferred by suffix;
 *   - dialect-specific thousands vs. decimal separators (period in Castile, comma in Latin America)
 *     when followed by three digits; hyphen between numbers spoken as `guion`.
 */
#include <string.h>

#include "es.h"
#include "lang/langdata.h"
#include "pack/schema.h"
#include "text/dict.h"

enum { SKIP_ALL = (1u << CLARUS_DICT_MAIN) | (1u << CLARUS_DICT_ROOT) | (1u << CLARUS_DICT_ABBV), MAXDIG = 40 };

static const clarus_pk_table *table_of(const clarus_langdata *d, const char *section, size_t *size)
{
    const clarus_pk_dirent *ent = d != NULL ? clarus_pack_find(&d->pack, section) : NULL;

    if (ent == NULL || ent->size < sizeof(clarus_pk_table))
        return NULL;
    *size = ent->size;
    return (const clarus_pk_table *)clarus_pack_data(&d->pack, ent);
}

int es_num_ready(const clarus_langdata *d)
{
    size_t size;

    return table_of(d, "table/num", &size) != NULL && table_of(d, "table/ord", &size) != NULL &&
                   table_of(d, "table/months", &size) != NULL && table_of(d, "table/numsign", &size) != NULL &&
                   table_of(d, "table/sym", &size) != NULL ? 0 : CLARUS_E_DATA;
}

/* the words of a row of a table, column col, for the number n; NULL if there is none */
static const uint8_t *cell(const clarus_langdata *d, const char *section, unsigned n, uint32_t col, size_t *len)
{
    size_t size;
    const clarus_pk_table *t = table_of(d, section, &size);
    char key[16];
    int row, k = 0;
    unsigned v = n;
    char rev[16];

    if (t == NULL)
        return NULL;
    do {
        rev[k++] = (char)('0' + v % 10);
        v /= 10;
    } while (v != 0 && k < 15);
    for (int i = 0; i < k; i++)
        key[i] = rev[k - 1 - i];
    row = clarus_pk_table_find(t, size, key, (size_t)k);
    return row < 0 ? NULL : clarus_pk_table_cell(t, size, (uint32_t)row, col, len);
}

/* a word of table/numsign (a mark of a number, the part of the day) or table/sym (a sign), by its key;
   col 1 is the form for one, 2 the form for other (table/sym has one form) */
static const uint8_t *sign_word(const clarus_langdata *d, const char *section, const char *key, uint32_t col, size_t *len)
{
    size_t size;
    const clarus_pk_table *t = table_of(d, section, &size);
    int row;

    if (t == NULL || (row = clarus_pk_table_find(t, size, key, strlen(key))) < 0)
        return NULL;
    return clarus_pk_table_cell(t, size, (uint32_t)row, col, len);
}

/* the number word of one digit, in the form that stands alone */
const uint8_t *es_digit_word(const clarus_langdata *d, unsigned digit, size_t *len)
{
    return cell(d, "table/num", digit, 1, len);
}

/* ---- the gender of the next word, by its ending -------------------------------------------------- */

enum { G_ALONE = 0, G_MASC = 1, G_FEM = 2 };

static bool ends_with(const uint8_t *w, size_t n, const char *suf)
{
    size_t k = strlen(suf);

    return n >= k && memcmp(w + n - k, suf, k) == 0;
}

/* the gender a following word is taken to have, by the endings the grammar gives (NGLE ch. 2): a word
   ending in -a (not -ma), -as (not -mas), -ción, -sión, -xión, -dad, -tad, -tud, -umbre or their plurals is
   feminine, any other masculine */
static int gender_of(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    uint8_t w[48];
    size_t m = 0;

    for (size_t i = 0; i < n && m < sizeof w; i++)
        w[m++] = es_lower(d, s[i]);
    if ((ends_with(w, m, "a") && !ends_with(w, m, "ma")) || (ends_with(w, m, "as") && !ends_with(w, m, "mas")) ||
        ends_with(w, m, "ci\xf3n") || ends_with(w, m, "si\xf3n") || ends_with(w, m, "xi\xf3n") ||
        ends_with(w, m, "xiones") || ends_with(w, m, "dad") || ends_with(w, m, "tad") || ends_with(w, m, "tud") ||
        ends_with(w, m, "umbre") || ends_with(w, m, "ciones") || ends_with(w, m, "siones") ||
        ends_with(w, m, "dades") || ends_with(w, m, "tades") || ends_with(w, m, "tudes"))
        return G_FEM;
    return G_MASC;
}

/* the gender of the noun that follows the token being read (and the `ahead` tokens a reading of
   several took with it): none if the next token is not a word */
static int next_gender(clarus_front *fe, int ahead)
{
    clarus_tok nt;
    const clarus_langdata *d = clarus_front_data(fe);
    uint32_t i = 0;

    if (clarus_front_peek(fe, ahead + 1, &nt) != 1)
        return G_ALONE;
    while (i < nt.len && !es_is_letter(d, nt.s[i]) && !es_is_digit(d, nt.s[i]) && nt.s[i] != 0xBF && nt.s[i] != 0xA1 &&
           nt.s[i] != '"' && nt.s[i] != '(')
        i++;
    if (i >= nt.len || !es_is_letter(d, nt.s[i]))
        return G_ALONE;
    {
        uint32_t j = i;

        size_t fs;
        const clarus_pk_table *ft = table_of(d, "table/func", &fs);
        uint8_t low[48];

        while (j < nt.len && es_is_letter(d, nt.s[j]))
            j++;
        /* a unit the abbreviation dictionary expands has the gender of the noun it expands to */
        {
            size_t ul = 0;
            const uint8_t *un = es_abbr_unit(fe, nt.s + i, j - i, &ul);

            if (un != NULL)
                return gender_of(d, un, ul);
        }
        /* a word of a closed class (a preposition, a conjunction, a verb of the copulas ...) is no noun */
        if (ft != NULL && j - i < sizeof low) {
            for (uint32_t k = i; k < j; k++)
                low[k - i] = es_lower(d, nt.s[k]);
            if (clarus_pk_table_find(ft, fs, low, j - i) >= 0)
                return G_ALONE;
        }
        return gender_of(d, nt.s + i, j - i);
    }
}

/* ---- saying a number ---------------------------------------------------------------------------- */

typedef struct say {
    clarus_buf b;
} say;

static int add(say *s, const uint8_t *w, size_t n)
{
    if (s->b.len != 0 && clarus_buf_putc(&s->b, ' ') != 0)
        return CLARUS_E_NOMEM;
    return clarus_buf_append(&s->b, w, n) == 0 ? 0 : CLARUS_E_NOMEM;
}

static int add_cstr(say *s, const char *w)
{
    return add(s, (const uint8_t *)w, strlen(w));
}

/* the word a table gives a mark (sign_word) */
static int add_sign(say *s, const clarus_langdata *d, const char *section, const char *key, uint32_t col)
{
    size_t len = 0;
    const uint8_t *w = sign_word(d, section, key, col, &len);

    return w == NULL || len == 0 ? CLARUS_E_DATA : add(s, w, len);
}

/* a number below a thousand, in the form `col` of the table (1 alone, 2 masculine, 3 feminine) */
static int say_below_1000(const clarus_langdata *d, say *s, unsigned n, uint32_t col)
{
    size_t len = 0;
    const uint8_t *w = cell(d, "table/num", n, col, &len);

    return w == NULL ? CLARUS_E_DATA : add(s, w, len);
}

/* n up to 999,999,999,999; `col` is the form of the last group */
static int say_number(const clarus_langdata *d, say *s, unsigned long long n, uint32_t col)
{
    unsigned long long millions = clarus_udiv64(n, 1000000ull), rest = clarus_umod64(n, 1000000ull);
    unsigned thousands = (unsigned)clarus_udiv64(rest, 1000), units = (unsigned)clarus_umod64(rest, 1000);
    int rc;

    if (n == 0)
        return say_below_1000(d, s, 0, 1);
    if (millions != 0) {
        if (millions == 1) {
            rc = add_cstr(s, "un");
            if (rc == 0)
                rc = add_cstr(s, "mill\xf3n");
        } else {
            rc = say_number(d, s, millions, 2);
            if (rc == 0)
                rc = add_cstr(s, "millones");
        }
        if (rc != 0)
            return rc;
    }
    if (thousands != 0) {
        if (thousands != 1 && (rc = say_below_1000(d, s, thousands, 2)) != 0)
            return rc;
        if ((rc = add_cstr(s, "mil")) != 0)
            return rc;
    }
    if (units != 0)
        return say_below_1000(d, s, units, col);
    return 0;
}

static int say_digits(const clarus_langdata *d, say *s, const char *dig, size_t n, uint32_t one_col)
{
    for (size_t i = 0; i < n; i++) {
        int rc = say_below_1000(d, s, (unsigned)(dig[i] - '0'), dig[i] == '1' ? one_col : 1);

        if (rc != 0)
            return rc;
    }
    return 0;
}

static unsigned long long value_of(const char *dig, size_t n)
{
    unsigned long long v = 0;

    for (size_t i = 0; i < n; i++)
        v = v * 10 + (unsigned)(dig[i] - '0');
    return v;
}

/* a whole number written as digits: read as a number up to twelve digits, digit by digit when it
   begins with a nought or has more */
static int say_whole(const clarus_langdata *d, say *s, const char *dig, size_t n, uint32_t col)
{
    if (n > 12)
        return say_digits(d, s, dig, n, 2);
    if (n > 1 && dig[0] == '0')
        return say_digits(d, s, dig, n, 1);
    return say_number(d, s, value_of(dig, n), col);
}

/* an ordinal of 1 to 999 (masculine, feminine, or masculine before a noun) */
static int say_ordinal(const clarus_langdata *d, say *s, unsigned n, uint32_t col)
{
    unsigned h = n / 100 * 100, r = n % 100;
    size_t len;
    const uint8_t *w;
    int rc;

    if (h != 0) {
        if ((w = cell(d, "table/ord", h, col == 3 ? 1 : col, &len)) == NULL || (rc = add(s, w, len)) != 0)
            return w == NULL ? CLARUS_E_DATA : rc;
    }
    if (r == 0)
        return 0;
    if (r <= 30 || r % 10 == 0) {
        w = cell(d, "table/ord", r, col, &len);
        return w == NULL ? CLARUS_E_DATA : add(s, w, len);
    }
    if ((w = cell(d, "table/ord", r / 10 * 10, col == 3 ? 1 : col, &len)) == NULL || (rc = add(s, w, len)) != 0)
        return w == NULL ? CLARUS_E_DATA : rc;
    w = cell(d, "table/ord", r % 10, col, &len);
    return w == NULL ? CLARUS_E_DATA : add(s, w, len);
}

/* ---- the text of a reading: the token and what may follow it, joined by single spaces ----------- */

enum { NV_MAX = 200, NV_TOK = 6 };

typedef struct nview {
    uint8_t  b[NV_MAX];
    uint32_t n;
    uint32_t end[NV_TOK];           /* where each token's core ends in b */
    unsigned ntok;
} nview;

static bool isdig(const clarus_langdata *d, uint8_t c) { return es_is_digit(d, c); }

/* a token that may continue a number: it begins with a digit, or it is one of the small words a number
   takes (a sign, a percent sign, a currency sign, the hour or the half of the day) */
static bool continues_number(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    static const char *const WORDS[] = { "%", "\x80", "$", "\xa3", "\xa5", "\xa2", "-", "\x96", "h", "AM", "PM", "am", "pm",
                                         "\xba", "\xaa", "\xb0", "+", "=", "\xd7", "\xf7", "<", ">" };

    if (n == 0)
        return false;
    if (isdig(d, s[0]))
        return true;
    if (s[0] == 0xB0 && n <= 2)                 /* the degree sign, and the letter of a scale after it */
        return true;
    for (size_t i = 0; i < sizeof WORDS / sizeof WORDS[0]; i++)
        if (strlen(WORDS[i]) == n && memcmp(WORDS[i], s, n) == 0)
            return true;
    return false;
}

static void view_build(clarus_front *fe, const uint8_t *s, size_t n, bool more, nview *v)
{
    const clarus_langdata *d = clarus_front_data(fe);

    memset(v, 0, sizeof *v);
    if (n > 80)
        n = 80;
    memcpy(v->b, s, n);
    v->n = (uint32_t)n;
    v->end[0] = v->n;
    v->ntok = 1;
    for (int k = 1; more && k < NV_TOK; k++) {
        clarus_tok t;
        uint32_t lead, cend;

        if (clarus_front_peek(fe, k, &t) != 1)
            break;
        es_core(t.s, t.len, &lead, &cend);
        if (lead != 0 || cend == 0 || !continues_number(d, t.s, cend) || v->n + 1 + cend > NV_MAX)
            break;
        v->b[v->n++] = ' ';
        memcpy(v->b + v->n, t.s, cend);
        v->n += cend;
        v->end[v->ntok++] = v->n;
        if (cend < t.len)
            break;                  /* marks stand after it: nothing may come after */
    }
}

static size_t drun(const clarus_langdata *d, const nview *v, size_t p)
{
    size_t k = 0;

    while (p + k < v->n && isdig(d, v->b[p + k]))
        k++;
    return k;
}

static unsigned long long vof(const uint8_t *s, size_t n)
{
    unsigned long long x = 0;

    for (size_t i = 0; i < n; i++)
        x = x * 10 + (unsigned)(s[i] - '0');
    return x;
}

/* ---- a number as written ------------------------------------------------------------------------- */

typedef struct num {
    int      sign;                  /* 0, '-' or '+' */
    char     whole[MAXDIG];
    size_t   nwhole;
    char     frac[MAXDIG];
    size_t   nfrac;
    char     mark;                  /* the decimal mark that was written, or 0 */
    bool     bydigit;               /* said digit by digit: groups of three that are a telephone number */
    unsigned groups;                /* thousands groups taken in */
    int      sepkind;               /* the mark that grouped: '.', ',' or ' ' */
    size_t   wend;                  /* where the whole part ends in the view */
} num;

/* exactly three digits at q, and no digit after them */
static bool three(const clarus_langdata *d, const nview *v, size_t q)
{
    return drun(d, v, q) == 3;
}

/* the number written at p: digits, grouped in threes by the dialect's mark (a full stop in Castile, a comma
   in Latin America, and in Castile a space), a decimal mark and a fraction. Returns where it ends, or 0. */
static size_t parse_num(const clarus_langdata *d, es_dialect dia, const nview *v, size_t p, num *t, bool signok)
{
    const uint8_t thousands = dia == ES_LATAM ? ',' : '.';
    size_t k, q = p;
    bool all3 = true;

    memset(t, 0, sizeof *t);
    if (signok && q + 1 < v->n && (v->b[q] == '-' || v->b[q] == '+') && isdig(d, v->b[q + 1]))
        t->sign = v->b[q++];
    k = drun(d, v, q);
    if (k == 0 || k >= MAXDIG)
        return 0;
    memcpy(t->whole, v->b + q, k);
    t->nwhole = k;
    all3 = k == 3;
    q += k;
    for (;;) {
        uint8_t c = q < v->n ? v->b[q] : 0;
        int kind = c == thousands ? (int)c : (c == ' ' && dia == ES_CASTILIAN && ES_CONV(ES_CV_G1)) ? ' ' : 0;

        if (kind == 0 || !three(d, v, q + 1) || t->nwhole + 3 >= MAXDIG || t->whole[0] == '0')
            break;
        /* a group after a space that is followed by a mark and a digit is a number of its own: 315.5 */
        if (kind == ' ' && q + 5 < v->n && (v->b[q + 4] == '.' || v->b[q + 4] == ',') && isdig(d, v->b[q + 5]))
            break;
        if (t->sepkind != 0 && t->sepkind != kind)
            break;
        t->sepkind = kind;
        memcpy(t->whole + t->nwhole, v->b + q + 1, 3);
        t->nwhole += 3;
        t->groups++;
        q += 4;
    }
    if (ES_CONV(ES_CV_G4) && t->sepkind == ' ' && t->groups >= 2 && all3)
        t->bydigit = true;          /* three space-separated groups of three digits: telephone format */
    t->wend = q;
    if (q + 1 < v->n && (v->b[q] == '.' || v->b[q] == ',') && isdig(d, v->b[q + 1])) {
        uint8_t mark = v->b[q];

        k = drun(d, v, q + 1);
        if (k >= MAXDIG)
            return 0;
        memcpy(t->frac, v->b + q + 1, k);
        t->nfrac = k;
        t->mark = (char)mark;
        q += 1 + k;
        /* after a full stop the fraction is itself a number, which may be grouped: 4.237 */
        while (mark == '.' && dia == ES_CASTILIAN && q + 1 < v->n && v->b[q] == '.' && three(d, v, q + 1) &&
               t->nfrac + 3 < MAXDIG && t->frac[0] != '0') {
            memcpy(t->frac + t->nfrac, v->b + q + 1, 3);
            t->nfrac += 3;
            q += 4;
        }
    }
    return q;
}

/* ---- saying what was read ------------------------------------------------------------------------ */

static int emit_say(clarus_front *fe, say *s)
{
    const uint8_t *p = s->b.p;
    size_t n = s->b.len, a = 0, run = 0;
    int rc = 0;

    while (rc >= 0 && a <= n) {
        size_t b = a;

        while (b < n && p[b] != ' ')
            b++;
        /* emit `uno`/`un`/`una` as a numeral word rather than an unaccented closed-class article */
        if ((b - a == 3 && memcmp(p + a, "uno", 3) == 0) || (b - a == 2 && memcmp(p + a, "un", 2) == 0) ||
            (b - a == 3 && memcmp(p + a, "una", 3) == 0)) {
            if (a > run && (rc = clarus_front_emit_text(fe, p + run, a - 1 - run, SKIP_ALL)) < 0)
                break;
            {
                uint8_t *low = clarus_arena_alloc(clarus_front_arena(fe), b - a, 1);

                if (low == NULL) {
                    rc = CLARUS_E_NOMEM;
                    break;
                }
                memcpy(low, p + a, b - a);
                rc = clarus_front_emit_word(fe, low, b - a, CLARUS_EW_LETTER);
            }
            run = b + 1;
        }
        a = b + 1;
    }
    if (rc >= 0 && run < n)
        rc = clarus_front_emit_text(fe, p + run, n - run, SKIP_ALL);
    clarus_buf_free(&s->b);
    return rc < 0 ? rc : 0;
}

/* the fraction of a number written with a decimal mark */
static int say_fraction(const clarus_langdata *d, say *s, const num *t)
{
    int rc;

    if (t->mark == ',' || t->nfrac > 12) {
        /* after a comma, up to three digits without a leading zero form a number; otherwise read digit by digit */
        if (t->frac[0] == '0' || t->nfrac > 3)
            return say_digits(d, s, t->frac, t->nfrac, 1);
        return say_number(d, s, vof((const uint8_t *)t->frac, t->nfrac), 1);
    }
    {
        size_t z = 0;

        while (z + 1 < t->nfrac && t->frac[z] == '0') {         /* after a full stop the noughts are said, then the number */
            if ((rc = say_below_1000(d, s, 0, 1)) != 0)
                return rc;
            z++;
        }
        return say_number(d, s, vof((const uint8_t *)t->frac + z, t->nfrac - z), 1);
    }
}

/* the whole part and the fraction as the dialect says them; col is the form of the last word of the
   whole part when nothing follows it */
static int say_num(const clarus_langdata *d, say *s, const num *t, uint32_t col)
{
    int rc;

    /* the sign: a minus by the spell-out rules (numsign), a plus by the name of the sign (sym) */
    if (t->sign != 0 && (rc = t->sign == '-' ? add_sign(s, d, "table/numsign", "-", 1) : add_sign(s, d, "table/sym", "+", 1)) != 0)
        return rc;
    if (t->nfrac != 0) {
        if (t->bydigit)
            rc = say_digits(d, s, t->whole, t->nwhole, 1);
        else
            rc = say_whole(d, s, t->whole, t->nwhole, 1);
        if (rc != 0 || (rc = add_sign(s, d, "table/numsign", t->mark == ',' ? "," : ".", 1)) != 0)
            return rc;
        return say_fraction(d, s, t);
    }
    if (t->bydigit)
        return say_digits(d, s, t->whole, t->nwhole, 1);
    return say_whole(d, s, t->whole, t->nwhole, col);
}

/* the plural of a noun of the currency's name by the rules of the orthography (a word ending in a
   vowel takes s, in a consonant es), word by word */
static int add_plural(say *s, const uint8_t *w, size_t n)
{
    size_t a = 0;

    while (a < n) {
        size_t b = a;
        uint8_t last;
        int rc;

        while (b < n && w[b] != ' ')
            b++;
        last = w[b - 1];
        if ((rc = add(s, w + a, b - a)) != 0)
            return rc;
        if (last == 'a' || last == 'e' || last == 'o' || last == 'i' || last == 'u')
            rc = clarus_buf_putc(&s->b, 's') == 0 ? 0 : CLARUS_E_NOMEM;
        else if (last == 0xE1 || last == 0xE9 || last == 0xED || last == 0xF3 || last == 0xFA)
            rc = clarus_buf_putc(&s->b, 's') == 0 ? 0 : CLARUS_E_NOMEM;
        else
            rc = clarus_buf_append(&s->b, "es", 2) == 0 ? 0 : CLARUS_E_NOMEM;
        if (rc != 0)
            return rc;
        a = b + 1;
    }
    return 0;
}

/* ---- what may stand after a number --------------------------------------------------------------- */

static bool is_cur(uint8_t c)
{
    return c == 0x80 || c == '$' || c == 0xA3 || c == 0xA5 || c == 0xA2;
}

/* the name of a currency sign, singular, from the table of symbols (text-sym.tsv) */
static const uint8_t *cur_name(const clarus_langdata *d, uint8_t c, size_t *len)
{
    size_t size;
    const clarus_pk_table *t = table_of(d, "table/sym", &size);
    int row;

    if (t == NULL || (row = clarus_pk_table_find(t, size, &c, 1)) < 0)
        return NULL;
    return clarus_pk_table_cell(t, size, (uint32_t)row, 1, len);
}

/* the minor unit of a currency, by the orthography's names (table/cur) */
static const uint8_t *cur_minor(const clarus_langdata *d, uint8_t c, size_t *len)
{
    size_t size;
    const clarus_pk_table *t = table_of(d, "table/cur", &size);
    int row;

    if (t == NULL || (row = clarus_pk_table_find(t, size, &c, 1)) < 0)
        return NULL;
    return clarus_pk_table_cell(t, size, (uint32_t)row, 1, len);
}

static int say_currency(const clarus_langdata *d, say *s, uint8_t sign, bool plural)
{
    size_t n = 0;
    const uint8_t *w = cur_name(d, sign, &n);

    if (w == NULL || n == 0)
        return CLARUS_E_DATA;
    return plural ? add_plural(s, w, n) : add(s, w, n);
}

static bool is_one(const num *t)
{
    return t->nwhole == 1 && t->whole[0] == '1' && t->nfrac == 0;
}

static bool whole_is_one(const num *t)
{
    return t->nwhole == 1 && t->whole[0] == '1';
}

/* is the number a whole count of millions (a million, two millions ...) */
static bool is_millions(const num *t)
{
    if (t->nwhole < 7 || t->nfrac != 0 || t->bydigit)
        return false;
    for (size_t i = t->nwhole - 6; i < t->nwhole; i++)
        if (t->whole[i] != '0')
            return false;
    return true;
}

/* an amount of money: the whole part, and the minor unit when a comma and two digits give one */
static int say_money(const clarus_langdata *d, say *s, const num *t, uint8_t sign)
{
    size_t mn = 0;
    const uint8_t *minor = cur_minor(d, sign, &mn);
    int rc;

    if (t->mark == ',' && t->nfrac == 2 && minor != NULL && mn != 0 && !t->bydigit) {
        unsigned cents = (unsigned)vof((const uint8_t *)t->frac, 2);
        bool zero_whole = t->nwhole == 1 && t->whole[0] == '0';

        if (!zero_whole || cents == 0) {
            if ((rc = say_whole(d, s, t->whole, t->nwhole, 2)) != 0 ||
                (rc = say_currency(d, s, sign, !whole_is_one(t))) != 0)
                return rc;
        }
        if (cents != 0) {
            if (!zero_whole && (rc = add_cstr(s, "y")) != 0)
                return rc;
            if ((rc = say_number(d, s, cents, 2)) != 0)
                return rc;
            return cents == 1 ? add(s, minor, mn) : add_plural(s, minor, mn);
        }
        return 0;
    }
    if (t->nfrac != 0) {
        num w = *t;

        if ((rc = say_num(d, s, &w, 1)) != 0)
            return rc;
        return say_currency(d, s, sign, true);
    }
    if ((rc = say_num(d, s, t, 2)) != 0)
        return rc;
    if (is_millions(t) && (rc = add_cstr(s, "de")) != 0)
        return rc;
    return say_currency(d, s, sign, !is_one(t));
}

/* ---- the days of a month, the validity of a date ------------------------------------------------- */

static bool leap(unsigned y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }

static unsigned days_in(unsigned m, unsigned y)
{
    static const unsigned D[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };

    return m == 2 && leap(y) ? 29u : D[m - 1];
}

static int say_month(const clarus_langdata *d, say *s, unsigned mm)
{
    size_t len, size;
    const clarus_pk_table *tb = table_of(d, "table/months", &size);
    uint8_t key[2];
    int row;
    const uint8_t *w;

    if (tb == NULL)
        return CLARUS_E_DATA;
    key[0] = (uint8_t)('0' + mm / 10 % 10);
    key[1] = (uint8_t)('0' + mm % 10);
    row = mm < 10 ? clarus_pk_table_find(tb, size, key + 1, 1) : clarus_pk_table_find(tb, size, key, 2);
    w = row < 0 ? NULL : clarus_pk_table_cell(tb, size, (uint32_t)row, 1, &len);
    return w == NULL ? CLARUS_E_DATA : add(s, w, len);
}

static int say_year_of(const clarus_langdata *d, say *s, unsigned year)
{
    return say_number(d, s, year, 1);
}

/* ---- the readers --------------------------------------------------------------------------------- */

typedef struct rctx {
    clarus_front          *fe;
    const clarus_langdata *d;
    es_dialect          dia;
    nview               v;
    say                 s;
    unsigned            last_tok;   /* the token the reading ends in */
} rctx;

static bool is_word_prev(clarus_front *fe, const char *w)
{
    const uint8_t *p;
    size_t n;

    return clarus_front_prev_word(fe, &p, &n) == 0 && p != NULL && strlen(w) == n && memcmp(p, w, n) == 0;
}

/* the token a position of the view falls in the end of, or -1 if it is not the end of a token */
static int tok_end_at(const nview *v, size_t p)
{
    for (unsigned k = 0; k < v->ntok; k++)
        if (v->end[k] == p)
            return (int)k;
    return -1;
}

/* H:MM, H:MM:SS and (Castile) H.MM and HhMM, at p. On a match, writes the hour, minutes and seconds
   and answers the end. */
static size_t parse_time(const clarus_langdata *d, es_dialect dia, const nview *v, size_t p, unsigned *h, unsigned *m,
                         int *sec)
{
    size_t k = drun(d, v, p), q;
    uint8_t sep;

    if (k < 1 || k > 2 || p + k >= v->n)
        return 0;
    sep = v->b[p + k];
    if (sep != ':' && !(ES_CONV(ES_CV_G2) && dia == ES_CASTILIAN && (sep == '.' || sep == 'h')))
        return 0;
    if (drun(d, v, p + k + 1) != 2)
        return 0;
    *h = (unsigned)vof(v->b + p, k);
    *m = (unsigned)vof(v->b + p + k + 1, 2);
    q = p + k + 3;
    *sec = -1;
    if ((sep == ':' || sep == '.') && q < v->n && v->b[q] == sep && drun(d, v, q + 1) == 2) {
        *sec = (int)vof(v->b + q + 1, 2);
        q += 3;
    }
    if (*h > 24 || *m > 59 || *sec > 59 || (*h == 24 && (*m != 0 || *sec > 0) && sep != ':'))
        return 0;
    if (q < v->n && (isdig(d, v->b[q]) || ((v->b[q] == '.' || v->b[q] == ',') && q + 1 < v->n && isdig(d, v->b[q + 1]))))
        return 0;
    return q;
}

static int say_time(rctx *c, unsigned h, unsigned m, int sec, size_t *used)
{
    const clarus_langdata *d = c->d;
    say *s = &c->s;
    int rc;
    size_t q = *used;

    if (!is_word_prev(c->fe, "las") && !is_word_prev(c->fe, "la") && (rc = add_cstr(s, h == 1 ? "la" : "las")) != 0)
        return rc;
    if ((rc = say_below_1000(d, s, h, 3)) != 0)
        return rc;
    if (m == 1) {
        if ((rc = add_cstr(s, "y")) != 0 || (rc = add_cstr(s, "un")) != 0 || (rc = add_cstr(s, "minuto")) != 0)
            return rc;
    } else if (m != 0 && ((rc = add_cstr(s, "y")) != 0 || (rc = say_below_1000(d, s, m, 3)) != 0)) {
        return rc;
    }
    if (sec > 0 && ((rc = add_cstr(s, "y")) != 0 || (rc = say_below_1000(d, s, (unsigned)sec, 2)) != 0 ||
                    (rc = add_cstr(s, sec == 1 ? "segundo" : "segundos")) != 0))
        return rc;
    /* a half of the day in the next token, or tight: AM or PM */
    if (q + 3 <= c->v.n && c->v.b[q] == ' ') {
        const uint8_t *w = c->v.b + q + 1;
        bool am = (w[0] == 'A' && w[1] == 'M') || (w[0] == 'a' && w[1] == 'm');
        bool pm = (w[0] == 'P' && w[1] == 'M') || (w[0] == 'p' && w[1] == 'm');

        if ((am || pm) && tok_end_at(&c->v, q + 3) >= 0 && h >= 1 && h <= 12) {
            /* the part of the day the CLDR's day periods give the hour on the clock of 24 hours (numsign) */
            unsigned h24 = am ? h % 12 : h % 12 + 12;
            char key[4] = { 'h', (char)('0' + h24 / 10), (char)('0' + h24 % 10), 0 };

            if ((rc = add_sign(s, d, "table/numsign", h24 == 12 && m == 0 && sec <= 0 ? "noon" : key, 1)) != 0)
                return rc;
            *used = q + 3;
        }
    }
    return 0;
}

/* d/m/y with one separator throughout: / - or . ; a year of two or four digits, a month of 1 to 12 */
static size_t parse_date(const clarus_langdata *d, const nview *v, size_t p, unsigned *dd, unsigned *mm, size_t *yo, size_t *yn)
{
    size_t k = drun(d, v, p), i;
    uint8_t sep;

    if (k < 1 || k > 2 || p + k >= v->n)
        return 0;
    sep = v->b[p + k];
    if (sep != '/' && sep != '-' && sep != '.')
        return 0;
    *dd = (unsigned)vof(v->b + p, k);
    i = p + k + 1;
    k = drun(d, v, i);
    if (k < 1 || k > 2 || i + k >= v->n || v->b[i + k] != sep)
        return 0;
    *mm = (unsigned)vof(v->b + i, k);
    i += k + 1;
    k = drun(d, v, i);
    if ((k != 2 && k != 4) || (k == 4 && v->b[i] == '0'))
        return 0;
    *yo = i;
    *yn = k;
    if (*mm < 1 || *mm > 12)
        return 0;
    /* a thousands group after the year, or another field, is not a date */
    if (i + k < v->n && (isdig(d, v->b[i + k]) || v->b[i + k] == sep || v->b[i + k] == '-' || v->b[i + k] == '/'))
        return 0;
    return i + k;
}

/* an eight-digit string of Castile read as year, month and day */
static size_t parse_iso8(const clarus_langdata *d, es_dialect dia, const nview *v, size_t p, unsigned *y, unsigned *m,
                         unsigned *dd)
{
    if (!ES_CONV(ES_CV_G5) || dia != ES_CASTILIAN || drun(d, v, p) != 8 || (p > 0 && isdig(d, v->b[p - 1])))
        return 0;
    *y = (unsigned)vof(v->b + p, 4);
    *m = (unsigned)vof(v->b + p + 4, 2);
    *dd = (unsigned)vof(v->b + p + 6, 2);
    if (*m < 1 || *m > 12 || *dd < 1 || *dd > days_in(*m, *y))
        return 0;
    return p + 8;
}

static bool is_year4(const clarus_langdata *d, const nview *v, size_t p)
{
    return drun(d, v, p) == 4 && v->b[p] != '0';
}

/* an arithmetic or comparison sign at e, tight or between spaces, and the position after it; *name is
   the sign itself, said by its name in table/sym (the CLDR's) */
static bool operator_at(const nview *v, size_t e, size_t *after, const char **name)
{
    static const char *const OPS[] = { "+", "=", "\xd7", "\xf7", "<", ">" };
    size_t q = e;
    bool before, behind;
    uint8_t c;

    before = q < v->n && v->b[q] == ' ';
    if (before)
        q++;
    if (q >= v->n)
        return false;
    c = v->b[q];
    *name = NULL;
    for (size_t i = 0; i < sizeof OPS / sizeof OPS[0]; i++)
        if ((uint8_t)OPS[i][0] == c)
            *name = OPS[i];
    if (*name == NULL)
        return false;
    q++;
    behind = q < v->n && v->b[q] == ' ';
    if (behind)
        q++;
    if (before != behind)
        return false;                       /* a space on one side only is no sum */
    *after = q;
    return true;
}

/* The reading of one thing at p of the view: a date, a time, a sum of money, a number with what stands
   after it. Words go to c->s; the end is returned, 0 if nothing is read. `col` is the form `uno` takes when
   a noun follows (G_*) and applies to the last number of the reading. */
static size_t read_one(rctx *c, size_t p, uint32_t col, bool first)
{
    const clarus_langdata *d = c->d;
    const nview *v = &c->v;
    num t;
    size_t q;
    unsigned h, m, dd, mm, y;
    size_t yo, yn;
    int sec, rc;
    uint8_t cur = 0;

    if (p >= v->n)
        return 0;
    /* a currency sign before the amount: the amount, then the name of the currency */
    if (is_cur(v->b[p])) {
        size_t a = p + 1;

        if (a < v->n && v->b[a] == ' ' && a + 1 < v->n && isdig(d, v->b[a + 1]))
            a++;
        if (a < v->n && isdig(d, v->b[a]) && (q = parse_num(d, c->dia, v, a, &t, false)) != 0) {
            if (t.nfrac != 0 && !(t.mark == ',' && t.nfrac == 2)) {      /* a fraction that is no cents: the amount ends before it */
                t.nfrac = 0;
                t.mark = 0;
                q = t.wend;
            }
            t.bydigit = false;
            if ((rc = say_money(d, &c->s, &t, v->b[p])) != 0)
                return 0;
            return q;
        }
        return 0;
    }
    if ((q = parse_iso8(d, c->dia, v, p, &y, &mm, &dd)) != 0) {
        if (say_number(d, &c->s, dd, 1) != 0 || add_cstr(&c->s, "de") != 0 || say_month(d, &c->s, mm) != 0 ||
            add_cstr(&c->s, "del") != 0 || say_year_of(d, &c->s, y) != 0)
            return 0;
        return q;
    }
    if ((q = parse_date(d, v, p, &dd, &mm, &yo, &yn)) != 0) {
        unsigned year = (unsigned)vof(v->b + yo, yn);

        if (say_number(d, &c->s, dd, 1) != 0 || add_cstr(&c->s, "de") != 0 || say_month(d, &c->s, mm) != 0 ||
            add_cstr(&c->s, "del") != 0 || say_year_of(d, &c->s, year) != 0)
            return 0;
        return q;
    }
    if ((q = parse_time(d, c->dia, v, p, &h, &m, &sec)) != 0) {
        if (say_time(c, h, m, sec, &q) != 0)
            return 0;
        return q;
    }
    /* a telephone number: three groups of three digits joined by hyphens, said digit by digit */
    if (drun(d, v, p) == 3 && p + 11 <= v->n && v->b[p + 3] == '-' && drun(d, v, p + 4) == 3 && v->b[p + 7] == '-' &&
        drun(d, v, p + 8) == 3 && !(p + 11 < v->n && (isdig(d, v->b[p + 11]) || v->b[p + 11] == '-')) &&
        c->dia == ES_CASTILIAN && ES_CONV(ES_CV_G4)) {
        char dig[9];

        memcpy(dig, v->b + p, 3);
        memcpy(dig + 3, v->b + p + 4, 3);
        memcpy(dig + 6, v->b + p + 8, 3);
        if (say_digits(d, &c->s, dig, 9, 1) != 0)
            return 0;
        return p + 11;
    }
    if ((q = parse_num(d, c->dia, v, p, &t, first)) == 0)
        return 0;
    /* a fraction sign after the number or alone: one half, one quarter, three quarters (NGLE ch. 21) */
    if (q < v->n && (v->b[q] == 0xBD || v->b[q] == 0xBC || v->b[q] == 0xBE) && t.nfrac == 0) {
        if (say_num(d, &c->s, &t, 1) != 0 || add_cstr(&c->s, "y") != 0 ||
            add_cstr(&c->s, v->b[q] == 0xBD ? "un medio" : v->b[q] == 0xBC ? "un cuarto" : "tres cuartos") != 0)
            return 0;
        return q + 1;
    }
    /* an ordinal sign tight after a whole number of 1 to 999 */
    if (q < v->n && (v->b[q] == 0xBA || v->b[q] == 0xAA) && t.nfrac == 0 && !t.bydigit && t.nwhole <= 3 &&
        vof((const uint8_t *)t.whole, t.nwhole) != 0 && t.sign == 0) {
        unsigned val = (unsigned)vof((const uint8_t *)t.whole, t.nwhole);
        bool fem = v->b[q] == 0xAA;

        if (!fem && (val == 1 || val == 3) && col == 2)
            rc = say_ordinal(d, &c->s, val, 3);
        else
            rc = say_ordinal(d, &c->s, val, fem ? 2 : 1);
        return rc == 0 ? q + 1 : 0;
    }
    /* the marks a number takes after it */
    {
        size_t e = q;
        bool pct = false, deg = false;
        int mon = 0;

        if (e < v->n && v->b[e] == '%')
            pct = true, e++;
        else if (e + 2 <= v->n && v->b[e] == ' ' && e + 1 < v->n && v->b[e + 1] == '%' && tok_end_at(v, e + 2) >= 0)
            pct = true, e += 2;
        else if (e < v->n && v->b[e] == 0xB0)
            deg = true, e++;
        else if (e + 2 <= v->n && v->b[e] == ' ' && e + 1 < v->n && v->b[e + 1] == 0xB0)
            deg = true, e += 2;
        else if (e < v->n && is_cur(v->b[e]) && t.sign == 0 && tok_end_at(v, e + 1) >= 0)
            mon = 1, cur = v->b[e++];
        else if (e + 2 <= v->n && v->b[e] == ' ' && e + 1 < v->n && is_cur(v->b[e + 1]) && tok_end_at(v, e + 2) >= 0)
            mon = 1, cur = v->b[e + 1], e += 2;
        if (mon) {
            if (t.sign != 0 || say_money(d, &c->s, &t, cur) != 0)
                return 0;
            return e;
        }
        if (pct) {
            if (say_num(d, &c->s, &t, 1) != 0 || add_sign(&c->s, d, "table/numsign", "%", is_one(&t) ? 1 : 2) != 0)
                return 0;
            return e;
        }
        if (deg) {
            if (say_num(d, &c->s, &t, 1) != 0 || add_sign(&c->s, d, "table/numsign", "\xb0", is_one(&t) ? 1 : 2) != 0)
                return 0;
            /* a capital letter that names the scale (C, F, K) is said as a letter */
            if (e < v->n && (v->b[e] == 'C' || v->b[e] == 'F' || v->b[e] == 'K') && tok_end_at(v, e + 1) >= 0) {
                size_t ln = 0;
                uint8_t key = (uint8_t)(v->b[e] + 32);
                const clarus_pk_dirent *ent = clarus_pack_find(&d->pack, "table/letters");
                const clarus_pk_table *lt = ent != NULL ? (const clarus_pk_table *)clarus_pack_data(&d->pack, ent) : NULL;
                int row = lt != NULL ? clarus_pk_table_find(lt, ent->size, &key, 1) : -1;
                const uint8_t *nm = row >= 0 ? clarus_pk_table_cell(lt, ent->size, (uint32_t)row, 1, &ln) : NULL;

                if (nm != NULL && ln != 0 && add(&c->s, nm, ln) == 0)
                    e++;
            }
            return e;
        }
    }
    if (say_num(d, &c->s, &t, t.nfrac == 0 ? col : 1) != 0)
        return 0;
    return q;
}

/* A whole reading: things joined by a hyphen (`guion`, or `a` between two years) or an en dash, each its own
   reading. Returns where it ends (a token's end, or inside the first token), 0 if nothing is read;
   *tokens_used is how many tokens after the first it took in. */
static size_t read_unit(rctx *c, uint32_t col_last, unsigned *tokens_used)
{
    const clarus_langdata *d = c->d;
    const nview *v = &c->v;
    size_t p = 0;
    bool first = true;
    int tk;

    for (;;) {
        size_t save = c->s.b.len, nxt = 0, e;
        bool hy = false;
        uint8_t mk = 0;
        const char *op = NULL;

        e = read_one(c, p, 1, first);
        if (e == 0) {
            if (first)
                return 0;
            c->s.b.len = save;
            break;
        }
        if (e < v->n && (v->b[e] == '-' || v->b[e] == 0x96) && e + 1 < v->n && isdig(d, v->b[e + 1]))
            nxt = e + 1, hy = v->b[e] == '-';
        else if (e + 3 < v->n && v->b[e] == ' ' && (v->b[e + 1] == '-' || v->b[e + 1] == 0x96) && v->b[e + 2] == ' ' &&
                 isdig(d, v->b[e + 3]))
            nxt = e + 3, hy = v->b[e + 1] == '-';
        else if (e + 1 < v->n && (v->b[e] == '.' || v->b[e] == ',') && isdig(d, v->b[e + 1]))
            nxt = e + 1, mk = v->b[e];                    /* a mark and digits the number did not take in: said, then read on */
        else if (e + 1 < v->n && operator_at(v, e, &nxt, &op) && nxt < v->n && isdig(d, v->b[nxt]))
            ;
        else
            nxt = 0;
        if (nxt == 0) {
            c->s.b.len = save;              /* the last of the reading: `uno` takes the form of what follows */
            e = read_one(c, p, col_last, first);
            if (e == 0)
                return 0;
            p = e;
            break;
        }
        if (mk != 0) {
            if (add_sign(&c->s, d, "table/numsign", mk == ',' ? "," : ".", 1) != 0)
                return 0;
            p = nxt;
            first = false;
            continue;
        }
        if (op != NULL) {
            if (add_sign(&c->s, d, "table/sym", op, 1) != 0)
                return 0;
            p = nxt;
            first = false;
            continue;
        }
        /* a range of two years of four digits that do not begin with a nought is read with `a` */
        if (ES_CONV(ES_CV_G7) && hy && is_year4(d, v, p) && e - p == 4 && is_year4(d, v, nxt))
            add_cstr(&c->s, "a");
        else if (hy)
            add_cstr(&c->s, "guion");       /* the orthography's name of the mark (Ortografia ch. III) */
        p = nxt;
        first = false;
    }
    tk = tok_end_at(v, p);
    if (tk < 0 && p < v->end[0]) {
        *tokens_used = 0;                   /* ends inside the first token: the rest of it is the caller's */
    } else if (tk < 0) {
        return 0;
    } else {
        *tokens_used = (unsigned)tk;
    }
    return p;
}

int es_try_number(clarus_front *fe, const uint8_t *s, size_t n, bool more, size_t *used, unsigned *consumed)
{
    rctx c;
    size_t e;
    unsigned tk = 0;
    const clarus_langdata *d = clarus_front_data(fe);
    int rc;

    *used = 0;
    *consumed = 0;
    if (n == 0)
        return 0;
    if (!(isdig(d, s[0]) || is_cur(s[0]) || ((s[0] == '-' || s[0] == '+') && n > 1 && isdig(d, s[1])) ||
          s[0] == 0xBD || s[0] == 0xBC || s[0] == 0xBE))
        return 0;
    memset(&c, 0, sizeof c);
    c.fe = fe;
    c.d = d;
    c.dia = es_dialect_of(d);
    c.s.b = (clarus_buf)CLARUS_BUF_INIT;
    view_build(fe, s, n, more, &c.v);
    /* the reading is made twice: the first time to see how far it goes, the second with the form `uno`
       takes before the noun that follows it */
    e = read_unit(&c, 1, &tk);
    clarus_buf_free(&c.s.b);
    if (e == 0)
        return 0;
    c.s.b = (clarus_buf)CLARUS_BUF_INIT;
    {
        int g = (tk > 0 || e == c.v.end[0]) ? next_gender(fe, (int)tk) : G_ALONE;

        e = read_unit(&c, g == G_FEM ? 3u : g == G_MASC ? 2u : 1u, &tk);
    }
    if (e == 0) {
        clarus_buf_free(&c.s.b);
        return 0;
    }
    *used = tk == 0 ? e : n;
    *consumed = tk;
    if (c.s.b.len == 0) {
        clarus_buf_free(&c.s.b);
        return 1;
    }
    rc = emit_say(fe, &c.s);
    return rc < 0 ? rc : 1;
}

/* ---- Roman numerals ------------------------------------------------------------------------------ */

/* the value of a well-formed Roman numeral from I to XXXIX written in capitals, else 0 */
static unsigned roman_value(const uint8_t *s, size_t n)
{
    static const char *const ONES[10] = { "", "I", "II", "III", "IV", "V", "VI", "VII", "VIII", "IX" };
    size_t x = 0;

    while (x < n && s[x] == 'X')
        x++;
    if (x > 3)
        return 0;
    for (unsigned o = 0; o < 10; o++)
        if (strlen(ONES[o]) == n - x && memcmp(ONES[o], s + x, n - x) == 0 && (x != 0 || o != 0))
            return (unsigned)x * 10 + o;
    return 0;
}

/* A Roman numeral in capitals: from II to IV and VII to IX an ordinal, from XI to XXXIX a cardinal; I, V,
   X and VI, which are also letters and a word, an ordinal only after a word of two letters or more written
   with a capital (convention I1: a word of one letter is a preposition or a conjunction that begins a
   sentence, or an initial), else letters and a word. The ordinal agrees in gender with the word before it,
   judged by its ending. */
int es_try_roman(clarus_front *fe, const uint8_t *s, size_t n)
{
    const clarus_langdata *d = clarus_front_data(fe);
    unsigned v = roman_value(s, n);
    const uint8_t *pw = NULL;
    size_t pn = 0;
    clarus_tok pt;
    bool cap_before = false;
    say sy = { CLARUS_BUF_INIT };
    int rc;

    if (v == 0)
        return 0;
    if (clarus_front_prev_word(fe, &pw, &pn) == 0 && pw != NULL && pn != 0) {
        if (clarus_front_peek(fe, -1, &pt) == 1 && pt.len != 0) {
            uint32_t lead, cend;

            es_core(pt.s, pt.len, &lead, &cend);
            cap_before = cend > lead + 1 && es_is_upper(d, pt.s[lead]) && es_is_letter(d, pt.s[lead]);
        }
    } else {
        pw = NULL;
    }
    if (v >= 11) {
        rc = say_number(d, &sy, v, 1);
    } else {
        bool ambiguous = v == 1 || v == 5 || v == 6 || v == 10;
        int fem = pw != NULL && gender_of(d, pw, pn) == G_FEM;

        if (ambiguous && !(ES_CONV(ES_CV_I1) && cap_before))
            return 0;
        rc = say_ordinal(d, &sy, v, fem ? 2u : 1u);
    }
    if (rc != 0) {
        clarus_buf_free(&sy.b);
        return rc;
    }
    return emit_say(fe, &sy) < 0 ? CLARUS_E_NOMEM : 1;
}
