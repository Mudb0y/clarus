/*
 * lang/en/src/num.c -- English number, date, time, currency, unit, sign, and say-as readers.
 *
 * Vocabulary comes from table "num" (lang/enus/data/text-num*.tsv; Unicode character names,
 * ISO 4217, NIST SP 330 and SP 811). Multi-token forms (month + day, number + unit, etc.) are tried
 * first via look-ahead (num.h), then structured digit-run shapes (slashes, colons, ranges, phone
 * numbers, hyphenated dates), and finally mixed runs of digits, letters, and signs. Output builds
 * in an internal buffer before flushing to the front end so declined tokens leave no side effects.
 *
 * Buffer conventions: lowercase words; single uppercase letters are spelled by name; 0x01 prefixes
 * an internal pause mark; 0x02 prefixes a letter segment delegated to abbreviation/word handling.
 */
#include "num.h"

#include <stddef.h>
#include <string.h>

#include "base/scratch.h"
#include "pack/schema.h"
#include "text/lex.h"
#include "utt/ctl.h"
#include "utt/utt.h"
#include "word.h"

enum {
    OUT_MAX  = 6000,        /* the words of one reading                                            */
    BODY_MAX = 160,         /* a token longer than this is not a number worth the reading          */
    ATOM_MAX = 96,
    RUNS_MAX = 6
};

enum {                      /* how a run of digits is read */
    F_YEAR = 1,             /* four digits may be read as two pairs                                */
    F_ORD  = 2,             /* the last word becomes an ordinal                                    */
    F_PLUR = 4,             /* the last word is made plural (a decade)                             */
    F_COMMAS = 8            /* a comma was written where a scale word falls: it stays a mark       */
};

typedef struct nr {
    clarus_front          *fe;
    const clarus_tok      *tok;
    const uint8_t      *tab;
    size_t              tabsz;
    bool                gb, abbrev, year_mode;
    en_look_fn          look;
    void               *lctx;
    clarus_tok             win[3];
    unsigned            have;           /* look-ahead tokens fetched                                */
    clarus_tok             prev;           /* the token before, when asked for                         */
    int                 have_prev;      /* 0 not asked, 1 it is in prev, -1 there is none           */
    unsigned            used;           /* tokens the reading takes                                 */
    size_t              n;              /* the buffer's length                                      */
    size_t              lastpos;        /* where the last number word starts                        */
    char                lastkey[8];     /* its table key, or empty                                  */
    char                out[OUT_MAX];
} nr;

#define TRY(e) do { int rc_ = (e); if (rc_ != 0) return rc_; } while (0)

/* ---- bytes ---------------------------------------------------------------------------------- */

static bool isd(int c) { return c >= '0' && c <= '9'; }
static bool isl(int c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= 0xC0 && c != 0xD7 && c != 0xF7); }
static int  lw(int c)  { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

static bool all_digits(const uint8_t *s, size_t n)
{
    if (n == 0) return false;
    for (size_t i = 0; i < n; i++)
        if (!isd(s[i])) return false;
    return true;
}

static bool ieq(const uint8_t *s, size_t n, const char *w)
{
    size_t k = strlen(w);

    if (n != k) return false;
    for (size_t i = 0; i < n; i++)
        if (lw(s[i]) != w[i]) return false;
    return true;
}

/* The value of a run of at most 18 digits. */
static uint64_t value_of(const uint8_t *s, size_t n)
{
    uint64_t v = 0;

    for (size_t i = 0; i < n && i < 18; i++)
        v = v * 10 + (uint64_t)(s[i] - '0');
    return v;
}

/* Which is the larger of two runs of digits, as numbers: -1, 0 or 1. */
static int cmp_runs(const uint8_t *a, size_t an, const uint8_t *b, size_t bn)
{
    int c;

    while (an > 1 && *a == '0') a++, an--;
    while (bn > 1 && *b == '0') b++, bn--;
    if (an != bn) return an < bn ? -1 : 1;
    c = memcmp(a, b, an);
    return c < 0 ? -1 : c > 0 ? 1 : 0;
}

/* ---- the table ------------------------------------------------------------------------------ */

static const uint8_t *tcell(nr *r, const void *key, size_t kn, unsigned col, size_t *len)
{
    int row;
    const uint8_t *p;
    size_t n = 0;

    if (r->tab == NULL) return NULL;
    row = clarus_pk_table_find((const clarus_pk_table *)(const void *)r->tab, r->tabsz, key, kn);
    if (row < 0) return NULL;
    p = clarus_pk_table_cell((const clarus_pk_table *)(const void *)r->tab, r->tabsz, (uint32_t)row, col, &n);
    if (p == NULL || n == 0 || (n == 1 && p[0] == '-')) return NULL;
    *len = n;
    return p;
}

static const uint8_t *tcs(nr *r, const char *key, unsigned col, size_t *len) { return tcell(r, key, strlen(key), col, len); }

static void hex2(char *d, unsigned b)
{
    static const char H[] = "0123456789ABCDEF";

    d[0] = H[(b >> 4) & 15];
    d[1] = H[b & 15];
}

/* ---- the buffer ----------------------------------------------------------------------------- */

static int put_n(nr *r, const void *s, size_t n)
{
    if (n == 0) return 0;
    if (r->n + n + 1 > OUT_MAX) return CLARUS_E_LIMIT;
    if (r->n != 0 && r->out[r->n - 1] != ' ') r->out[r->n++] = ' ';
    memcpy(r->out + r->n, s, n);
    r->n += n;
    r->lastkey[0] = 0;
    return 0;
}

static int put_s(nr *r, const char *s) { return put_n(r, s, strlen(s)); }

/* Short 25 ms pause between phone-number digit groups (encoded as leading byte 0x03 in buffer,
   emitted by flush as an explicit pause break). */
#define PHONE_PAUSE_MS 25
static int put_pause(nr *r) { return put_n(r, "\003", 1); }

/* The word or phrase "w:NAME". */
static int put_w(nr *r, const char *name)
{
    char key[40] = "w:";
    size_t len;
    const uint8_t *p;

    strncat(key, name, sizeof key - 3);
    p = tcs(r, key, 1, &len);
    return p == NULL ? CLARUS_E_DATA : put_n(r, p, len);
}

/* A number word, by its key; it is remembered so that it can become an ordinal or a plural. */
static int put_num(nr *r, const char *key)
{
    size_t len, pos;
    const uint8_t *p = tcs(r, key, 1, &len);

    if (p == NULL) return CLARUS_E_DATA;
    pos = r->n + ((r->n != 0 && r->out[r->n - 1] != ' ') ? 1 : 0);
    TRY(put_n(r, p, len));
    r->lastpos = pos;
#ifdef __KERNEL__
    strscpy_pad(r->lastkey, key, sizeof r->lastkey);    /* the kernel's: the same bytes */
#else
    strncpy(r->lastkey, key, sizeof r->lastkey - 1);
    r->lastkey[sizeof r->lastkey - 1] = 0;
#endif
    return 0;
}

static int put_mark(nr *r, const uint8_t *m, size_t n)
{
    uint8_t b[6];

    if (n > 4) n = 4;
    b[0] = 1;
    memcpy(b + 1, m, n);
    return put_n(r, b, n + 1);
}

static int put_letter(nr *r, int c)
{
    uint8_t b = (uint8_t)(c >= 'a' && c <= 'z' ? c - 32 : c);

    return put_n(r, &b, 1);
}

/* Letters that are not a number's business: one letter names itself, more go to the abbreviation
   reader and, failing that, are a word. */
static int put_piece(nr *r, const uint8_t *s, size_t n)
{
    uint8_t b[BODY_MAX + 2];

    if (n == 0) return 0;
    if (n == 1) return put_letter(r, s[0]);
    if (n > BODY_MAX) return CLARUS_E_LIMIT;
    b[0] = 2;
    for (size_t i = 0; i < n; i++) b[i + 1] = s[i];
    return put_n(r, b, n + 1);
}

/* Replaces the last number word by `p`, keeping it the last. */
static int swap_last(nr *r, const uint8_t *p, size_t len)
{
    size_t pos = r->lastpos;
    char key[8];

    if (r->lastkey[0] == 0) return CLARUS_E_STATE;
    memcpy(key, r->lastkey, sizeof key);
    r->n = pos;
    TRY(put_n(r, p, len));
    r->lastpos = pos;
    memcpy(r->lastkey, key, sizeof key);
    return 0;
}

static int ordinalise(nr *r)
{
    size_t len;
    const uint8_t *p;

    if (r->lastkey[0] == 0) return CLARUS_E_STATE;
    p = tcs(r, r->lastkey, 2, &len);
    return p == NULL ? CLARUS_E_DATA : swap_last(r, p, len);
}

/* The plural of the word w[0..*len) (room for two more bytes), by the ordinary rules of English
   spelling. */
static void plural_of(char *w, size_t *len)
{
    size_t n = *len;

    if (w[n - 1] == 'y' && n > 1 && !strchr("aeiou", w[n - 2])) {
        w[n - 1] = 'i';
        memcpy(w + n, "es", 2), n += 2;
    } else if (w[n - 1] == 'x' || w[n - 1] == 's' || w[n - 1] == 'z' ||
               (n > 1 && w[n - 1] == 'h' && (w[n - 2] == 'c' || w[n - 2] == 's'))) {
        memcpy(w + n, "es", 2), n += 2;
    } else {
        w[n++] = 's';
    }
    *len = n;
}

/* The plural of the last word. */
static int pluralise(nr *r)
{
    char w[48];
    size_t len = r->n - r->lastpos;

    if (r->lastkey[0] == 0 || len == 0 || len > 40) return CLARUS_E_STATE;
    memcpy(w, r->out + r->lastpos, len);
    plural_of(w, &len);
    return swap_last(r, (const uint8_t *)w, len);
}

/* A word given by the table, made plural unless `one`. */
static int put_counted(nr *r, const uint8_t *p, size_t len, bool one)
{
    char w[48];

    if (one || len == 0 || len > 40) return put_n(r, p, len);
    memcpy(w, p, len);
    plural_of(w, &len);
    return put_n(r, w, len);
}

/* A sign's row x:HH (text-num-signs.tsv): its name (1), what it is called beside a number (2),
   between two numbers (3). `col` is the most particular wanted; a column that is empty gives way
   to the one before it. CLARUS_E_ARG when the sign has no row. */
static int put_x(nr *r, int b, unsigned col)
{
    char key[5] = { 'x', ':', 0, 0, 0 };
    size_t len = 0;
    const uint8_t *p = NULL;

    hex2(key + 2, (unsigned)b);
    for (; col >= 1 && p == NULL; col--) p = tcs(r, key, col, &len);
    return p == NULL ? CLARUS_E_ARG : put_n(r, p, len);
}

enum { X_NAME = 1, X_BESIDE = 2, X_BETWEEN = 3 };

/* ---- number words --------------------------------------------------------------------------- */

static int say_lt20(nr *r, unsigned v)
{
    char k[4] = "c";

    if (v >= 10) k[1] = (char)('0' + v / 10), k[2] = (char)('0' + v % 10), k[3] = 0;
    else k[1] = (char)('0' + v), k[2] = 0;
    return put_num(r, k);
}

static int say_lt100(nr *r, unsigned v)
{
    if (v < 20) return say_lt20(r, v);
    {
        char k[3] = { 't', (char)('0' + v / 10), 0 };

        TRY(put_num(r, k));
    }
    return v % 10 != 0 ? say_lt20(r, v % 10) : 0;
}

/* A whole number up to 999,999,999,999,999,999 in the short scale. British English says "and"
   after "hundred" when something follows and before a last part below a hundred (4, rule 1). */
static int say_cardinal(nr *r, uint64_t v, unsigned fl)
{
    static const uint64_t p10[] = { 1u, 1000u, 1000000u, 1000000000u, 1000000000000u, 1000000000000000u };
    static const char *const scale[] = { "", "s3", "s6", "s9", "s12", "s15" };

    if (v == 0) return say_lt20(r, 0);
    for (int g = 5; g >= 0; g--) {
        unsigned grp = (unsigned)clarus_umod64(clarus_udiv64(v, p10[g]), 1000u);
        uint64_t rest = clarus_umod64(v, p10[g]);

        if (grp == 0) continue;
        if (grp >= 100) {
            TRY(say_lt20(r, grp / 100));
            TRY(put_num(r, "s2"));
            if (grp % 100 != 0) {
                if (r->gb) TRY(put_w(r, "and"));
                TRY(say_lt100(r, grp % 100));
            }
        } else {
            TRY(say_lt100(r, grp));
        }
        if (g > 0) {
            TRY(put_num(r, scale[g]));
            if ((fl & F_COMMAS) && rest > 0) TRY(put_mark(r, (const uint8_t *)",", 1));
            if (r->gb && rest > 0 && rest < 100) TRY(put_w(r, "and"));
        }
    }
    return 0;
}

/* Digit by digit; a nought is "zero", or "oh" where the reading says so. */
static int say_singly(nr *r, const uint8_t *s, size_t n, bool oh)
{
    for (size_t i = 0; i < n; i++) {
        if (!isd(s[i])) continue;
        if (s[i] == '0' && oh) TRY(put_w(r, "oh"));
        else TRY(say_lt20(r, (unsigned)(s[i] - '0')));
    }
    return 0;
}

/* Four digits as two pairs (4.2). */
static int say_year(nr *r, const uint8_t *s)
{
    unsigned a = (unsigned)(s[0] - '0'), b = (unsigned)(s[1] - '0');
    unsigned c = (unsigned)(s[2] - '0'), d = (unsigned)(s[3] - '0');

    if (b == 0 && c == 0 && d == 0) {
        TRY(say_lt20(r, a));
        return put_num(r, "s3");
    }
    if (b == 0 && c == 0) {
        TRY(say_lt20(r, a));
        TRY(put_num(r, "s3"));
        if (r->gb) TRY(put_w(r, "and"));
        return say_lt20(r, d);
    }
    TRY(say_lt100(r, a * 10 + b));
    if (c == 0 && d == 0) return put_num(r, "s2");
    if (c == 0) {
        TRY(put_w(r, "oh"));
        return say_lt20(r, d);
    }
    return say_lt100(r, c * 10 + d);
}

/* One run of digits, no separators (4.1 to 4.3). */
static int say_run(nr *r, const uint8_t *s, size_t n, unsigned fl)
{
    if (n == 0) return 0;
    if (n > 18 || (n > 1 && s[0] == '0')) {
        TRY(say_singly(r, s, n, false));
    } else if (n == 4 && (fl & F_YEAR) && r->year_mode) {
        TRY(say_year(r, s));
    } else {
        TRY(say_cardinal(r, value_of(s, n), fl));
    }
    if (fl & F_ORD) return ordinalise(r);
    if (fl & F_PLUR) return pluralise(r);
    return 0;
}

/* Commas that group correctly: one to three digits, then groups of exactly three. */
static bool grouped(const uint8_t *s, size_t n)
{
    size_t run = 0, nruns = 0;

    for (size_t i = 0; i <= n; i++) {
        if (i == n || s[i] == ',') {
            if (nruns == 0 ? (run < 1 || run > 3) : run != 3) return false;
            nruns++;
            run = 0;
        } else if (isd(s[i])) {
            run++;
        } else {
            return false;
        }
    }
    return nruns >= 2;
}

static bool ipv4_ok(const uint8_t *s, size_t n);
static int say_ipv4(nr *r, const uint8_t *s, size_t n);

/* A literal of digits with commas and points (4.3, 4.5): s is exactly that text. */
static int say_lit(nr *r, const uint8_t *s, size_t n, unsigned fl)
{
    size_t dot = 0;
    bool decimal;

    if (ipv4_ok(s, n)) return say_ipv4(r, s, n);
    while (dot < n && s[dot] != '.') dot++;
    decimal = dot < n;
    if (dot > 0) {
        size_t ncomma = 0;

        for (size_t i = 0; i < dot; i++) ncomma += s[i] == ',';
        if (ncomma == 0) {
            TRY(say_run(r, s, dot, decimal ? (fl & ~(unsigned)F_YEAR) : fl));
        } else if (grouped(s, dot)) {
            uint8_t d[24];
            size_t m = 0;

            for (size_t i = 0; i < dot && m < sizeof d; i++)
                if (s[i] != ',') d[m++] = s[i];
            TRY(say_run(r, d, m, fl & ~(unsigned)F_YEAR));
        } else {
            size_t from = 0;

            for (size_t i = 0; i <= dot; i++)
                if (i == dot || s[i] == ',') {
                    TRY(say_run(r, s + from, i - from, decimal && i == dot ? 0u : (unsigned)F_YEAR));
                    if (i < dot) TRY(put_mark(r, (const uint8_t *)",", 1));
                    from = i + 1;
                }
        }
    }
    {
        size_t ndots = 0, max_post = 0;
        bool starts_v = r->tok != NULL && r->tok->body >= 2 && lw(r->tok->s[0]) == 'v' && isd(r->tok->s[1]);
        bool use_oh = !r->gb;
        bool version;

        for (size_t i = dot; i < n;) {
            size_t j = i + 1;

            while (j < n && isd(s[j])) j++;
            ndots++;
            if (j - i - 1 > max_post) max_post = j - i - 1;
            i = j;
        }
        /* Multi-dot version strings (e.g. "v2.14.3", "3.12.4", "v1.0.0") read zero as "zero" and
           non-zero-padded 2-digit minor/patch segments as cardinals ("fourteen", "twelve"),
           while preserving 3/4-digit dates, phones, and grouped numbers ("2.345.678", "7.8.2003"). */
        if (ndots >= 2 && (max_post <= 3 || starts_v)) use_oh = false;
        version = ndots == 2 && (max_post <= 2 || (starts_v && max_post <= 3));
        for (size_t i = dot; i < n;) {
            size_t j = i + 1;
            size_t seg;

            while (j < n && isd(s[j])) j++;
            seg = j - i - 1;
            TRY(put_w(r, "point"));
            if (version && seg >= 2 && seg <= 3 && s[i + 1] != '0')
                TRY(say_run(r, s + i + 1, seg, 0));
            else
                TRY(say_singly(r, s + i + 1, seg, use_oh));
            i = j;
        }
    }
    return 0;
}

/* ---- money ---------------------------------------------------------------------------------- */

/* Currency sign: row `k:HH` in text-num-money.tsv (Unicode sign names and ISO 4217 decimal
   places), excluding standalone minor unit cent sign (0xA2). Leading sign is spoken after the
   amount, plus minor unit words when defined by ISO 4217. */
static bool is_currency_row(nr *r, int c)
{
    char key[5] = { 'k', ':', 0, 0, 0 };
    size_t len;

    if (c < 0x21 || c == 0xA2) return false;
    hex2(key + 2, (unsigned)c);
    return tcs(r, key, 1, &len) != NULL;
}

/* Format `amt` (digits with commas and at most one point) with currency `cur`. `scale` supplies a
   trailing scale word ("1 million"); `compound` keeps the unit singular when preceded by "a"/"an"
   ("a $5 bill", "a one million dollar fine"). Returns CLARUS_E_ARG to fall back to sign reading. */
static int say_money(nr *r, int cur, const uint8_t *amt, size_t n, bool neg, const char *scale, bool compound)
{
    char key[5] = { 'k', ':', 0, 0, 0 };
    size_t l1 = 0, l2 = 0, l3 = 0, l4 = 0;
    const uint8_t *major1, *major2, *minor1, *minor2;
    size_t dot = 0, nfrac, m = 0;
    const uint8_t *fp;
    uint8_t d[24];
    bool one;

    hex2(key + 2, (unsigned)cur);
    major1 = tcs(r, key, 1, &l1);
    major2 = tcs(r, key, 2, &l2);
    minor1 = tcs(r, key, 3, &l3);
    minor2 = tcs(r, key, 4, &l4);
    if (major1 == NULL || major2 == NULL) return CLARUS_E_ARG;
    while (dot < n && amt[dot] != '.') dot++;
    fp = amt + dot + 1;
    nfrac = dot < n ? n - dot - 1 : 0;
    if (dot < n && nfrac == 0) return CLARUS_E_ARG;
    if (dot > 0 && memchr(amt, ',', dot) != NULL && !grouped(amt, dot)) return CLARUS_E_ARG;
    for (size_t i = 0; i < dot; i++) {
        if (amt[i] == ',') continue;
        if (!isd(amt[i]) || m >= sizeof d) return CLARUS_E_ARG;
        d[m++] = amt[i];
    }
    for (size_t i = 0; i < nfrac; i++)
        if (!isd(fp[i])) return CLARUS_E_ARG;
    one = m != 0 && m <= 18 && value_of(d, m) == 1;
    if (neg) TRY(put_x(r, '-', X_BETWEEN));
    if (scale != NULL) {
        TRY(say_lit(r, amt, n, 0));
        TRY(put_s(r, scale));
        return compound ? put_n(r, major1, l1) : put_n(r, major2, l2);
    }
    if (nfrac == 2 && minor1 != NULL) {
        unsigned cents = (unsigned)((fp[0] - '0') * 10 + (fp[1] - '0'));
        bool zero_major = m == 0 || value_of(d, m) == 0;

        if (!zero_major || cents == 0) {
            TRY(m == 0 ? say_lt20(r, 0) : say_run(r, d, m, 0));
            TRY(one ? put_n(r, major1, l1) : put_n(r, major2, l2));
        }
        if (cents != 0) {
            if (!zero_major) TRY(put_w(r, "and"));
            TRY(say_lt100(r, cents));
            TRY(cents == 1 ? put_n(r, minor1, l3) : put_n(r, minor2, l4));
        }
        return 0;
    }
    TRY(say_lit(r, amt, n, 0));
    return dot == n && (one || (compound && m != 0)) ? put_n(r, major1, l1) : put_n(r, major2, l2);
}

/* ---- digit runs joined by one separator ----------------------------------------------------- */

typedef struct runs {
    int            k;
    const uint8_t *p[RUNS_MAX];
    size_t         n[RUNS_MAX];
    uint8_t        sep;
} runs;

/* s is runs of digits joined by one separator byte of `seps` (every run non-empty). */
static bool split_runs(const uint8_t *s, size_t n, const char *seps, runs *R)
{
    size_t from = 0;

    R->k = 0;
    R->sep = 0;
    for (size_t i = 0; i <= n; i++) {
        if (i == n || !isd(s[i])) {
            if (i == from || R->k >= RUNS_MAX) return false;
            R->p[R->k] = s + from;
            R->n[R->k++] = i - from;
            if (i == n) break;
            if (s[i] == 0 || strchr(seps, s[i]) == NULL) return false;
            if (R->sep != 0 && R->sep != s[i]) return false;
            R->sep = s[i];
            from = i + 1;
        }
    }
    return R->k >= 2;
}

/* A number said by value however it is written: leading noughts dropped (the month and day of
   4.8). */
static int say_value(nr *r, const uint8_t *s, size_t n)
{
    return say_cardinal(r, value_of(s, n), 0);
}

/* A day or a month number as an ordinal by value: "04" is fourth. */
static int say_ord_value(nr *r, const uint8_t *s, size_t n)
{
    TRY(say_value(r, s, n));
    return ordinalise(r);
}

/* A two-digit year of an all-digit date: a nought first is read singly ("zero five", 4.8). */
static int say_year2or4(nr *r, const uint8_t *s, size_t n)
{
    if (n == 4) return say_year(r, s);
    return s[0] == '0' ? say_singly(r, s, n, false) : say_value(r, s, n);
}

static bool date3_ok(const runs *R)
{
    return R->k == 3 && R->n[0] <= 2 && value_of(R->p[0], R->n[0]) <= 12 && R->n[1] <= 2 &&
           (R->n[2] == 2 || R->n[2] == 4);
}

static int say_date3(nr *r, const runs *R)
{
    TRY(say_value(r, R->p[0], R->n[0]));
    TRY(say_value(r, R->p[1], R->n[1]));
    return say_year2or4(r, R->p[2], R->n[2]);
}

/* A fraction: the numerator as a cardinal, the denominator as an ordinal, plural above one (4.5). */
static bool fraction_ok(const runs *R)
{
    return R->k == 2 && R->sep == '/' && R->n[0] <= 9 && R->n[1] <= 9 && R->p[0][0] != '0' && R->p[1][0] != '0' &&
           value_of(R->p[0], R->n[0]) != 0 && value_of(R->p[1], R->n[1]) >= 2;
}

static int say_fraction(nr *r, const runs *R)
{
    uint64_t num = value_of(R->p[0], R->n[0]), den = value_of(R->p[1], R->n[1]);

    if (den == 2) {
        if (num == 1) {
            TRY(put_w(r, "a"));
            return put_w(r, "half");
        }
        TRY(say_run(r, R->p[0], R->n[0], F_YEAR));
        return put_w(r, "halves");
    }
    TRY(say_run(r, R->p[0], R->n[0], F_YEAR));
    TRY(say_run(r, R->p[1], R->n[1], F_ORD));
    return num > 1 ? pluralise(r) : 0;
}

/* The runs in the sense of division: "one divided by two" (4.5, 4.8). */
static int say_divided(nr *r, const runs *R)
{
    for (int i = 0; i < R->k; i++) {
        if (i > 0) TRY(put_x(r, '/', X_BETWEEN));
        TRY(say_run(r, R->p[i], R->n[i], 0));
    }
    return 0;
}

static bool ipv4_ok(const uint8_t *s, size_t n)
{
    runs R;

    if (!split_runs(s, n, ".", &R) || R.k != 4 || R.sep != '.') return false;
    for (int i = 0; i < 4; i++) {
        if (R.n[i] == 0 || R.n[i] > 3) return false;
        if (R.n[i] > 1 && R.p[i][0] == '0') return false;
        if (value_of(R.p[i], R.n[i]) > 255) return false;
    }
    return true;
}

static int say_ipv4(nr *r, const uint8_t *s, size_t n)
{
    runs R;

    if (!split_runs(s, n, ".", &R) || R.k != 4) return CLARUS_E_ARG;
    for (int i = 0; i < 4; i++) {
        if (i > 0) TRY(put_s(r, "dot"));
        TRY(say_value(r, R.p[i], R.n[i]));
    }
    return 0;
}

static int say_dates(nr *r, int kind, const uint8_t *s, size_t n);

static bool iso_date_ok(const runs *R)
{
    uint64_t y, m, d;

    if (R->k != 3 || R->n[0] != 4 || R->n[1] > 2 || R->n[2] > 2) return false;
    y = value_of(R->p[0], R->n[0]);
    m = value_of(R->p[1], R->n[1]);
    d = value_of(R->p[2], R->n[2]);
    return y >= 1000 && y <= 2999 && m >= 1 && m <= 12 && d >= 1 && d <= 31;
}

static int try_slash(nr *r, const uint8_t *s, size_t n)
{
    runs R;

    if (!split_runs(s, n, "/", &R)) return 0;
    if (R.k == 2) {
        if (fraction_ok(&R)) {
            TRY(say_fraction(r, &R));
            return 1;
        }
        TRY(say_run(r, R.p[0], R.n[0], F_YEAR));
        TRY(put_w(r, "slash"));
        TRY(say_run(r, R.p[1], R.n[1], F_YEAR));
        return 1;
    }
    if (date3_ok(&R)) {
        TRY(say_date3(r, &R));
        return 1;
    }
    if (iso_date_ok(&R)) {
        TRY(say_dates(r, CLARUS_SA_DATE_YMD, s, n));
        return 1;
    }
    TRY(say_divided(r, &R));
    return 1;
}

/* Telephone number (US English only): digits read singly with "oh" for zero, except an exact
   hundreds area code (first group of a 10-digit number, or second after leading 1) is "N hundred". */
static int say_phone(nr *r, const runs *R)
{
    int area = R->k == 3 && R->n[1] == 3 ? 0 : R->k == 4 ? 1 : -1;

    for (int i = 0; i < R->k; i++) {
        if (i == area && R->p[i][0] != '0' && R->p[i][1] == '0' && R->p[i][2] == '0') {
            TRY(say_lt20(r, (unsigned)(R->p[i][0] - '0')));
            TRY(put_num(r, "s2"));
        } else {
            TRY(say_singly(r, R->p[i], R->n[i], true));
        }
        if (i + 1 < R->k) TRY(put_pause(r));
    }
    return 0;
}

static bool phone_ok(const runs *R)
{
    if (R->k == 2) return R->n[0] == 3 && R->n[1] == 4;
    if (R->k == 3) return R->n[0] == 3 && (R->n[1] == 3 || R->n[1] == 2) && R->n[2] == 4;
    if (R->k == 4) return R->n[0] == 1 && R->n[1] == 3 && R->n[2] == 3 && R->n[3] == 4;
    return false;
}

/* True for 4-digit years read as two pairs (all except X00X forms). */
static bool pair_read(const uint8_t *p, size_t n)
{
    return n == 4 && !(p[1] == '0' && p[2] == '0');
}

/* Read 3+ hyphen-separated numeric segments: uses "to" when preceded by a pair-read year before a
   4-digit number or continuing an ascending "to" chain; otherwise "dash" (US) or "minus" (GB). */
static int say_chain(nr *r, const runs *R, int count, bool nothing_between)
{
    bool prev_to = false;

    for (int i = 0; i < count; i++) {
        if (i > 0 && !nothing_between) {
            bool to = (pair_read(R->p[i - 1], R->n[i - 1]) && R->n[i] == 4) ||
                      (prev_to && cmp_runs(R->p[i - 1], R->n[i - 1], R->p[i], R->n[i]) < 0);

            TRY(!to && r->gb ? put_x(r, '-', X_BETWEEN) : put_w(r, to ? "to" : "dash"));
            prev_to = to;
        }
        TRY(say_run(r, R->p[i], R->n[i], F_YEAR));
    }
    return 0;
}

static const clarus_tok *lk(nr *r, int i);

/* A token of digits, commas, points and hyphens that begins with a digit: a number, a pair or a chain. */
static bool num_like(const uint8_t *s, size_t n)
{
    if (n == 0 || !isd(s[0])) return false;
    for (size_t i = 0; i < n; i++)
        if (!isd(s[i]) && s[i] != ',' && s[i] != '.' && s[i] != '-') return false;
    return true;
}

/* True if a hyphenated pair stands adjacent to a whitespace-separated number (read as subtraction
   rather than range, except an initial 4-digit year range before a number stays a range). */
static bool pair_beside_number(nr *r, const runs *R)
{
    const clarus_tok *t = r->tok, *a;
    bool year_pair = pair_read(R->p[0], R->n[0]) && (R->n[1] == 4 || R->n[1] == 2);
    size_t e;

    if (!r->gb && (a = lk(r, -1)) != NULL && a->len == a->body && num_like(a->s, a->body)) return true;
    if (r->gb || year_pair || t == NULL || r->look == NULL) return false;
    for (size_t i = t->body; i < t->len; i++)
        if (t->s[i] == ';') return false;
    if ((a = lk(r, 1)) == NULL) return false;
    e = a->len;
    while (e > 0 && (a->s[e - 1] == ',' || a->s[e - 1] == '.' || a->s[e - 1] == ')' || a->s[e - 1] == '"' ||
                     a->s[e - 1] == '\'' || a->s[e - 1] == '!' || a->s[e - 1] == '?')) e--;
    if (e == 0 || (a->s[0] == '.' && (e < 2 || !isd(a->s[1])))) return false;
    for (size_t i = 0; i < e; i++)
        if (!isd(a->s[i]) && a->s[i] != ',' && a->s[i] != '.' && a->s[i] != '-') return false;
    return isd(a->s[0]) || a->s[0] == '.';
}

static int try_hyphen(nr *r, const uint8_t *s, size_t n)
{
    runs R;
    bool dash;

    if (!split_runs(s, n, "-\x96\x97", &R)) return 0;
    dash = R.sep != '-';                        /* an en or an em dash: nothing is said between by default */
    if (!dash && !r->gb && phone_ok(&R)) {
        TRY(say_phone(r, &R));
        return 1;
    }
    if (!dash && date3_ok(&R)) {
        TRY(say_date3(r, &R));
        return 1;
    }
    if (!dash && !r->gb && R.k >= 3 && R.n[R.k - 2] == 3 && R.n[R.k - 1] == 4) {
        /* leading number chain followed by a 7-digit phone number (e.g. "1-100-1001") */
        TRY(say_chain(r, &R, R.k - 2, false));
        TRY(put_w(r, "dash"));
        TRY(say_singly(r, R.p[R.k - 2], 3, true));
        TRY(put_pause(r));
        TRY(say_singly(r, R.p[R.k - 1], 4, true));
        return 1;
    }
    if (R.k == 2) {
        int c = cmp_runs(R.p[0], R.n[0], R.p[1], R.n[1]);
        bool to = c < 0 || (pair_read(R.p[0], R.n[0]) && R.n[1] == 4);

        if (!dash && pair_beside_number(r, &R)) {
            TRY(say_run(r, R.p[0], R.n[0], 0));
            TRY(put_x(r, '-', X_BETWEEN));
            TRY(say_run(r, R.p[1], R.n[1], 0));
            return 1;
        }
        TRY(say_run(r, R.p[0], R.n[0], F_YEAR));
        if (!dash) TRY(put_w(r, to ? "to" : "dash"));
        else if (R.sep == 0x96 && to) TRY(put_w(r, "to"));
        TRY(say_run(r, R.p[1], R.n[1], F_YEAR));
        return 1;
    }
    TRY(say_chain(r, &R, R.k, dash));
    return 1;
}

/* ---- times (4.9) ---------------------------------------------------------------------------- */

/* The reading of H:MM and H:MM:SS; ampm is 0, 1 (A M) or 2 (P M): letters follow, and there is no
   "o'clock" before them. A pair that is no time is numbers and colons, unless letters follow (then
   CLARUS_E_ARG: this is not a time). */
static int say_time(nr *r, const runs *R, int ampm)
{
    unsigned h = 0, m = 0, sec = 0;
    bool ok = (R->k == 2 || R->k == 3) && R->n[0] <= 2 && R->n[1] == 2 && (R->k == 2 || R->n[2] == 2);

    if (ok) {
        h = (unsigned)value_of(R->p[0], R->n[0]);
        m = (unsigned)value_of(R->p[1], 2);
        if (R->k == 3) sec = (unsigned)value_of(R->p[2], 2);
        ok = h <= 23 && m <= 59 && sec <= 59;
    }
    if (!ok) {
        if (ampm != 0) return CLARUS_E_ARG;
        for (int i = 0; i < R->k; i++) {
            if (i > 0) TRY(put_w(r, "colon"));
            TRY(say_run(r, R->p[i], R->n[i], 0));
        }
        return 0;
    }
    TRY(say_lt100(r, h));
    if (m == 0) {
        if (ampm == 0) TRY(put_w(r, "oclock"));
    } else {
        if (m < 10) TRY(put_w(r, "oh"));
        TRY(say_lt100(r, m));
    }
    if (R->k == 3) {
        TRY(put_w(r, "and"));
        TRY(say_lt100(r, sec));
        TRY(put_w(r, "seconds"));
    }
    if (ampm != 0) {
        TRY(put_letter(r, ampm == 1 ? 'A' : 'P'));
        TRY(put_letter(r, 'M'));
    }
    return 0;
}

static int ampm_of(const uint8_t *s, size_t n)
{
    if (n == 2 && lw(s[1]) == 'm') return lw(s[0]) == 'a' ? 1 : lw(s[0]) == 'p' ? 2 : 0;
    return 0;
}

/* "10.30" followed by AM or PM: read as hour and minutes like "10:30". */
static bool dotted_time(const uint8_t *s, size_t n, runs *R)
{
    size_t dot = 0;

    while (dot < n && s[dot] != '.') dot++;
    if (dot == 0 || dot > 2 || n != dot + 3 || !all_digits(s, dot) || !all_digits(s + dot + 1, 2)) return false;
    R->k = 2;
    R->p[0] = s;
    R->n[0] = dot;
    R->p[1] = s + dot + 1;
    R->n[1] = 2;
    R->sep = '.';
    return value_of(s, dot) <= 23 && value_of(s + dot + 1, 2) <= 59;
}

static int try_colon(nr *r, const uint8_t *s, size_t n)
{
    runs R;
    int ampm = 0, rc;
    size_t m = n;

    if (n > 2 && isl(s[n - 1]) && isl(s[n - 2])) {
        ampm = ampm_of(s + n - 2, 2);
        if (ampm == 0) return 0;
        m = n - 2;
    }
    if (!split_runs(s, m, ":", &R)) return 0;
    rc = say_time(r, &R, ampm);
    return rc == 0 ? 1 : rc == CLARUS_E_ARG ? 0 : rc;
}

/* ---- Roman numerals (4.15) ------------------------------------------------------------------ */

static const clarus_tok *lk(nr *r, int i);

static int roman_digit(int c)
{
    switch (c) {
    case 'I': return 1;
    case 'V': return 5;
    case 'X': return 10;
    case 'L': return 50;
    case 'C': return 100;
    case 'D': return 500;
    case 'M': return 1000;
    default:  return 0;
    }
}

static bool roman_struct_trigger(const clarus_tok *p)
{
    static const char *const W[] = {
        "part", "book", "chapter", "section", "volume", "act", "scene",
        "phase", "century", "psalm", "psalms", "episode", "canto", "war", "bowl"
    };

    if (p == NULL || p->body == 0 || p->len != p->body || !(p->s[0] >= 'A' && p->s[0] <= 'Z'))
        return false;
    for (size_t i = 0; i < sizeof W / sizeof W[0]; i++)
        if (ieq(p->s, p->body, W[i])) return true;
    return false;
}

static bool roman_title_trigger(const clarus_tok *p)
{
    static const char *const T[] = {
        "pope", "paul", "pius", "henry", "louis", "louise", "elizabeth", "charles",
        "george", "edward", "richard", "james", "william", "philip", "leo", "benedict",
        "francis", "alexander", "frederick", "nicholas", "peter", "catherine", "mary",
        "victoria", "albert", "ferdinand", "alfonso", "gregory", "innocent", "urban",
        "clement", "hadrian", "king", "queen", "prince", "emperor", "czar", "tsar",
        "duke", "apollo", "rocky", "apple"
    };

    if (p == NULL || p->body == 0 || p->len != p->body || !(p->s[0] >= 'A' && p->s[0] <= 'Z'))
        return false;
    for (size_t i = 0; i < sizeof T / sizeof T[0]; i++)
        if (ieq(p->s, p->body, T[i])) return true;
    return false;
}

/* Roman numerals 1..3999 in standard additive/subtractive notation (I..M, optional possessive 's)
   following an unpunctuated capitalized word. Single I/L, 2-char L/C/D/M numerals (avoiding
   CD/DC/XL/MD), and !r->abbrev invocations require an explicit structural or title trigger. */
static int try_roman(nr *r, const uint8_t *s, size_t n)
{
    static const struct { int v; const char *w; } D[] = {
        { 1000, "M" }, { 900, "CM" }, { 500, "D" }, { 400, "CD" },
        { 100, "C" },  { 90, "XC" },  { 50, "L" },  { 40, "XL" },
        { 10, "X" },   { 9, "IX" },   { 5, "V" },   { 4, "IV" }, { 1, "I" }
    };
    const clarus_tok *p;
    char back[24];
    size_t rn = n, m = 0;
    bool poss = false, has_lcdm = false, struct_trig, any_trig;
    int v = 0, x;

    if (n >= 3 && lw(s[n - 1]) == 's' && (s[n - 2] == '\'' || s[n - 2] == 0x92)) {
        poss = true;
        rn = n - 2;
    }
    if (rn == 0 || rn > 15) return 0;
    for (size_t i = 0; i < rn; i++) {
        int a = roman_digit(s[i]), b = i + 1 < rn ? roman_digit(s[i + 1]) : 0;

        if (a == 0) return 0;
        if (a >= 50) has_lcdm = true;
        v += a < b ? -a : a;
    }
    if (v < 1 || v > 3999) return 0;
    x = v;
    for (size_t q = 0; q < sizeof D / sizeof D[0]; q++)
        while (x >= D[q].v && m + 2 < sizeof back) {
            size_t l = strlen(D[q].w);

            memcpy(back + m, D[q].w, l);
            m += l;
            x -= D[q].v;
        }
    if (m != rn || memcmp(back, s, rn) != 0) return 0;
    if ((p = lk(r, -1)) == NULL || p->body == 0 || p->len != p->body || !(p->s[0] >= 'A' && p->s[0] <= 'Z')) return 0;
    for (size_t i = 1; i < p->body; i++)
        if (!isl(p->s[i])) return 0;
    struct_trig = roman_struct_trigger(p);
    any_trig = struct_trig || roman_title_trigger(p);
    if (rn == 1) {
        if (!((s[0] == 'I' || s[0] == 'L') && struct_trig)) return 0;
    } else if (has_lcdm && !any_trig) {
        return 0;
    } else if (!r->abbrev && !any_trig) {
        return 0;
    }
    if (say_cardinal(r, (uint64_t)v, 0) != 0) return 0;
    if (poss) {
        if (r->n + 2 > OUT_MAX || r->n == 0 || r->out[r->n - 1] == ' ') return 0;
        r->out[r->n++] = '\'';
        r->out[r->n++] = 's';
        r->lastkey[0] = 0;
    }
    return 1;
}

/* Does "a" or "an" stand before the token being read? */
static bool article_before(nr *r)
{
    const clarus_tok *p = lk(r, -1);

    return p != NULL && p->len == p->body && (ieq(p->s, p->body, "a") || ieq(p->s, p->body, "an"));
}

/* ---- the general reader --------------------------------------------------------------------- */

typedef struct atom { uint8_t k; uint16_t off, len; } atom;     /* k: 'N' digits, 'L' letters, 'S' one byte */

static int cut_atoms(const uint8_t *s, size_t n, atom *A, int *na)
{
    int m = 0;
    size_t i = 0;

    while (i < n) {
        size_t j = i;

        if (m >= ATOM_MAX) return CLARUS_E_LIMIT;
        if (isd(s[i]) || (s[i] == '.' && i + 1 < n && isd(s[i + 1]) && (m == 0 || A[m - 1].k == 'S'))) {
            bool seen_dot = false;

            if (s[j] == '.') seen_dot = true, j++;
            while (j < n) {
                if (isd(s[j])) {
                    j++;
                } else if ((s[j] == ',' || s[j] == '.') && j + 1 < n && isd(s[j + 1]) && !(s[j] == ',' && seen_dot)) {
                    if (s[j] == '.') seen_dot = true;
                    j++;
                } else {
                    break;
                }
            }
            A[m].k = 'N';
        } else if (isl(s[i])) {
            while (j < n && isl(s[j])) j++;
            A[m].k = 'L';
        } else {
            j = i + 1;
            A[m].k = 'S';
        }
        A[m].off = (uint16_t)i;
        A[m].len = (uint16_t)(j - i);
        m++;
        i = j;
    }
    *na = m;
    return 0;
}

/* A sign inside a token of numbers (4.13, 4.17): between two numbers it is the operation's word
   where its row has one, beside a number the name less "sign", and its name otherwise. */
static int put_sign(nr *r, int b, bool before_n, bool after_n)
{
    return put_x(r, b, before_n && after_n ? X_BETWEEN : before_n || after_n ? X_BESIDE : X_NAME);
}

/* A unit's row u:SYMBOL (text-num-units.tsv): its name and plural. */
static bool unit_row(nr *r, const uint8_t *s, size_t n, const uint8_t **sg, size_t *l1, const uint8_t **pl, size_t *l2)
{
    uint8_t key[BODY_MAX];

    if (n == 0 || n + 2 > sizeof key) return false;
    key[0] = 'u';
    key[1] = ':';
    memcpy(key + 2, s, n);
    *sg = tcell(r, key, n + 2, 1, l1);
    *pl = tcell(r, key, n + 2, 2, l2);
    return *sg != NULL && *pl != NULL;
}

/* Is the symbol, in small letters, a function word of the lexicon (one with a weak form)? */
static bool function_word(nr *r, const uint8_t *s, size_t n)
{
    uint8_t k[16];

    if (n == 0 || n > sizeof k) return false;
    for (size_t i = 0; i < n; i++) {
        if (!(s[i] >= 'a' && s[i] <= 'z')) return false;
        k[i] = s[i];
    }
    return en_lex_weak(clarus_front_data(r->fe), k, n);
}

/* Unit symbol following a number (NIST SP 811 ch. 9): expands table units (singular after one,
   plural otherwise) when abbreviation expansion is enabled, handling U/V ("per") and superscript
   2/3 ("square"/"cubic"). Spaced tokens that are weak-form function words (e.g. "in") pass as
   words. Returns 1 if handled as a unit, 0 otherwise. */
static int say_unit(nr *r, const uint8_t *s, size_t n, bool one, bool spaced)
{
    const uint8_t *sg, *pl, *sg2, *pl2, *sl;
    size_t l1, l2, m1, m2, slash, end = n;
    int power = 0;

    if (!r->abbrev || n == 0) return 0;
    if (!spaced && n == 1 && s[0] == 'K') return 0;                 /* avoid "4K" -> "four kelvins" */
    if (s[n - 1] == 0xB2 || s[n - 1] == 0xB3) power = s[n - 1] == 0xB2 ? 2 : 3, end = n - 1;
    sl = memchr(s, '/', end);
    slash = sl != NULL ? (size_t)(sl - s) : end;
    if (power != 0 && slash < end) return 0;
    if (!unit_row(r, s, slash, &sg, &l1, &pl, &l2)) return 0;
    if (slash < end && !unit_row(r, s + slash + 1, end - slash - 1, &sg2, &m1, &pl2, &m2)) return 0;
    if (spaced && slash == end && power == 0 && function_word(r, s, slash)) return 0;
    if (power != 0) TRY(put_w(r, power == 2 ? "square" : "cubic"));
    TRY(one ? put_n(r, sg, l1) : put_n(r, pl, l2));
    if (slash < end) {
        TRY(put_w(r, "per"));
        TRY(put_n(r, sg2, m1));
    }
    return 1;
}

/* Is `suf` the ordinal ending of the whole number in d[0..n)? */
static bool right_suffix(const uint8_t *d, size_t n, const uint8_t *suf)
{
    int last = d[n - 1] - '0', tens = n > 1 ? d[n - 2] - '0' : 0;
    const char *want = tens == 1 ? "th" : last == 1 ? "st" : last == 2 ? "nd" : last == 3 ? "rd" : "th";

    return lw(suf[0]) == want[0] && lw(suf[1]) == want[1];
}

static bool is_suffix(const uint8_t *s, size_t n)
{
    return ieq(s, n, "st") || ieq(s, n, "nd") || ieq(s, n, "rd") || ieq(s, n, "th");
}

static bool is_sign_after_number(int b) { return b == '%' || b == 0xB0 || b == 0xA2; }

/* A sign this reader names: one with a row x:HH. */
static bool is_table_sign(nr *r, int b)
{
    char key[5] = { 'x', ':', 0, 0, 0 };
    size_t len;

    hex2(key + 2, (unsigned)b);
    return tcs(r, key, 1, &len) != NULL;
}

static int cmp_decimal(const uint8_t *a, size_t an, const uint8_t *b, size_t bn)
{
    size_t ad = 0, bd = 0;
    int c;

    while (ad < an && a[ad] != '.') ad++;
    while (bd < bn && b[bd] != '.') bd++;
    c = cmp_runs(a, ad, b, bd);
    if (c != 0) return c;
    {
        const uint8_t *af = ad < an ? a + ad + 1 : (const uint8_t *)"";
        const uint8_t *bf = bd < bn ? b + bd + 1 : (const uint8_t *)"";
        size_t afl = ad < an ? an - ad - 1 : 0, bfl = bd < bn ? bn - bd - 1 : 0;

        for (size_t i = 0; i < afl || i < bfl; i++) {
            int da = i < afl ? af[i] : '0';
            int db = i < bfl ? bf[i] : '0';

            if (da != db) return da < db ? -1 : 1;
        }
    }
    return 0;
}

/* What a hyphen between two atoms is (4.10, 4.12, 4.16). */
static int say_hyphen(nr *r, const uint8_t *s, const atom *A, int k, int na, bool last_money, bool has_eq)
{
    const atom *p, *q;

    if (k == 0 || k + 1 >= na) return put_w(r, "dash");
    p = &A[k - 1];
    q = &A[k + 1];
    if (k >= 2 && A[k - 2].k == 'N' && p->k == 'L' && p->len == 1 && lw(s[p->off]) == 'e' && q->k == 'N')
        return put_x(r, '-', X_BETWEEN);                                /* "1e-5": minus */
    if (last_money && !has_eq &&
        ((q->k == 'S' && is_currency_row(r, s[q->off])) || q->k == 'N'))
        return put_w(r, r->gb ? "dash" : "to");                         /* "$10-$20", "$10-20" */
    if (p->k == 'S' && s[p->off] == '%')
        return !has_eq && q->k == 'N' ? put_w(r, "to") : 0;             /* "50%-60%" -> "to" */
    if (p->k == 'L' || q->k == 'L') return 0;                           /* "F-16", "19-inch": the hyphen is lost */
    if (p->k == 'N' && q->k == 'N') {
        int dots = 0, qdots = 0;
        bool word_after = false, pct_after = false;

        for (int j = 0; j < (int)p->len; j++) dots += s[p->off + j] == '.';
        for (int j = 0; j < (int)q->len; j++) qdots += s[q->off + j] == '.';
        for (int j = k + 2; j < na; j++) {
            word_after |= A[j].k == 'L';
            if (A[j].k == 'S') {
                int ch = s[A[j].off];

                if (ch == '%') pct_after = word_after = true;
                else if (ch == 0xB0 || ch == 0xB5 || ch == 0xA2) word_after = true;
            }
        }
        if (!has_eq && dots <= 1 && qdots <= 1 && word_after && (!r->gb || pct_after)) {
            if (dots == 0 && qdots == 0)
                return put_w(r, cmp_runs(s + p->off, p->len, s + q->off, q->len) < 0 ? "to" : "dash");
            return put_w(r, cmp_decimal(s + p->off, p->len, s + q->off, q->len) < 0 ? "to" : "dash");
        }
        if (k >= 2 && A[k - 2].k == 'L') return put_w(r, "dash");
        return dots >= 2 && !has_eq ? put_w(r, "dash") : put_x(r, '-', X_BETWEEN);   /* "1.5-2.5": minus; "1.2.3-1": dash */
    }
    return put_w(r, "dash");
}

/* A unit written against a number (say_unit): the longest run of atoms after atom k that is a unit
   expression -- letters, with a micro or a degree sign before them, and after them a slash and
   more letters or a superscript two or three -- read with the number. 1 and *next past it, or 0
   with nothing written. */
static int tight_unit(nr *r, const uint8_t *s, const atom *A, int k, int na, const uint8_t *lit, size_t ln, int *next)
{
    int ends[4], ne = 0, j = k + 1;
    bool one = ln == 1 && lit[0] == '1';
    size_t save = r->n;

    if (!r->abbrev || j >= na) return 0;
    if (A[j].k == 'S' && (s[A[j].off] == 0xB5 || s[A[j].off] == 0xB0)) j++;
    if (j >= na || A[j].k != 'L') return 0;
    ends[ne++] = j;
    if (j + 2 < na && A[j + 1].k == 'S' && s[A[j + 1].off] == '/') {
        int q = j + 2;

        if (A[q].k == 'S' && s[A[q].off] == 0xB5 && q + 1 < na) q++;
        if (A[q].k == 'L') ends[ne++] = j = q;
    }
    if (j + 1 < na && A[j + 1].k == 'S' && (s[A[j + 1].off] == 0xB2 || s[A[j + 1].off] == 0xB3)) ends[ne++] = j + 1;
    for (int e = ne - 1; e >= 0; e--) {
        size_t from = A[k + 1].off, to = (size_t)A[ends[e]].off + A[ends[e]].len;
        int rc;

        TRY(say_lit(r, lit, ln, 0));
        rc = say_unit(r, s + from, to - from, one, false);
        if (rc < 0) return rc;
        if (rc == 1) {
            *next = ends[e] + 1;
            return 1;
        }
        r->n = save;
    }
    return 0;
}

/* A number and what follows it in its token: a sign, a suffix of letters, a unit written tight. */
static int say_number_atom(nr *r, const uint8_t *s, const atom *A, int k, int na, int *next)
{
    const uint8_t *lit = s + A[k].off;
    size_t ln = A[k].len;
    bool dotted = memchr(lit, '.', ln) != NULL, commaed = memchr(lit, ',', ln) != NULL;
    bool pure = !dotted && !commaed;
    const atom *nx = k + 1 < na ? &A[k + 1] : NULL;
    unsigned fl = pure && ln == 4 ? F_YEAR : 0;

    *next = k + 1;
    if (nx != NULL && nx->k == 'S' && (s[nx->off] == 0xB0 || s[nx->off] == 0xB5)) {
        int rc = tight_unit(r, s, A, k, na, lit, ln, next);

        if (rc != 0) return rc < 0 ? rc : 0;
    }
    if (nx != NULL && nx->k == 'S' && is_sign_after_number(s[nx->off])) {
        int sign = s[nx->off];

        *next = k + 2;
        if (sign == 0xA2) {
            size_t l1, l2;
            const uint8_t *p1 = tcs(r, "k:A2", 1, &l1), *p2 = tcs(r, "k:A2", 2, &l2);

            if (p1 == NULL || p2 == NULL) return CLARUS_E_DATA;
            TRY(say_lit(r, lit, ln, 0));
            return pure && ln == 1 && lit[0] == '1' ? put_n(r, p1, l1) : put_n(r, p2, l2);
        }
        TRY(say_lit(r, lit, ln, 0));
        if (sign == 0xB0) {
            /* the degree sign is a unit of angle: its name beside a number, made plural as the
               number requires; a letter after it that is not a unit of temperature is a letter */
            char key[5] = { 'x', ':', 0, 0, 0 };
            size_t len;
            const uint8_t *p;

            hex2(key + 2, 0xB0);
            if ((p = tcs(r, key, X_BESIDE, &len)) == NULL) return CLARUS_E_DATA;
            TRY(put_counted(r, p, len, pure && ln == 1 && lit[0] == '1'));
            if (k + 2 < na && A[k + 2].k == 'L') {
                *next = k + 3;
                return put_piece(r, s + A[k + 2].off, A[k + 2].len);
            }
            return 0;
        }
        return put_sign(r, sign, true, false);
    }
    if (nx != NULL && nx->k == 'L') {
        const uint8_t *l = s + nx->off;
        size_t ll = nx->len;
        int rc;

        *next = k + 2;
        if (!dotted && (pure || grouped(lit, ln)) && is_suffix(l, ll)) {
            uint8_t dg[24];
            size_t m = 0;

            for (size_t i = 0; i < ln && m < sizeof dg; i++)
                if (lit[i] != ',') dg[m++] = lit[i];
            if (right_suffix(dg, m, l)) return say_run(r, dg, m, F_ORD);
            TRY(say_run(r, dg, m, 0));
            if (ieq(l, ll, "th")) {
                /* a wrong "th" is added to the last word of the number: "one" and "th" (4.6) */
                size_t len = r->n - r->lastpos;
                char w[40];

                if (r->lastkey[0] == 0 || len > 36) return CLARUS_E_STATE;
                memcpy(w, r->out + r->lastpos, len);
                w[len++] = 't';
                w[len++] = 'h';
                r->n = r->lastpos;
                return put_n(r, w, len);
            }
            TRY(put_letter(r, l[0]));
            return put_letter(r, l[1]);
        }
        if (ll == 2 && ampm_of(l, 2) != 0) {                            /* 3pm, 2.30pm (4.9) */
            runs T;

            if (dotted && dotted_time(lit, ln, &T)) {
                TRY(say_time(r, &T, ampm_of(l, 2)));
                return 0;
            }
            if (dotted || commaed) return say_lit(r, lit, ln, 0) == 0 ? put_piece(r, l, ll) : CLARUS_E_STATE;
            TRY(say_lit(r, lit, ln, 0));
            TRY(put_letter(r, lw(l[0])));
            return put_letter(r, 'M');
        }
        if (ieq(l, ll, "s") && pure && ln >= 2 && lit[ln - 1] == '0')
            return say_run(r, lit, ln, fl | F_PLUR);                /* 80s, 1990s, 1500s */
        if ((rc = tight_unit(r, s, A, k, na, lit, ln, next)) != 0) return rc < 0 ? rc : 0;
        TRY(say_lit(r, lit, ln, 0));                                /* a letter after the digits: no pairs */
        return put_piece(r, l, ll);
    }
    if (nx != NULL && nx->k == 'S' && s[nx->off] == '\'' && k + 2 < na && A[k + 2].k == 'L' &&
        ieq(s + A[k + 2].off, A[k + 2].len, "s") && pure) {
        *next = k + 3;
        return say_run(r, lit, ln, fl | F_PLUR);                    /* 1990's */
    }
    return say_lit(r, lit, ln, fl);
}

static const char *money_scale_letter(int c)
{
    switch (lw(c)) {
    case 'k': return "thousand";
    case 'm': return "million";
    case 'b': return "billion";
    case 't': return "trillion";
    default:  return NULL;
    }
}

static int read_general_with(nr *r, const uint8_t *s, size_t n, atom *A)
{
    int na = 0, k = 0;
    bool last_money = false, any_digit = false, has_eq = false;

    TRY(cut_atoms(s, n, A, &na));
    for (int i = 0; i < na; i++) {
        any_digit |= A[i].k == 'N';
        has_eq |= A[i].k == 'S' && s[A[i].off] == '=';
    }
    if (!any_digit) return 0;
    while (k < na) {
        const atom *a = &A[k];
        const uint8_t *t = s + a->off;

        if (a->k == 'L') {
            TRY(put_piece(r, t, a->len));
            k++;
            last_money = false;
            continue;
        }
        if (a->k == 'N') {
            int next = k + 1;

            TRY(say_number_atom(r, s, A, k, na, &next));
            k = next;
            last_money = false;
            continue;
        }
        {
            int b = t[0];
            bool nextN = k + 1 < na && A[k + 1].k == 'N';
            bool signN = k + 2 < na && A[k + 1].k == 'S' && s[A[k + 1].off] == '-' && A[k + 2].k == 'N';

            if (is_currency_row(r, b) && (nextN || signN)) {
                int ni = nextN ? k + 1 : k + 2, used = ni + 1, rc;
                const char *scale = NULL;
                size_t save = r->n;

                if (ni + 1 < na && A[ni + 1].k == 'L' && A[ni + 1].len == 1)
                    scale = money_scale_letter(s[A[ni + 1].off]);
                if (scale != NULL) used = ni + 2;
                rc = ni + 1 < na && A[ni + 1].k == 'L' && scale == NULL
                         ? CLARUS_E_ARG
                         : say_money(r, b, s + A[ni].off, A[ni].len, !nextN, scale, article_before(r));
                if (rc == 0) {
                    k = used;
                    last_money = true;
                    continue;
                }
                if (rc != CLARUS_E_ARG) return rc;
                r->n = save;
            }
            if (b == '-' || b == 0x96 || b == '+') {
                if (b != 0x96 && k == 0 && nextN) {
                    TRY(put_x(r, b, b == '-' ? X_BETWEEN : X_BESIDE));
                } else if (b == '-' && k == 0 && k + 2 < na && A[k + 1].k == 'S' &&
                           is_currency_row(r, s[A[k + 1].off]) && A[k + 2].k == 'N') {
                    TRY(put_x(r, '-', X_BETWEEN));
                } else if (b == '+') {
                    TRY(put_sign(r, b, k > 0 && A[k - 1].k == 'N', nextN));
                } else if (b == 0x96 && (k == 0 || k + 1 >= na)) {
                    TRY(put_sign(r, b, k > 0 && A[k - 1].k == 'N', nextN));
                } else {
                    TRY(say_hyphen(r, s, A, k, na, last_money, has_eq));
                }
            } else if (b == '\'' || b == '"' || b == '(' || b == ')') {
                /* feet and inches, brackets: nothing is said (4.13, 4.12) */
            } else if (b == ',') {
                TRY(put_mark(r, t, 1));
            } else if (b == '.' && k >= 3 && A[k - 1].k == 'L' && A[k - 2].k == 'S' &&
                       s[A[k - 2].off] == '-' && A[k - 3].k == 'N' && nextN) {
                TRY(put_w(r, "point"));
            } else if (is_table_sign(r, b)) {
                TRY(put_sign(r, b, k > 0 && A[k - 1].k == 'N', nextN));
            } else {
                return 0;                                           /* a sign this reader does not know */
            }
            k++;
            last_money = false;
        }
    }
    return 1;
}

static int read_general(nr *r, const uint8_t *s, size_t n)
{
    size_t mark = clarus_scratch_mark();
    atom *A = CLARUS_SCRATCH_NEW(atom, ATOM_MAX);      /* the atoms, on the scratch stack (base/scratch.h) */
    int rc = A != NULL ? read_general_with(r, s, n, A) : CLARUS_E_NOMEM;

    clarus_scratch_release(mark);
    return rc;
}

/* "+1-800-555-1234": read plus, country code, and 10-digit US phone number (non-1 country code gets "dash"). */
static int try_plus_phone(nr *r, const uint8_t *s, size_t n)
{
    runs R;

    if (r->gb || n < 14 || s[0] != '+' || !split_runs(s + 1, n - 1, "-", &R) || R.k != 4) return 0;
    if (R.n[1] != 3 || R.n[2] != 3 || R.n[3] != 4) return 0;
    TRY(put_x(r, '+', X_BESIDE));
    if (R.n[0] == 1 && R.p[0][0] == '1') return say_phone(r, &R) == 0 ? 1 : CLARUS_E_STATE;
    TRY(say_run(r, R.p[0], R.n[0], 0));
    TRY(put_w(r, "dash"));
    R.k = 3;
    R.p[0] = R.p[1]; R.n[0] = R.n[1];
    R.p[1] = R.p[2]; R.n[1] = R.n[2];
    R.p[2] = R.p[3]; R.n[2] = R.n[3];
    return say_phone(r, &R) == 0 ? 1 : CLARUS_E_STATE;
}

static bool is_hex_char(uint8_t c);
static bool is_hex_hash(const uint8_t *s, size_t n);

static bool is_0x_hex(const uint8_t *s, size_t n)
{
    if (n < 3 || s[0] != '0' || (s[1] != 'x' && s[1] != 'X'))
        return false;
    for (size_t i = 2; i < n; i++)
        if (!is_hex_char(s[i]))
            return false;
    return true;
}

static int say_hex_token(nr *r, const uint8_t *s, size_t n)
{
    size_t i = 0;

    if (n >= 3 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        TRY(say_lt20(r, 0));
        TRY(put_letter(r, 'X'));
        i = 2;
    }
    for (; i < n; i++) {
        if (isd(s[i]))
            TRY(say_singly(r, s + i, 1, false));
        else
            TRY(put_letter(r, s[i]));
    }
    return 1;
}

static bool has_code_op(const uint8_t *s, size_t n)
{
    for (size_t i = 0; i + 1 < n; i++) {
        int a = s[i], b = s[i + 1];

        if ((a == '!' && b == '=') || (a == '<' && b == '=') || (a == '>' && b == '=') ||
            (a == '=' && b == '=') || (a == '=' && b == '>') || (a == ':' && b == ':') ||
            (a == '&' && b == '&') || (a == '|' && b == '|') || (a == '-' && b == '='))
            return true;
        if (a == '-' && b == '>' && (i == 0 || s[i - 1] != '-'))
            return true;
    }
    return false;
}

/* ---- the reading of one body ---------------------------------------------------------------- */

static int read_body(nr *r, const uint8_t *s, size_t n)
{
    bool digits = false, colon = false, slash_only = true, hyph_only = true;
    int rc;

    if (n == 0 || n > BODY_MAX) return 0;
    if (has_code_op(s, n)) return 0;
    if ((rc = try_roman(r, s, n)) != 0) return rc;
    for (size_t i = 0; i < n; i++) {
        digits |= isd(s[i]);
        colon |= s[i] == ':';
        slash_only &= isd(s[i]) || s[i] == '/';
        hyph_only &= isd(s[i]) || s[i] == '-' || s[i] == 0x96 || s[i] == 0x97;
    }
    if (!digits) return 0;
    if (is_0x_hex(s, n) || is_hex_hash(s, n)) return say_hex_token(r, s, n);
    if ((rc = try_plus_phone(r, s, n)) != 0) return rc;
    if (colon) return try_colon(r, s, n);
    if (slash_only && memchr(s, '/', n) != NULL && (rc = try_slash(r, s, n)) != 0) return rc;
    if (hyph_only && (rc = try_hyphen(r, s, n)) != 0) return rc;
    return read_general(r, s, n);
}

/* ---- readings of several tokens ------------------------------------------------------------- */

/* The i-th token after the one being read (1 to 3), or the one before it (-1). */
static const clarus_tok *lk(nr *r, int i)
{
    if (i == -1) {
        if (r->look == NULL) return NULL;
        if (r->have_prev == 0) r->have_prev = r->look(r->lctx, -1, &r->prev) ? 1 : -1;
        return r->have_prev > 0 ? &r->prev : NULL;
    }
    if (i < 1 || i > 3 || r->look == NULL) return NULL;
    while (r->have < (unsigned)i) {
        if (!r->look(r->lctx, (int)r->have + 1, &r->win[r->have])) return NULL;
        r->have++;
    }
    return &r->win[i - 1];
}

/* A token that is one number: digits, groups of digits with commas, or a decimal. */
static bool is_numeric_token(const clarus_tok *t, bool *pure)
{
    bool dec = false;

    if (t->body == 0 || t->body > 40) return false;
    *pure = all_digits(t->s, t->body);
    if (*pure) return true;
    for (size_t i = 0; i < t->body; i++) {
        if (t->s[i] == '.') dec = true;
        else if (!isd(t->s[i]) && t->s[i] != ',') return false;
    }
    return dec || grouped(t->s, t->body);
}

/* Emit trailing punctuation of a consumed subsequent token; dotted "p.m."/"Jan." stops stay silent
   before tokens that do not begin a new sentence. */
static int put_tail(nr *r, const clarus_tok *t, unsigned at, bool strip_stop)
{
    const uint8_t *m = t->s + t->body;
    size_t n = t->len - t->body;

    if (strip_stop && n > 0 && m[0] == '.' && lk(r, at + 1) != NULL) {
        /* retain trailing dot on dotted `p.m.` only when `en_sentence_end` opens a sentence */
        const clarus_tok *next = lk(r, at + 1);

        if (en_sentence_end(r->fe, t, next) == CLARUS_SE_NO) m++, n--;
    }
    return n > 0 ? put_mark(r, m, n) : 0;
}

/* A month by name: its name in full, and whether the token was an abbreviation. */
static bool month_of(nr *r, const uint8_t *s, size_t n, bool full_only, bool capital, const uint8_t **name,
                     size_t *nl, bool *abbr)
{
    uint8_t key[16] = { 'm', ':' };
    const uint8_t *kind;
    size_t l = 0;

    if (n == 0 || n > 9) return false;
    for (size_t i = 0; i < n; i++)
        if (!isl(s[i])) return false;
    if (capital && !(s[0] >= 'A' && s[0] <= 'Z')) return false;
    for (size_t i = 0; i < n; i++) {
        if (capital && i > 0 && s[i] >= 'A' && s[i] <= 'Z') return false;
        key[2 + i] = (uint8_t)lw(s[i]);
    }
    *name = tcell(r, key, n + 2, 2, nl);
    kind = tcell(r, key, n + 2, 3, &l);
    if (*name == NULL || kind == NULL) return false;
    *abbr = !(l == 4 && memcmp(kind, "full", 4) == 0);
    return !(full_only && *abbr);
}

static bool day_of(const uint8_t *s, size_t n, unsigned *v)
{
    if (n < 1 || n > 2 || !all_digits(s, n) || s[0] == '0') return false;
    *v = (unsigned)value_of(s, n);
    return *v >= 1 && *v <= 31;
}

/* A month's name and a day: "January 5" (4.8). */
static int w_month(nr *r, const clarus_tok *t)
{
    const uint8_t *name;
    size_t nl;
    bool abbr;
    const clarus_tok *d;
    unsigned day;

    if (!month_of(r, t->s, t->body, true, false, &name, &nl, &abbr)) return 0;
    if ((d = lk(r, 1)) == NULL) return 0;
    {
        runs D;

        /* "February 25-26": ordinal days separated by "to" */
        if (!r->gb && split_runs(d->s, d->body, "-", &D) && D.k == 2 && day_of(D.p[0], D.n[0], &day) &&
            day_of(D.p[1], D.n[1], &day)) {
            TRY(put_n(r, name, nl));
            TRY(say_run(r, D.p[0], D.n[0], F_ORD));
            TRY(put_w(r, "to"));
            TRY(say_run(r, D.p[1], D.n[1], F_ORD));
            TRY(put_tail(r, d, 1, false));
            r->used = 2;
            return 1;
        }
    }
    if (!day_of(d->s, d->body, &day)) return 0;
    if (r->gb) {
        const clarus_tok *y = d->len - d->body == 1 && d->s[d->body] == ',' ? lk(r, 2) : NULL;

        if (y == NULL || y->body == 0 || !isd(y->s[0])) return 0;
        TRY(put_n(r, name, nl));
        TRY(put_w(r, "the"));
    } else {
        TRY(put_n(r, name, nl));
    }
    TRY(say_run(r, d->s, d->body, F_ORD));
    TRY(put_tail(r, d, 1, false));
    r->used = 2;
    return 1;
}

/* A day followed by a month name in US English ("4 July" -> "July fourth"). */
static int w_daymonth(nr *r, const clarus_tok *t)
{
    const uint8_t *name;
    size_t nl;
    bool abbr;
    const clarus_tok *m;
    unsigned day;

    if (r->gb || !day_of(t->s, t->body, &day)) return 0;
    if ((m = lk(r, 1)) == NULL || !month_of(r, m->s, m->body, false, true, &name, &nl, &abbr)) return 0;
    TRY(put_n(r, name, nl));
    TRY(say_run(r, t->s, t->body, F_ORD));
    TRY(put_tail(r, m, 1, abbr));
    r->used = 2;
    return 1;
}

static bool is_ampm_token(const clarus_tok *t, int *which, bool *dotted)
{
    const uint8_t *s = t->s;
    size_t n = t->body;

    *dotted = false;
    if (n == 2 && ampm_of(s, 2) != 0) return *which = ampm_of(s, 2), true;
    if (n == 3 && s[1] == '.' && lw(s[2]) == 'm' && (lw(s[0]) == 'a' || lw(s[0]) == 'p')) {
        *dotted = true;
        return *which = lw(s[0]) == 'a' ? 1 : 2, true;
    }
    return false;
}

/* Standalone hyphen preceding a numeric token (e.g. "- 5") emits "dash". */
static int w_dash(nr *r, const clarus_tok *t)
{
    const clarus_tok *a;
    bool pure;

    if (t->body != 1 || t->s[0] != '-' || (a = lk(r, 1)) == NULL || !is_numeric_token(a, &pure)) return 0;
    TRY(put_w(r, "dash"));
    return 1;
}

static bool degree_unit_token(const clarus_tok *a)
{
    if (a == NULL || a->len == 0 || a->s[0] != 0xB0) return false;
    if (a->body <= 1) return true;
    for (size_t i = 1; i < a->body; i++)
        if (!isl(a->s[i])) return false;
    return true;
}

static bool signed_numeric_token(const clarus_tok *t, bool *pure)
{
    clarus_tok sub;

    if (t->body >= 2 && t->s[0] == '-') {
        sub = *t;
        sub.s++;
        sub.body--;
        sub.len--;
        return is_numeric_token(&sub, pure);
    }
    return is_numeric_token(t, pure);
}

static int say_spaced_degree(nr *r, const clarus_tok *t, const clarus_tok *a, bool one)
{
    char key[5] = { 'x', ':', 0, 0, 0 };
    size_t len = 0;
    const uint8_t *p;

    if (r->abbrev && a->body > 1) {
        size_t save = r->n;
        int rc;

        TRY(read_body(r, t->s, t->body) == 1 ? 0 : CLARUS_E_ARG);
        rc = say_unit(r, a->s, a->body, one, true);
        if (rc < 0) return rc;
        if (rc == 1) {
            TRY(put_tail(r, a, 1, false));
            r->used = 2;
            return 1;
        }
        r->n = save;
    }
    hex2(key + 2, 0xB0);
    if ((p = tcs(r, key, X_BESIDE, &len)) == NULL) return CLARUS_E_DATA;
    TRY(read_body(r, t->s, t->body) == 1 ? 0 : CLARUS_E_ARG);
    TRY(put_counted(r, p, len, one));
    if (a->body > 1) TRY(put_piece(r, a->s + 1, a->body - 1));
    if (a->body == 0) {
        if (a->len > 1) TRY(put_mark(r, a->s + 1, a->len - 1));
    } else {
        TRY(put_tail(r, a, 1, false));
    }
    r->used = 2;
    return 1;
}

static int w_number(nr *r, const clarus_tok *t)
{
    bool pure;
    const clarus_tok *a, *b;
    int which = 0;
    bool dotted;
    runs R;

    if (!is_numeric_token(t, &pure)) {
        /* a time, "7:45", takes an A M or a P M after it */
        runs T;
        int rc;

        if (signed_numeric_token(t, &pure) && (a = lk(r, 1)) != NULL && degree_unit_token(a))
            return say_spaced_degree(r, t, a, false);
        if (memchr(t->s, ':', t->body) == NULL || !split_runs(t->s, t->body, ":", &T) || (a = lk(r, 1)) == NULL ||
            !is_ampm_token(a, &which, &dotted))
            return 0;
        rc = say_time(r, &T, which);
        if (rc == CLARUS_E_ARG) return 0;
        TRY(rc);
        TRY(put_tail(r, a, 1, dotted));
        r->used = 2;
        return 1;
    }
    if ((a = lk(r, 1)) == NULL) return 0;
    if (is_ampm_token(a, &which, &dotted)) {
        runs T;

        if (dotted_time(t->s, t->body, &T)) {
            TRY(say_time(r, &T, which));
            TRY(put_tail(r, a, 1, dotted));
            r->used = 2;
            return 1;
        }
        TRY(read_body(r, t->s, t->body) == 1 ? 0 : CLARUS_E_ARG);
        TRY(put_letter(r, which == 1 ? 'A' : 'P'));
        TRY(put_letter(r, 'M'));
        TRY(put_tail(r, a, 1, dotted));
        r->used = 2;
        return 1;
    }
    if (pure && t->s[0] != '0' && split_runs(a->s, a->body, "/", &R) && fraction_ok(&R)) {
        TRY(say_run(r, t->s, t->body, 0));
        TRY(put_w(r, "and"));
        TRY(say_fraction(r, &R));
        TRY(put_tail(r, a, 1, false));
        r->used = 2;
        return 1;
    }
    if (a->body == 1 && a->len == 1 && (a->s[0] == '-' || a->s[0] == '/' || a->s[0] == '*') &&
        (b = lk(r, 2)) != NULL && is_numeric_token(b, &pure)) {
        TRY(read_body(r, t->s, t->body) == 1 ? 0 : CLARUS_E_ARG);
        TRY(a->s[0] == '-' ? put_x(r, '-', X_BETWEEN) : put_x(r, a->s[0], X_BETWEEN));
        TRY(read_body(r, b->s, b->body) == 1 ? 0 : CLARUS_E_ARG);
        TRY(put_tail(r, b, 2, false));
        r->used = 3;
        return 1;
    }
    if (degree_unit_token(a))
        return say_spaced_degree(r, t, a, pure && t->body == 1 && t->s[0] == '1');
    if (r->abbrev && a->body > 0) {
        /* a unit symbol after a space (say_unit) */
        bool one = t->body == 1 && t->s[0] == '1';
        const uint8_t *m = a->s + a->body;
        size_t mn = a->len - a->body;
        int rc;

        TRY(read_body(r, t->s, t->body) == 1 ? 0 : CLARUS_E_ARG);
        if ((rc = say_unit(r, a->s, a->body, one, true)) != 1) return rc < 0 ? rc : 0;
        if (mn > 0 && m[0] == '.') {
            const clarus_tok *nx = lk(r, 2);

            if (nx != NULL && nx->len > 0 && !(nx->s[0] >= 'A' && nx->s[0] <= 'Z'))
                m++, mn--;
        }
        if (mn > 0) TRY(put_mark(r, m, mn));
        r->used = 2;
        return 1;
    }
    return 0;
}

/* "$1 million": an amount of money and a scale word after it. */
static int w_money(nr *r, const clarus_tok *t)
{
    static const char *const scales[] = { "thousand", "million", "billion", "trillion" };
    const clarus_tok *a;
    const char *sc = NULL;
    bool neg = false;
    const uint8_t *s = t->s;
    size_t n = t->body;
    int cur, rc;

    if (n >= 3 && s[0] == '-' && is_currency_row(r, s[1])) neg = true, s++, n--;
    if (n < 2 || !is_currency_row(r, s[0]) || (a = lk(r, 1)) == NULL) return 0;
    cur = s[0];
    for (int i = 0; i < 4 && sc == NULL; i++)
        if (ieq(a->s, a->body, scales[i])) sc = scales[i];
    if (sc == NULL) return 0;
    if (s[1] == '-') neg = true, s++, n--;
    if (n < 2) return 0;
    rc = say_money(r, cur, s + 1, n - 1, neg, sc, article_before(r));
    if (rc == CLARUS_E_ARG) return 0;
    TRY(rc);
    TRY(put_tail(r, a, 1, false));
    r->used = 2;
    return 1;
}

/* "(914) 555-1234" */
static int w_phone(nr *r, const clarus_tok *t)
{
    const clarus_tok *a;
    runs R;

    if (r->gb || t->body != 5 || t->s[0] != '(' || t->s[4] != ')' || !all_digits(t->s + 1, 3)) return 0;
    if ((a = lk(r, 1)) == NULL || !split_runs(a->s, a->body, "-", &R) || R.k != 2 || R.n[0] != 3 || R.n[1] != 4)
        return 0;
    TRY(say_singly(r, t->s + 1, 3, true));
    TRY(put_pause(r));
    TRY(say_singly(r, R.p[0], 3, true));
    TRY(put_pause(r));
    TRY(say_singly(r, R.p[1], 4, true));
    TRY(put_tail(r, a, 1, false));
    r->used = 2;
    return 1;
}

static int win_forms(nr *r, const clarus_tok *t)
{
    int rc;

    if (t->len != t->body || r->look == NULL) return 0;
    if ((rc = w_month(r, t)) != 0) return rc;
    r->n = 0;
    if ((rc = w_daymonth(r, t)) != 0) return rc;
    r->n = 0;
    if ((rc = w_phone(r, t)) != 0) return rc;
    r->n = 0;
    if ((rc = w_money(r, t)) != 0) return rc;
    r->n = 0;
    if ((rc = w_number(r, t)) != 0) return rc;
    r->n = 0;
    return w_dash(r, t);
}

/* ---- handing the reading over --------------------------------------------------------------- */

static int mark_kind(const uint8_t *p, size_t n)
{
    bool strong = false, semi = false, dots = n > 0;

    for (size_t i = 0; i < n; i++) {
        if (p[i] != '.') dots = false;
        if (p[i] == '.' || p[i] == '?' || p[i] == '!' || p[i] == ':') strong = true;
        else if (p[i] == ';') semi = true;
    }
    if (dots && n >= 2) return CLARUS_BK_COMMA;
    return strong ? CLARUS_BK_SENTENCE : semi ? CLARUS_BK_SEMICOLON : CLARUS_BK_COMMA;
}

static bool is_hex_char(uint8_t c)
{
    int l = lw(c);

    return isd(c) || (l >= 'a' && l <= 'f');
}

/* True for alphanumeric tokens (>= 6 chars) composed solely of hex digits with at least
   two transitions between digit runs and hex-letter runs (e.g. git commit hashes),
   excluding single-'e' scientific notation like "1000e5". */
static bool is_hex_hash(const uint8_t *s, size_t n)
{
    int trans = 0, letters = 0;
    bool only_e = true;

    if (n < 6 || !is_hex_char(s[0]))
        return false;
    if (!isd(s[0])) {
        letters++;
        if (lw(s[0]) != 'e') only_e = false;
    }
    for (size_t i = 1; i < n; i++) {
        if (!is_hex_char(s[i]))
            return false;
        if (!isd(s[i])) {
            letters++;
            if (lw(s[i]) != 'e') only_e = false;
        }
        if (isd(s[i]) != isd(s[i - 1]))
            trans++;
    }
    if (trans == 2 && letters == 1 && only_e)
        return false;
    return trans >= 2;
}

static int flush(nr *r)
{
    size_t i = 0;

    while (i < r->n) {
        size_t j = i;
        const uint8_t *w;
        int rc = 0;

        while (j < r->n && r->out[j] != ' ') j++;
        w = (const uint8_t *)r->out + i;
        if (w[0] == 3) {
            rc = clarus_front_emit_break_text(r->fe, CLARUS_BK_PREDICTED, PHONE_PAUSE_MS, NULL, "-");
        } else if (w[0] == 1) {
            char m[5];
            size_t k = j - i - 1;

            if (k > 4) k = 4;
            memcpy(m, w + 1, k);
            m[k] = 0;
            rc = clarus_front_emit_break(r->fe, mark_kind(w + 1, k), CLARUS_MS_MODEL, m);
        } else if (w[0] == 2) {
            clarus_tok pt;
            const clarus_langdata *d = clarus_front_data(r->fe);
            const clarus_text_state *ts = clarus_front_state(r->fe);
            uint8_t low[BODY_MAX + 2];
            size_t len = j - i - 1;
            bool hex_hash = r->tok != NULL && is_hex_hash(r->tok->s, r->tok->body);

            memset(&pt, 0, sizeof pt);
            pt.s = w + 1;
            pt.len = pt.body = (uint32_t)len;
            pt.src_off = r->tok->src_off;
            pt.flags = r->tok->flags | CLARUS_TK_REPLACED;
            if (!hex_hash) {
                rc = en_try_abbrev(r->fe, &pt);
                if (rc == CLARUS_E_NOSYS) rc = 0;
                if (rc == 0) {
                    rc = en_main_fallback(r->fe, &pt);
                    if (rc == CLARUS_E_NOSYS) rc = 0;
                }
            }
            if (rc == 0) {
                for (size_t k = 0; k < len; k++) low[k] = (uint8_t)lw(w[1 + k]);
                if (hex_hash ||
                    (len == 2 &&
                     (r->tok->body > 3 ||
                      (ts != NULL && ts->builtin_dict != 0 && clarus_lex_words(d) > 0 &&
                       !clarus_lex_has(d, low, 2))))) {
                    for (size_t k = 0; k < len && rc >= 0; k++)
                        rc = low[k] == 'a'
                                 ? clarus_front_emit_word(r->fe, (const uint8_t *)"ay", 2, CLARUS_EW_LETTER)
                                 : clarus_front_emit_word(r->fe, &low[k], 1, CLARUS_EW_LETTER | CLARUS_EW_NO_ROOT);
                } else {
                    rc = clarus_front_emit_word(r->fe, low, len, 0);
                }
            }
        } else if (j - i == 1 && w[0] >= 'A' && w[0] <= 'Z') {
            uint8_t c = (uint8_t)(w[0] + 32);

            rc = clarus_front_emit_word(r->fe, &c, 1, CLARUS_EW_LETTER | CLARUS_EW_NO_ROOT);
        } else {
            rc = clarus_front_emit_word(r->fe, w, j - i, 0);
        }
        if (rc < 0) return rc;
        i = j + 1;
    }
    return 0;
}

static void nr_init(nr *r, clarus_front *fe, const clarus_tok *tok, en_look_fn look, void *lctx)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const clarus_text_state *ts = clarus_front_state(fe);
    const clarus_pk_dirent *ent = d != NULL ? clarus_pack_find(&d->pack, "table/num") : NULL;

    memset(r, 0, offsetof(nr, out));
    r->fe = fe;
    r->tok = tok;
    r->gb = en_dialect_of(fe) == EN_GB;
    r->abbrev = ts != NULL && ts->abbreviations != 0;
    r->year_mode = ts != NULL && ts->number_mode != 0;
    r->look = look;
    r->lctx = lctx;
    r->used = 1;
    if (ent != NULL && ent->size >= sizeof(clarus_pk_table)) {
        r->tab = clarus_pack_data(&d->pack, ent);
        r->tabsz = ent->size;
    }
}

int en_num_ready(const clarus_langdata *d)
{
    const clarus_pk_dirent *ent = d != NULL ? clarus_pack_find(&d->pack, "table/num") : NULL;

    return ent != NULL && ent->size >= sizeof(clarus_pk_table) ? 0 : CLARUS_E_DATA;
}

/* en_num_read with its reader `r` (and the reading it builds) on the scratch stack. */
static int num_read_with(clarus_front *fe, const clarus_tok *tok, en_look_fn look, void *lctx,
                         unsigned *used, nr *r)
{
    int rc;

    nr_init(r, fe, tok, look, lctx);
    if (r->tab == NULL) return 0;
    rc = win_forms(r, tok);
    if (rc == 0) {
        r->n = 0;
        r->lastkey[0] = 0;
        rc = read_body(r, tok->s, tok->body);
    }
    if (rc == CLARUS_E_LIMIT || rc == CLARUS_E_ARG || rc == CLARUS_E_STATE) return 0;
    if (rc <= 0) return rc;
    if (r->n == 0) return 0;
    if ((rc = flush(r)) < 0) return rc;
    *used = r->used;
    return 1;
}

int en_num_read(clarus_front *fe, const clarus_tok *tok, en_look_fn look, void *lctx, unsigned *used)
{
    size_t mark;
    nr *r;
    int rc;

    *used = 1;
    if (fe == NULL || tok == NULL || tok->s == NULL || tok->body == 0 || tok->body > BODY_MAX) return 0;
    mark = clarus_scratch_mark();
    r = CLARUS_SCRATCH_NEW(nr, 1);
    rc = r != NULL ? num_read_with(fe, tok, look, lctx, used, r) : CLARUS_E_NOMEM;
    clarus_scratch_release(mark);
    return rc;
}

/* Clang supports weak hooks even on UEFI, where it also defines _MSC_VER. The Linux kernel has
   none: a weak reference is reached through the GOT, whose relocations the module loader of arm64
   refuses, and text/front.c is in every kernel build. */
#if (defined(__GNUC__) || defined(__clang__)) && !defined(__KERNEL__)
extern int clarus_front_peek(const clarus_front *fe, int i, clarus_tok *out) __attribute__((weak));
extern int clarus_front_consume(clarus_front *fe, unsigned n) __attribute__((weak));
#  define FRONT_HOOK(f) ((f) != NULL)
#else
#  define FRONT_HOOK(f) true
#endif

static int prod_look(void *ctx, int i, clarus_tok *out)
{
    return FRONT_HOOK(clarus_front_peek) ? clarus_front_peek((const clarus_front *)ctx, i, out) : 0;
}

int en_try_number(clarus_front *fe, const clarus_tok *tok)
{
    unsigned used;
    int rc = en_num_read(fe, tok, prod_look, fe, &used);

    if (rc > 0 && used > 1 && FRONT_HOOK(clarus_front_consume)) {
        int c = clarus_front_consume(fe, used - 1);

        if (c < 0) return c;
    }
    return rc;
}

/* ---- the bracketed readers (2.12) ----------------------------------------------------------- */

static int say_dates(nr *r, int kind, const uint8_t *s, size_t n)
{
    static const struct { int kind; const char *order; } D[] = {
        { CLARUS_SA_DATE_MDY, "mdy" }, { CLARUS_SA_DATE_DMY, "dmy" }, { CLARUS_SA_DATE_YMD, "ymd" }, { CLARUS_SA_DATE_YDM, "ydm" },
        { CLARUS_SA_DATE_MY, "my" },   { CLARUS_SA_DATE_YM, "ym" },   { CLARUS_SA_DATE_MD, "md" },   { CLARUS_SA_DATE_DM, "dm" },
        { CLARUS_SA_DATE_D, "d" },     { CLARUS_SA_DATE_M, "m" },     { CLARUS_SA_DATE_Y, "y" }
    };
    const char *ord = NULL;
    const uint8_t *mo = NULL, *da = NULL, *ye = NULL;
    size_t mn = 0, dn = 0, yn = 0;
    runs R;

    for (size_t q = 0; q < sizeof D / sizeof D[0]; q++)
        if (D[q].kind == kind) ord = D[q].order;
    if (ord == NULL) return CLARUS_E_NOSYS;
    if (strlen(ord) == 1) {
        if (!all_digits(s, n)) return CLARUS_E_ARG;
        R.k = 1;
        R.p[0] = s;
        R.n[0] = n;
    } else if (!split_runs(s, n, "/-", &R) || (size_t)R.k != strlen(ord)) {
        return CLARUS_E_ARG;
    }
    for (int q = 0; q < R.k; q++) {
        if (ord[q] == 'm') mo = R.p[q], mn = R.n[q];
        else if (ord[q] == 'd') da = R.p[q], dn = R.n[q];
        else ye = R.p[q], yn = R.n[q];
    }
    if (mo != NULL) {
        unsigned m = mn <= 2 ? (unsigned)value_of(mo, mn) : 0;
        char key[5] = { 'n', ':', 0, 0, 0 };
        size_t len;
        const uint8_t *name;

        if (m < 1 || m > 12) return CLARUS_E_ARG;
        if (m >= 10) key[2] = '1', key[3] = (char)('0' + m - 10);
        else key[2] = (char)('0' + m);
        name = tcs(r, key, 1, &len);
        if (name == NULL) return CLARUS_E_DATA;
        TRY(put_n(r, name, len));
    }
    if (da != NULL) {
        if (dn > 2) return CLARUS_E_ARG;
        if (mo == NULL && ye == NULL) TRY(say_value(r, da, dn));
        else TRY(say_ord_value(r, da, dn));
    }
    if (ye != NULL) {
        uint8_t y4[4];

        if (yn != 2 && yn != 4) return CLARUS_E_ARG;
        if (yn == 2) {                      /* 00..29 -> 2000..2029; 30..99 -> 1930..1999 */
            memcpy(y4, ye[0] < '3' ? "20" : "19", 2);
            memcpy(y4 + 2, ye, 2);
            TRY(say_year(r, y4));
        } else {
            TRY(say_year(r, ye));
        }
    }
    return 0;
}

static int say_as_body(nr *r, int kind, const uint8_t *s, size_t n)
{
    runs R;

    switch (kind) {
    case CLARUS_SA_ORD:
        if (!all_digits(s, n) || n > 18) return CLARUS_E_ARG;
        return say_run(r, s, n, F_ORD);
    case CLARUS_SA_CARD:
        if (all_digits(s, n)) return n > 18 ? CLARUS_E_ARG : say_run(r, s, n, 0);
        if (grouped(s, n)) {
            uint8_t d[24];
            size_t m = 0;

            for (size_t i = 0; i < n && m < sizeof d; i++)
                if (s[i] != ',') d[m++] = s[i];
            if (m > 18 || d[0] == '0') return CLARUS_E_ARG;
            return say_cardinal(r, value_of(d, m), F_COMMAS);
        }
        return CLARUS_E_ARG;
    case CLARUS_SA_TEL:
    case CLARUS_SA_TELPUNC: {
        bool any = false;

        for (size_t i = 0; i < n; i++) {
            if (isd(s[i])) {
                TRY(say_singly(r, s + i, 1, true));
                any = true;
            } else if (kind == CLARUS_SA_TELPUNC) {
                if (s[i] == '-') TRY(put_w(r, "dash"));
                else if (s[i] == '(' || s[i] == ')') TRY(put_x(r, s[i], X_NAME));
                else if (s[i] == '+') TRY(put_x(r, '+', X_BESIDE));
            }
        }
        return any ? 0 : CLARUS_E_ARG;
    }
    case CLARUS_SA_CUR: {
        size_t b = 0, e = n;
        bool neg = false;
        int cur = 0;

        while (b < e && (s[b] == '(' || s[b] == ' ')) b++;
        while (e > b && (s[e - 1] == ')' || s[e - 1] == ' ')) e--;
        if (b < e && s[b] == '-') neg = true, b++;
        if (b < e && is_currency_row(r, s[b])) cur = s[b++];
        if (b < e && s[b] == '-') neg = true, b++;
        /* an amount without a sign is in the currency of the dialect's country: the dollar sign's
           row in US English, the pound sign's in British English */
        if (cur == 0) cur = r->gb ? 0xA3 : '$';
        return say_money(r, cur, s + b, e - b, neg, NULL, false);
    }
    case CLARUS_SA_BOOL:
        if (ieq(s, n, "true")) return put_w(r, "yes");
        if (ieq(s, n, "false")) return put_w(r, "no");
        if (n == 1 && (s[0] == '0' || s[0] == '1')) return say_singly(r, s, 1, false);
        return CLARUS_E_ARG;
    case CLARUS_SA_TIME: {
        int ampm = 0;
        size_t m = n;

        while (m > 0 && s[m - 1] == ' ') m--;
        if (m > 2 && isl(s[m - 1]) && isl(s[m - 2])) {
            ampm = ampm_of(s + m - 2, 2);
            if (ampm == 0) return CLARUS_E_ARG;
            m -= 2;
        }
        if (!split_runs(s, m, ":", &R)) return CLARUS_E_ARG;
        return say_time(r, &R, ampm);
    }
    default:
        return say_dates(r, kind, s, n);
    }
}

/* en_say_as with its reader `r` on the scratch stack. */
static int say_as_with(clarus_front *fe, int kind, const uint8_t *txt, size_t n, nr *r)
{
    clarus_tok self;
    int rc;

    memset(&self, 0, sizeof self);
    self.s = txt;
    self.len = self.body = (uint32_t)n;
    nr_init(r, fe, &self, NULL, NULL);
    if (r->tab == NULL) return CLARUS_E_NOSYS;
    rc = say_as_body(r, kind, txt, n);
    if (rc == CLARUS_E_ARG || rc == CLARUS_E_STATE || rc == CLARUS_E_LIMIT) return CLARUS_E_NOSYS;
    if (rc < 0) return rc;
    if (r->n == 0) return CLARUS_E_NOSYS;
    return flush(r);
}

int en_say_as(clarus_front *fe, int kind, const uint8_t *txt, size_t n)
{
    size_t mark;
    nr *r;
    int rc;

    if (fe == NULL || txt == NULL || n == 0 || n > BODY_MAX) return CLARUS_E_NOSYS;
    mark = clarus_scratch_mark();
    r = CLARUS_SCRATCH_NEW(nr, 1);
    rc = r != NULL ? say_as_with(fe, kind, txt, n, r) : CLARUS_E_NOMEM;
    clarus_scratch_release(mark);
    return rc;
}
