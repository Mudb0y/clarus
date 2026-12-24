/*
 * lang/pt/src/num.c -- Brazilian Portuguese number reader: cardinals, separators, decimals,
 * ordinals, signed numbers, percent and degree signs, digit sequences, and shared helpers for
 * dates, times, and currency (numfmt.c).
 *
 * Number words come from CLDR (lang/ptbr/data/text-num.tsv): cem for 100 and cento before e, e
 * between hundreds and tens, mil for 1000, singular/plural scale words (milhão, etc.), and e after
 * a scale word before values under 100 or exact hundreds (spellout-cardinal-masculine-with-e).
 * The final sub-1000 group agrees in gender with the following noun (-a/-as or -dade/-agem endings).
 */
#include <string.h>

#include "base/scratch.h"
#include "lang/langdata.h"
#include "pack/schema.h"
#include "pt.h"
#include "pt_int.h"
#include "text/dict.h"

enum { C_MASC = 1, C_FEM, C_OMASC, C_OFEM };

void pt_nc_add(pt_nc *c, const char *s, size_t n)
{
    if (c->err == 0 && n != 0)
        c->err = clarus_buf_append(c->out, s, n);
}

void pt_nc_z(pt_nc *c, const char *s) { pt_nc_add(c, s, strlen(s)); }

/* The word of key `k` (such as "n:20") in column `col`; falls back to the masculine cardinal. */
static void word(pt_nc *c, const char *k, int col)
{
    size_t len = 0;
    int row = clarus_pk_table_find(c->t, c->size, (const uint8_t *)k, strlen(k));
    const uint8_t *f;

    if (row < 0)
        return;
    f = clarus_pk_table_cell(c->t, c->size, (uint32_t)row, (uint32_t)col, &len);
    if ((f == NULL || len == 0 || (len == 1 && f[0] == '-')) && col != C_MASC)
        f = clarus_pk_table_cell(c->t, c->size, (uint32_t)row, C_MASC, &len);
    if (f != NULL && !(len == 1 && f[0] == '-'))
        pt_nc_add(c, (const char *)f, len);
}

static void nword(pt_nc *c, unsigned n, int col)
{
    char k[16];
    unsigned i = 0, v = n;
    char r[12];

    memcpy(k, "n:", 2);
    do { r[i++] = (char)('0' + v % 10); v /= 10; } while (v != 0);
    for (unsigned j = 0; j < i; j++)
        k[2 + j] = r[i - 1 - j];
    k[2 + i] = 0;
    word(c, k, col);
}

static void sword(pt_nc *c, unsigned long long scale, int col)
{
    char k[24];
    char *p = k + sizeof k;

    *--p = 0;
    do {
        uint64_t q = clarus_udiv64(scale, 10);
        *--p = (char)('0' + (scale - 10 * q));
        scale = q;
    } while (scale);
    *--p = ':';
    *--p = 's';
    word(c, p, col);
}

/* v in 1..99 */
static void two(pt_nc *c, unsigned v, bool fem)
{
    if (v < 20) {
        nword(c, v, fem ? C_FEM : C_MASC);
        return;
    }
    nword(c, v / 10 * 10, C_MASC);
    if (v % 10 != 0) {
        pt_nc_z(c, " e ");
        nword(c, v % 10, fem ? C_FEM : C_MASC);
    }
}

/* v in 1..999 */
static void small(pt_nc *c, unsigned v, bool fem)
{
    if (v >= 100) {
        unsigned h = v / 100 * 100;

        if (v == 100)
            nword(c, 100, C_MASC);
        else if (v % 100 == 0 || h != 100)
            nword(c, h, fem ? C_FEM : C_MASC);
        else
            nword(c, 101, C_MASC);
        v %= 100;
        if (v != 0)
            pt_nc_z(c, " e ");
    }
    if (v != 0)
        two(c, v, fem);
}

void pt_nc_card(pt_nc *c, unsigned long long v, bool fem)
{
    static const unsigned long long S[] = { 1000000000000000ull, 1000000000000ull, 1000000000ull, 1000000ull, 1000ull };

    if (v == 0) {
        nword(c, 0, C_MASC);
        return;
    }
    if (v < 1000) {
        small(c, (unsigned)v, fem);
        return;
    }
    for (unsigned i = 0; i < sizeof S / sizeof S[0]; i++) {
        unsigned long long q, r;

        if (v < S[i])
            continue;
        q = clarus_udiv64(v, S[i]);
        r = clarus_umod64(v, S[i]);
        if (S[i] == 1000 && q == 1) {
            sword(c, 1000, C_MASC);
        } else {
            pt_nc_card(c, q, false);
            pt_nc_z(c, " ");
            sword(c, S[i], q == 1 ? C_MASC : C_FEM);        /* the singular, or the plural */
        }
        if (r != 0) {
            pt_nc_z(c, r < 100 || clarus_umod64(r, 100) == 0 ? " e " : " ");
            pt_nc_card(c, r, fem);
        }
        return;
    }
}

void pt_nc_digits(pt_nc *c, const uint8_t *s, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (i != 0)
            pt_nc_z(c, " ");
        nword(c, (unsigned)(s[i] - '0'), C_MASC);
    }
}

void pt_nc_ord(pt_nc *c, unsigned long long v, bool fem)
{
    int col = fem ? C_OFEM : C_OMASC;

    if (v >= 1000) {
        unsigned long long q = clarus_udiv64(v, 1000), r = clarus_umod64(v, 1000);

        if (q != 1) {
            pt_nc_card(c, q, false);
            pt_nc_z(c, " ");
        }
        sword(c, 1000, col);
        if (r != 0) {
            pt_nc_z(c, " ");
            pt_nc_ord(c, r, fem);
        }
        return;
    }
    unsigned tail = (unsigned)v;           /* less than 1000 */
    if (tail >= 100) {
        nword(c, tail / 100 * 100, col);
        tail %= 100;
        if (tail != 0)
            pt_nc_z(c, " ");
    }
    if (tail >= 10) {
        nword(c, tail / 10 * 10, col);
        tail %= 10;
        if (tail != 0)
            pt_nc_z(c, " ");
    }
    if (tail != 0)
        nword(c, tail, col);
}


/* ---- what the reader of numbers needs of the token round it ------------------------------------- */

int pt_nc_init(pt_nc *c, const clarus_langdata *d, clarus_buf *out)
{
    const clarus_pk_dirent *e = clarus_pack_find(&d->pack, "table/num");

    if (e == NULL || e->size < sizeof(clarus_pk_table))
        return CLARUS_E_DATA;
    c->d = d;
    c->t = (const clarus_pk_table *)clarus_pack_data(&d->pack, e);
    c->size = e->size;
    c->out = out;
    c->err = 0;
    return 0;
}

unsigned long long pt_digits_value(const uint8_t *s, size_t n)
{
    unsigned long long v = 0;

    for (size_t i = 0; i < n; i++)
        v = v * 10 + (unsigned)(s[i] - '0');
    return v;
}

/* A run of digits as the reading takes it: digit by digit when it begins with a nought and has more
   than one digit, or has more than fifteen; else the cardinal. */
void pt_nc_run(pt_nc *c, const uint8_t *s, size_t n, bool fem)
{
    if ((n > 1 && s[0] == '0') || n > 15)
        pt_nc_digits(c, s, n);
    else
        pt_nc_card(c, pt_digits_value(s, n), fem);
}

/* The word after the number: its letters in small letters, and whether it began with a capital. 0 if there is none or
   it has no letters. */
int pt_next_word(clarus_front *fe, int at, uint8_t *w, size_t cap, size_t *n, bool *capital)
{
    clarus_tok t;
    const clarus_langdata *d = clarus_front_data(fe);
    size_t k = 0;

    *n = 0;
    *capital = false;
    if (clarus_front_peek(fe, at, &t) != 1)
        return 0;
    while (k < t.len && k < cap && pt_is_letter(d, t.s[k])) {
        if (k == 0)
            *capital = pt_lower(d, t.s[0]) != t.s[0];
        w[k] = pt_lower(d, t.s[k]);
        k++;
    }
    *n = k;
    return k > 0;
}

/* Whether a word is feminine by its ending: -a/-as (excluding masculine nouns in text-gender.tsv;
   cunha-cintra-2008), or -dade / -agem and their plurals. */
bool pt_fem_ending(const clarus_langdata *d, const uint8_t *w, size_t n)
{
    const uint8_t *f;
    size_t fl;

    if (n == 0)
        return false;
    if ((w[n - 1] == 'a' && pt_cell(d, "masc-a", w, n, 1, &f, &fl)) ||
        (n >= 2 && w[n - 1] == 's' && w[n - 2] == 'a' && pt_cell(d, "masc-a", w, n - 1, 1, &f, &fl)))
        return false;                                   /* a noun in -a that is masculine */
    if (w[n - 1] == 'a')
        return true;
    if (n >= 2 && w[n - 1] == 's' && w[n - 2] == 'a')
        return true;
    if (n >= 4 && memcmp(w + n - 4, "dade", 4) == 0)
        return true;
    if (n >= 5 && memcmp(w + n - 5, "dades", 5) == 0)
        return true;
    if (n >= 4 && memcmp(w + n - 4, "agem", 4) == 0)
        return true;
    if (n >= 5 && memcmp(w + n - 5, "agens", 5) == 0)
        return true;
    return false;
}

static bool next_feminine(clarus_front *fe)
{
    uint8_t w[40];
    size_t n;
    bool cap;

    return pt_next_word(fe, 1, w, sizeof w, &n, &cap) && pt_fem_ending(clarus_front_data(fe), w, n);
}

/* Emits the text of c's buffer as words, and frees it. */
static int finish(clarus_front *fe, pt_nc *c, clarus_buf *out)
{
    int rc = c->err;

    if (rc == 0 && out->len != 0)
        rc = clarus_front_emit_text(fe, out->p, out->len, PT_SKIP_ALL);
    clarus_buf_free(out);
    return rc;
}

int pt_emit_str(clarus_front *fe, const char *s)
{
    return clarus_front_emit_text(fe, (const uint8_t *)s, strlen(s), PT_SKIP_ALL);
}

/* ---- one number in a token ---------------------------------------------------------------------- */

enum { MAXRUN = 48 };

typedef struct run {
    uint8_t part[8][MAXRUN];
    size_t  len[8];
    char    sep[8];
    int     np;
} run;

/* Is the sequence of parts joined by full stops a number grouped by thousands: the first part of one to three digits, the
   others of three? */
static bool grouped(const run *r, int from, int to)
{
    if (r->len[from] < 1 || r->len[from] > 3)
        return false;
    for (int i = from + 1; i < to; i++)
        if (r->len[i] != 3)
            return false;
    return true;
}

static void join(const run *r, int from, int to, uint8_t *out, size_t *n)
{
    *n = 0;
    for (int i = from; i < to; i++) {
        memcpy(out + *n, r->part[i], r->len[i]);
        *n += r->len[i];
    }
}

/* Reads the decimal fraction of a number: the digits after a comma, or after a full stop. */
static void fraction(pt_nc *c, const uint8_t *f, size_t nf, char sep)
{
    pt_nc_z(c, sep == ',' ? " v\xEDrgula " : " ponto ");
    if (nf > 15 || f[0] == '0' || (sep == ',' && nf >= 3))
        pt_nc_digits(c, f, nf);
    else
        pt_nc_card(c, pt_digits_value(f, nf), false);
}

/* pt_num_at's large temporaries, on the scratch stack (base/scratch.h). */
struct num_at_tmp {
    run     r;
    uint8_t ip[MAXRUN * 8];
};

static int num_at_with(clarus_front *fe, const uint8_t *s, uint32_t a, uint32_t b, uint32_t *end,
                       struct num_at_tmp *tmp)
{
    const clarus_langdata *d = clarus_front_data(fe);
    clarus_buf out = CLARUS_BUF_INIT;
    pt_nc c;
    run *r = &tmp->r;
    uint32_t i = a;
    bool neg = false, plus = false, plain, fem = false;
    uint8_t *ip = tmp->ip;
    size_t nip;
    int rc;

    if (i < b && (s[i] == '-' || s[i] == '+') && i + 1 < b && pt_is_digit(d, s[i + 1])) {
        neg = s[i] == '-';
        plus = !neg;
        i++;
    }
    if (i >= b || !pt_is_digit(d, s[i]))
        return 0;
    if (pt_nc_init(&c, d, &out) != 0)
        return CLARUS_E_DATA;
    memset(r, 0, sizeof *r);
    /* the digit run: parts of digits joined by full stops and commas that have a digit on each side */
    for (;;) {
        size_t k = 0;

        while (i < b && pt_is_digit(d, s[i])) {
            if (k < MAXRUN)
                r->part[r->np][k++] = s[i];
            i++;
        }
        r->len[r->np++] = k;
        if (r->np < 8 && i + 1 < b && (s[i] == '.' || s[i] == ',') && pt_is_digit(d, s[i + 1])) {
            r->sep[r->np - 1] = (char)s[i];
            i++;
            continue;
        }
        break;
    }
    *end = i;
    if (neg) pt_nc_z(&c, "menos ");
    if (plus) pt_nc_z(&c, "mais ");
    {
        int ncomma = 0, ndot = 0;

        for (int k = 0; k + 1 < r->np; k++) {
            if (r->sep[k] == ',') ncomma++;
            else ndot++;
        }
        plain = r->np == 1;
        if (r->np == 1) {
            /* a plain number: the gender is the next word's, unless a sign of the number follows */
            uint32_t j = i;

            while (j < b && (s[j] == 0xBA || s[j] == 0xAA || s[j] == '%' || s[j] == 0xB0))
                j++;
            fem = j == i && i >= b && next_feminine(fe);
            pt_nc_run(&c, r->part[0], r->len[0], fem);
        } else if (ncomma == 0 && ndot == r->np - 1 && grouped(r, 0, r->np) && r->len[r->np - 1] == 3) {
            join(r, 0, r->np, ip, &nip);
            pt_nc_run(&c, ip, nip, false);
            plain = true;
            fem = i >= b && next_feminine(fe);
            if (fem) {                                  /* the gender goes to the last group of the number */
                c.out->len = 0;
                if (neg) pt_nc_z(&c, "menos ");
                if (plus) pt_nc_z(&c, "mais ");
                pt_nc_run(&c, ip, nip, true);
            }
        } else if (ncomma == 0 && ndot == 1) {
            pt_nc_run(&c, r->part[0], r->len[0], false);
            fraction(&c, r->part[1], r->len[1], '.');
        } else if (ncomma == 1 && r->sep[r->np - 2] == ',' &&
                   (r->np == 2 || (grouped(r, 0, r->np - 1) && r->len[r->np - 2] == 3))) {
            join(r, 0, r->np - 1, ip, &nip);
            pt_nc_run(&c, ip, nip, false);
            fraction(&c, r->part[r->np - 1], r->len[r->np - 1], ',');
        } else {
            for (int k = 0; k < r->np; k++) {
                pt_nc_run(&c, r->part[k], r->len[k], false);
                if (k + 1 < r->np)
                    pt_nc_z(&c, r->sep[k] == ',' ? " v\xEDrgula " : " ponto ");
            }
        }
    }
    /* the signs that follow a number */
    if (i < b && (s[i] == 0xBA || s[i] == 0xAA) && plain && !neg && !plus && r->len[0] <= 6 && r->part[0][0] != '0') {
        c.out->len = 0;
        pt_nc_ord(&c, pt_digits_value(r->part[0], r->len[0]), s[i] == 0xAA);
        i++;
        *end = i;
    } else if (i < b && s[i] == '%') {
        pt_nc_z(&c, " por cento");
        *end = ++i;
    } else if (i < b && s[i] == 0xB0) {
        bool one = plain && r->len[0] == 1 && r->part[0][0] == '1';

        pt_nc_z(&c, one ? " grau" : " graus");
        *end = ++i;
    }
    rc = finish(fe, &c, &out);
    return rc < 0 ? rc : 1;
}

/* The number that starts at s[a] (a digit, or a sign and a digit), as far as its digits, separators and the signs that
   follow a number go: the words are emitted and the end is *end. Always read: a run of digits that is no number in
   the grammar is read part by part. Returns 1, 0 if there is no digit at a, or a negative error. */
int pt_num_at(clarus_front *fe, const uint8_t *s, uint32_t a, uint32_t b, uint32_t *end)
{
    size_t mark = clarus_scratch_mark();
    struct num_at_tmp *tmp = CLARUS_SCRATCH_NEW(struct num_at_tmp, 1);
    int rc = tmp != NULL ? num_at_with(fe, s, a, b, end, tmp) : CLARUS_E_NOMEM;

    clarus_scratch_release(mark);
    return rc;
}

/* Digits said one by one, as the masculine cardinals. */
int pt_say_digits(clarus_front *fe, const uint8_t *s, size_t n)
{
    clarus_buf out = CLARUS_BUF_INIT;
    pt_nc c;

    if (pt_nc_init(&c, clarus_front_data(fe), &out) != 0)
        return CLARUS_E_DATA;
    pt_nc_digits(&c, s, n);
    return finish(fe, &c, &out);
}
