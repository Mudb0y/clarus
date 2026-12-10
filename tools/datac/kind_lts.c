/*
 * tools/datac/kind_lts.c -- the data compiler's back end for files of kind `lts`: a language's
 * letter-to-sound rules, compiled into the pack section "lts".
 *
 * A rules file (lang/<tag>/data/lts*.tsv; docs/FORMATS.md) has one rule per line,
 * under `set` lines that say which rule set the rules after them belong to, with `class` lines
 * that name sets of letters. All the rules files of a language make one section: a `set` line
 * that names a set already begun goes on with it, so one file may hold learned rules and another
 * hand-written rules, each under its own provenance header, and the order the files are passed in
 * sets the evaluation order. Contract and layout: src/text/lexdata.h; rule semantics: src/text/lex.h.
 *
 * Like kind_lexicon.c, this file provides the standalone compiler (clarus_ltsc_*), which depends on
 * the C library alone so unit tests can include it directly, followed by the `clarus_datac_kind_lts`
 * adapter for clarus-datac.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "text/lexdata.h"

#define LTSC_NONE 0xFFFFFFFFu     /* no rule: the end of a chain */
enum { LTSC_CLASS_NAME = 32, LTSC_FLOOR_MAX = 1000000 };

typedef struct ltsc_rule {
    uint8_t *rec;               /* the record as the section holds it                             */
    uint32_t size;
    uint32_t cost;              /* steps one trial of the rule can take on a word of at most
                                   CLARUS_LT_FREE_LEN letters                                        */
    uint32_t next;              /* the next rule of the set with the same first byte, or LTSC_NONE */
} ltsc_rule;

typedef struct ltsc_set {
    char       name[CLARUS_LT_SET_NAME];
    uint32_t   floor;           /* `budget` lines: at least this many steps a letter              */
    ltsc_rule *r;
    size_t     nr, cap;
    uint32_t   head[256], tail[256];
} ltsc_set;

typedef struct ltsc_named {
    char    name[LTSC_CLASS_NAME];
    uint8_t bits[CLARUS_LT_CLASS_SIZE];
} ltsc_named;

typedef struct ltsc_g2p {
    uint8_t  schema, nchunks, d_emb, h1, h2;
    uint8_t  chunks[CLARUS_LT_V3_CHUNKS_MAX][CLARUS_LT_V3_CHUNK_REC];
    uint8_t  chunk_seen[CLARUS_LT_V3_CHUNKS_MAX];
    uint8_t  l_cnt[26];
    uint8_t  l_chunks[26][CLARUS_LT_V3_LCHUNKS_MAX];
    uint8_t  l_seen[26];
    uint32_t m_rows[CLARUS_LT_V3_NMATS], m_cols[CLARUS_LT_V3_NMATS];
    uint32_t m_soff[CLARUS_LT_V3_NMATS], m_woff[CLARUS_LT_V3_NMATS];
    uint32_t b_off[CLARUS_LT_V3_NVECS],  b_len[CLARUS_LT_V3_NVECS];
    uint32_t n_scales, n_biases, n_weights;
    int16_t *scales;
    int16_t *biases;
    uint8_t *weights;
    uint8_t *row_seen;
    uint8_t  vec_seen[CLARUS_LT_V3_NVECS];
} ltsc_g2p;

struct clarus_ltsc {
    ltsc_set   *set;
    size_t      nset, capset;
    size_t      cur;            /* the set rules go to; meaningful once nset != 0                 */
    ltsc_named *named;
    size_t      nnamed, capnamed;
    uint8_t     cls[CLARUS_LT_CLASS_MAX][CLARUS_LT_CLASS_SIZE];   /* the classes rules use, by number   */
    unsigned    ncls;
    ltsc_g2p   *g2p;            /* non-NULL when compiling a V3 statistical G2P model             */
};

static int ltsc_fail(char *err, size_t errn, const char *msg)
{
    if (err != NULL && errn != 0) snprintf(err, errn, "%s", msg);
    return CLARUS_E_DATA;
}

clarus_ltsc *clarus_ltsc_new(void)
{
    return calloc(1, sizeof(clarus_ltsc));
}

void clarus_ltsc_free(clarus_ltsc *c)
{
    size_t i, j;

    if (c == NULL) return;
    for (i = 0; i < c->nset; i++) {
        for (j = 0; j < c->set[i].nr; j++) free(c->set[i].r[j].rec);
        free(c->set[i].r);
    }
    free(c->set);
    free(c->named);
    if (c->g2p != NULL) {
        free(c->g2p->scales);
        free(c->g2p->biases);
        free(c->g2p->weights);
        free(c->g2p->row_seen);
        free(c->g2p);
    }
    free(c);
}

/* ---- the pieces of the notation ------------------------------------------------------------------- */

static int ltsc_hex(unsigned ch)
{
    if (ch >= '0' && ch <= '9') return (int)(ch - '0');
    if (ch >= 'a' && ch <= 'f') return (int)(ch - 'a') + 10;
    if (ch >= 'A' && ch <= 'F') return (int)(ch - 'A') + 10;
    return -1;
}

/* The byte written at s[*i]: itself, or after a backslash the byte that follows taken literally,
   or \xHH. Moves *i past it. */
static int ltsc_byte(const uint8_t *s, size_t n, size_t *i, unsigned *b, char *err, size_t errn)
{
    if (s[*i] != '\\') {
        *b = s[(*i)++];
        return 0;
    }
    if (n - *i < 2) return ltsc_fail(err, errn, "a backslash with nothing after it");
    if (s[*i + 1] == 'x') {
        int hi = n - *i >= 4 ? ltsc_hex(s[*i + 2]) : -1;
        int lo = n - *i >= 4 ? ltsc_hex(s[*i + 3]) : -1;

        if (hi < 0 || lo < 0) return ltsc_fail(err, errn, "\\x is followed by two hexadecimal digits");
        *b = (unsigned)(hi * 16 + lo);
        *i += 4;
        return 0;
    }
    *b = s[*i + 1];
    *i += 2;
    return 0;
}

/* A field that is bytes and nothing else (a match, an output): at most max of them. */
static int ltsc_literal(const uint8_t *s, size_t n, uint8_t *out, unsigned *nout, unsigned max,
                        char *err, size_t errn)
{
    size_t i = 0;

    *nout = 0;
    while (i < n) {
        unsigned b;
        int      rc = ltsc_byte(s, n, &i, &b, err, errn);

        if (rc < 0) return rc;
        if (*nout == max) return ltsc_fail(err, errn, "a match or an output of more than 255 bytes");
        out[(*nout)++] = (uint8_t)b;
    }
    return 0;
}

static void ltsc_put(uint8_t *bits, unsigned sym)
{
    bits[sym >> 3] |= (uint8_t)(1u << (sym & 7));
}

/* The members of a class as written between brackets or on a class line: bytes, # for the edge
   of the word, and a leading ^ for "every symbol but these", the edge among them. */
static int ltsc_members(const uint8_t *s, size_t n, uint8_t *bits, char *err, size_t errn)
{
    size_t i = 0;
    bool   neg = false;

    memset(bits, 0, CLARUS_LT_CLASS_SIZE);
    if (n != 0 && s[0] == '^') { neg = true; i = 1; }
    if (i == n) return ltsc_fail(err, errn, "a class with no member");
    while (i < n) {
        unsigned b;

        if (s[i] == '#') { ltsc_put(bits, CLARUS_LT_BOUNDARY); i++; continue; }
        if (ltsc_byte(s, n, &i, &b, err, errn) < 0) return CLARUS_E_DATA;
        ltsc_put(bits, b);
    }
    if (neg) {
        for (i = 0; i < 32; i++) bits[i] = (uint8_t)~bits[i];
        bits[32] ^= 1u;                                 /* symbol 256, and no bit beyond it */
    }
    return 0;
}

/* The number, among the classes rules use, of the class with these members. */
static int ltsc_intern(clarus_ltsc *c, const uint8_t *bits, unsigned *number, char *err, size_t errn)
{
    unsigned i;

    for (i = 0; i < c->ncls; i++)
        if (memcmp(c->cls[i], bits, CLARUS_LT_CLASS_SIZE) == 0) { *number = i; return 0; }
    if (c->ncls == CLARUS_LT_CLASS_MAX) return ltsc_fail(err, errn, "the rules use more than 256 different classes");
    memcpy(c->cls[c->ncls], bits, CLARUS_LT_CLASS_SIZE);
    *number = c->ncls++;
    return 0;
}

static const ltsc_named *ltsc_find_named(const clarus_ltsc *c, const uint8_t *name, size_t n)
{
    size_t i;

    for (i = 0; i < c->nnamed; i++)
        if (strlen(c->named[i].name) == n && memcmp(c->named[i].name, name, n) == 0) return &c->named[i];
    return NULL;
}

/*
 * A context as written, into items in the order written: at most CLARUS_LT_ITEMS_MAX of them, two
 * bytes each. *star says whether any may be taken any number of times.
 */
static int ltsc_context(clarus_ltsc *c, const uint8_t *s, size_t n, uint8_t *items, unsigned *nitems,
                        bool *star, char *err, size_t errn)
{
    size_t i = 0;

    *nitems = 0;
    *star = false;
    while (i < n) {
        uint8_t  bits[CLARUS_LT_CLASS_SIZE];
        unsigned kind = CLARUS_LT_K_CLASS, arg = 0, quant = CLARUS_LT_Q_ONE, copies = 1, k;
        size_t   j;

        switch (s[i]) {
        case '?': case '*': case '+':
            return ltsc_fail(err, errn, "a ?, * or + with nothing before it to repeat");
        case ']': case '>':
            return ltsc_fail(err, errn, "a ] or > that closes nothing (a literal one is written \\] or \\>)");
        case '.':
            memset(bits, 0xFF, 32);
            memset(bits + 32, 0, CLARUS_LT_CLASS_SIZE - 32);
            i++;
            break;
        case '#':
            memset(bits, 0, sizeof bits);
            ltsc_put(bits, CLARUS_LT_BOUNDARY);
            i++;
            break;
        case '[':
            for (j = i + 1; j < n && s[j] != ']'; j++)
                if (s[j] == '\\') j++;
            if (j >= n) return ltsc_fail(err, errn, "a [ that is not closed");
            if (ltsc_members(s + i + 1, j - (i + 1), bits, err, errn) < 0) return CLARUS_E_DATA;
            i = j + 1;
            break;
        case '<': {
            const ltsc_named *nm;
            bool              neg;

            for (j = i + 1; j < n && s[j] != '>'; j++) { }
            if (j >= n) return ltsc_fail(err, errn, "a < that is not closed");
            neg = j > i + 1 && s[i + 1] == '^';
            nm = ltsc_find_named(c, s + i + 1 + (neg ? 1 : 0), j - (i + 1) - (neg ? 1 : 0));
            if (nm == NULL) return ltsc_fail(err, errn, "a class is named that no class line above defines");
            memcpy(bits, nm->bits, sizeof bits);
            if (neg) {
                for (k = 0; k < 32; k++) bits[k] = (uint8_t)~bits[k];
                bits[32] ^= 1u;
            }
            i = j + 1;
            break;
        }
        default: {
            unsigned b;

            if (ltsc_byte(s, n, &i, &b, err, errn) < 0) return CLARUS_E_DATA;
            kind = CLARUS_LT_K_LIT;
            arg = b;
            break;
        }
        }
        if (kind == CLARUS_LT_K_CLASS && ltsc_intern(c, bits, &arg, err, errn) < 0) return CLARUS_E_DATA;

        if (i < n && s[i] == '?')      { quant = CLARUS_LT_Q_OPT; i++; }
        else if (i < n && s[i] == '*') { quant = CLARUS_LT_Q_STAR; i++; }
        else if (i < n && s[i] == '+') { copies = 2; i++; }         /* x+ is x followed by x* */

        if (*nitems + copies > CLARUS_LT_ITEMS_MAX)
            return ltsc_fail(err, errn, "a context of more than 31 items (an item with + counts as two)");
        for (k = 0; k < copies; k++) {
            unsigned q = copies == 2 ? (k == 0 ? CLARUS_LT_Q_ONE : CLARUS_LT_Q_STAR) : quant;

            items[2 * *nitems]     = (uint8_t)(kind | q);
            items[2 * *nitems + 1] = (uint8_t)arg;
            (*nitems)++;
            if (q == CLARUS_LT_Q_STAR) *star = true;
        }
    }
    return 0;
}

/* ---- the four kinds of line ----------------------------------------------------------------------- */

static bool ltsc_name_ok(const uint8_t *s, size_t n, size_t max, bool hyphen)
{
    size_t i;

    if (n == 0 || n > max) return false;
    for (i = 0; i < n; i++)
        if (!clarus_is_alpha(s[i]) && !clarus_is_digit(s[i]) && s[i] != '_' && !(hyphen && s[i] == '-')) return false;
    return true;
}

static int ltsc_line_set(clarus_ltsc *c, const uint8_t *name, size_t n, char *err, size_t errn)
{
    ltsc_set *s;
    size_t    i;

    if (!ltsc_name_ok(name, n, CLARUS_LT_SET_NAME - 1, true))
        return ltsc_fail(err, errn, "a set's name is 1 to 15 letters, digits, _ or -");
    for (i = 0; i < c->nset; i++)
        if (strlen(c->set[i].name) == n && memcmp(c->set[i].name, name, n) == 0) { c->cur = i; return 0; }
    if (c->nset == CLARUS_LT_SETS_MAX) return ltsc_fail(err, errn, "more than 255 rule sets");
    if (c->nset == c->capset) {
        size_t    cap = c->capset != 0 ? c->capset * 2 : 4;
        ltsc_set *ns = realloc(c->set, cap * sizeof *ns);

        if (ns == NULL) return CLARUS_E_NOMEM;
        c->set = ns;
        c->capset = cap;
    }
    s = &c->set[c->nset];
    memset(s, 0, sizeof *s);
    memcpy(s->name, name, n);
    for (i = 0; i < 256; i++) s->head[i] = s->tail[i] = LTSC_NONE;
    c->cur = c->nset++;
    return 0;
}

static int ltsc_line_budget(clarus_ltsc *c, const uint8_t *s, size_t n, char *err, size_t errn)
{
    uint32_t v = 0;
    size_t   i;

    if (c->nset == 0) return ltsc_fail(err, errn, "a budget line before the first set line");
    if (n == 0 || n > 7) return ltsc_fail(err, errn, "a budget is a number from 1 to 1000000");
    for (i = 0; i < n; i++) {
        if (!clarus_is_digit(s[i])) return ltsc_fail(err, errn, "a budget is a number from 1 to 1000000");
        v = v * 10 + (uint32_t)(s[i] - '0');
    }
    if (v < 1 || v > LTSC_FLOOR_MAX) return ltsc_fail(err, errn, "a budget is a number from 1 to 1000000");
    if (v > c->set[c->cur].floor) c->set[c->cur].floor = v;
    return 0;
}

static int ltsc_line_class(clarus_ltsc *c, const uint8_t *name, size_t nn, const uint8_t *mem, size_t mn,
                           char *err, size_t errn)
{
    uint8_t           bits[CLARUS_LT_CLASS_SIZE];
    const ltsc_named *old;
    ltsc_named       *nm;

    if (!ltsc_name_ok(name, nn, LTSC_CLASS_NAME - 1, false))
        return ltsc_fail(err, errn, "a class's name is 1 to 31 letters, digits or _");
    if (ltsc_members(mem, mn, bits, err, errn) < 0) return CLARUS_E_DATA;
    old = ltsc_find_named(c, name, nn);
    if (old != NULL) {
        /* Two rules files of one language may each begin by saying what a vowel is. */
        if (memcmp(old->bits, bits, sizeof bits) == 0) return 0;
        return ltsc_fail(err, errn, "the class is already defined, with other members");
    }
    if (c->nnamed == c->capnamed) {
        size_t      cap = c->capnamed != 0 ? c->capnamed * 2 : 16;
        ltsc_named *n2 = realloc(c->named, cap * sizeof *n2);

        if (n2 == NULL) return CLARUS_E_NOMEM;
        c->named = n2;
        c->capnamed = cap;
    }
    nm = &c->named[c->nnamed++];
    memset(nm, 0, sizeof *nm);
    memcpy(nm->name, name, nn);
    memcpy(nm->bits, bits, sizeof bits);
    return 0;
}

static int ltsc_line_rule(clarus_ltsc *c, const uint8_t *const *f, const size_t *fn, size_t nf,
                          char *err, size_t errn)
{
    uint8_t    left[2 * CLARUS_LT_ITEMS_MAX], right[2 * CLARUS_LT_ITEMS_MAX];
    uint8_t    match[CLARUS_LT_MATCH_MAX], out[CLARUS_LT_OUT_MAX];
    unsigned   nleft, nright = 0, nmatch, nout = 0, k;
    bool       lstar, rstar = false;
    ltsc_set  *s;
    ltsc_rule *r;
    uint8_t   *rec, *p;
    uint32_t   size;
    size_t     i;

    if (c->nset == 0) return ltsc_fail(err, errn, "a rule before the first set line");
    if (nf < 3) return ltsc_fail(err, errn, "a rule is: rule, left context, match, right context, output");
    for (i = 5; i < nf; i++) {
        /* What follows the output is notes for people, name:text, which the compiler passes over. */
        size_t j = 0;

        while (j < fn[i] && clarus_is_lower(f[i][j])) j++;
        if (j == 0 || j + 1 >= fn[i] || f[i][j] != ':')
            return ltsc_fail(err, errn, "after the output only notes may follow, each name:text");
    }
    if (ltsc_context(c, f[1], fn[1], left, &nleft, &lstar, err, errn) < 0) return CLARUS_E_DATA;
    if (ltsc_literal(f[2], fn[2], match, &nmatch, CLARUS_LT_MATCH_MAX, err, errn) < 0) return CLARUS_E_DATA;
    if (nmatch == 0) return ltsc_fail(err, errn, "a rule with an empty match");
    if (nf > 3 && ltsc_context(c, f[3], fn[3], right, &nright, &rstar, err, errn) < 0) return CLARUS_E_DATA;
    if (nf > 4 && ltsc_literal(f[4], fn[4], out, &nout, CLARUS_LT_OUT_MAX, err, errn) < 0) return CLARUS_E_DATA;

    s = &c->set[c->cur];
    if (s->nr >= LTSC_NONE) return ltsc_fail(err, errn, "too many rules");
    if (s->nr == s->cap) {
        size_t     cap = s->cap != 0 ? s->cap * 2 : 64;
        ltsc_rule *nr = realloc(s->r, cap * sizeof *nr);

        if (nr == NULL) return CLARUS_E_NOMEM;
        s->r = nr;
        s->cap = cap;
    }
    size = CLARUS_LT_RULE_HEAD + nmatch + 2 * nleft + 2 * nright + nout;
    rec = malloc(size);
    if (rec == NULL) return CLARUS_E_NOMEM;
    clarus_ld_put16(rec, size);
    rec[2] = (uint8_t)nmatch;
    rec[3] = (uint8_t)nleft;
    rec[4] = (uint8_t)nright;
    rec[5] = (uint8_t)nout;
    p = rec + CLARUS_LT_RULE_HEAD;
    memcpy(p, match, nmatch);
    p += nmatch;
    for (k = 0; k < nleft; k++) {               /* stored outwards: the item nearest the match first */
        p[2 * k]     = left[2 * (nleft - 1 - k)];
        p[2 * k + 1] = left[2 * (nleft - 1 - k) + 1];
    }
    p += 2 * nleft;
    memcpy(p, right, 2 * nright);
    p += 2 * nright;
    memcpy(p, out, nout);

    r = &s->r[s->nr];
    r->rec  = rec;
    r->size = size;
    r->cost = 1 + (lstar ? CLARUS_LT_FREE_LEN + 1 : nleft) + (rstar ? CLARUS_LT_FREE_LEN + 1 : nright);
    r->next = LTSC_NONE;
    if (s->tail[match[0]] == LTSC_NONE) s->head[match[0]] = (uint32_t)s->nr;
    else                                s->r[s->tail[match[0]]].next = (uint32_t)s->nr;
    s->tail[match[0]] = (uint32_t)s->nr;
    s->nr++;
    return 0;
}

/* ---- V3 statistical G2P model directives ---------------------------------------------------------- */

static bool ltsc_parse_i32(const uint8_t *s, size_t n, int32_t lo, int32_t hi, int32_t *out)
{
    size_t  i = 0;
    bool    neg = false;
    int64_t v = 0;

    if (n == 0) return false;
    if (s[0] == '-') { neg = true; i = 1; }
    if (i == n || n - i > 10) return false;
    for (; i < n; i++) {
        if (!clarus_is_digit(s[i])) return false;
        v = v * 10 + (int64_t)(s[i] - '0');
    }
    if (neg) v = -v;
    if (v < lo || v > hi) return false;
    *out = (int32_t)v;
    return true;
}

static int ltsc_g2p_mat_id(const uint8_t *s, size_t n)
{
    static const char *const names[CLARUS_LT_V3_NMATS] = {
        "emb", "wx1f", "wh1f", "wx1b", "wh1b", "wx2f", "wh2f", "wx2b", "wh2b", "wout", "trans"
    };

    for (int i = 0; i < CLARUS_LT_V3_NMATS; i++)
        if (strlen(names[i]) == n && memcmp(names[i], s, n) == 0) return i;
    return -1;
}

static int ltsc_g2p_vec_id(const uint8_t *s, size_t n)
{
    static const char *const names[CLARUS_LT_V3_NVECS] = { "b1f", "b1b", "b2f", "b2b", "bout" };

    for (int i = 0; i < CLARUS_LT_V3_NVECS; i++)
        if (strlen(names[i]) == n && memcmp(names[i], s, n) == 0) return i;
    return -1;
}

static int ltsc_line_g2p(clarus_ltsc *c, const uint8_t *const *f, const size_t *fn, size_t nf,
                         char *err, size_t errn)
{
    int32_t  schema, nc, de, h1, h2;
    ltsc_g2p *g;
    uint32_t din, dh1, dh2;
    uint64_t so = 0, wo = 0, bo = 0;

    if (c->nset != 0 || c->nnamed != 0)
        return ltsc_fail(err, errn, "a g2p model cannot be mixed with rewrite rules");
    if (c->g2p != NULL)
        return ltsc_fail(err, errn, "g2p header line given twice");
    if (nf != 6)
        return ltsc_fail(err, errn, "a g2p line is: g2p, schema, nchunks, d_emb, h1, h2");
    if (!ltsc_parse_i32(f[1], fn[1], CLARUS_LT_V3_SCHEMA, CLARUS_LT_V3_SCHEMA, &schema) ||
        !ltsc_parse_i32(f[2], fn[2], 1, CLARUS_LT_V3_CHUNKS_MAX, &nc) ||
        !ltsc_parse_i32(f[3], fn[3], 1, CLARUS_LT_V3_D_EMB_MAX, &de) ||
        !ltsc_parse_i32(f[4], fn[4], 1, CLARUS_LT_V3_H_MAX, &h1) ||
        !ltsc_parse_i32(f[5], fn[5], 1, CLARUS_LT_V3_H_MAX, &h2) || h1 != h2)
        return ltsc_fail(err, errn, "invalid g2p dimensions");

    g = calloc(1, sizeof *g);
    if (g == NULL) return CLARUS_E_NOMEM;
    g->schema  = (uint8_t)schema;
    g->nchunks = (uint8_t)nc;
    g->d_emb   = (uint8_t)de;
    g->h1      = (uint8_t)h1;
    g->h2      = (uint8_t)h2;

    din = 3u * (uint32_t)de + CLARUS_LT_V3_D_META;
    dh1 = 2u * (uint32_t)h1;
    dh2 = 2u * (uint32_t)h2;
    g->m_rows[0]  = CLARUS_LT_V3_VOCAB_CH; g->m_cols[0]  = (uint32_t)de;
    g->m_rows[1]  = 3u * (uint32_t)h1;     g->m_cols[1]  = din;
    g->m_rows[2]  = 3u * (uint32_t)h1;     g->m_cols[2]  = (uint32_t)h1;
    g->m_rows[3]  = 3u * (uint32_t)h1;     g->m_cols[3]  = din;
    g->m_rows[4]  = 3u * (uint32_t)h1;     g->m_cols[4]  = (uint32_t)h1;
    g->m_rows[5]  = 3u * (uint32_t)h2;     g->m_cols[5]  = dh1;
    g->m_rows[6]  = 3u * (uint32_t)h2;     g->m_cols[6]  = (uint32_t)h2;
    g->m_rows[7]  = 3u * (uint32_t)h2;     g->m_cols[7]  = dh1;
    g->m_rows[8]  = 3u * (uint32_t)h2;     g->m_cols[8]  = (uint32_t)h2;
    g->m_rows[9]  = (uint32_t)nc;          g->m_cols[9]  = dh2;
    g->m_rows[10] = (uint32_t)nc + 1u;     g->m_cols[10] = (uint32_t)nc;
    for (unsigned m = 0; m < CLARUS_LT_V3_NMATS; m++) {
        g->m_soff[m] = (uint32_t)so;
        g->m_woff[m] = (uint32_t)wo;
        so += g->m_rows[m];
        wo += (uint64_t)g->m_rows[m] * (uint64_t)g->m_cols[m];
    }
    g->b_len[0] = 3u * (uint32_t)h1;
    g->b_len[1] = 3u * (uint32_t)h1;
    g->b_len[2] = 3u * (uint32_t)h2;
    g->b_len[3] = 3u * (uint32_t)h2;
    g->b_len[4] = (uint32_t)nc;
    for (unsigned b = 0; b < CLARUS_LT_V3_NVECS; b++) {
        g->b_off[b] = (uint32_t)bo;
        bo += g->b_len[b];
    }
    g->n_scales  = (uint32_t)so;
    g->n_biases  = (uint32_t)bo;
    g->n_weights = (uint32_t)wo;

    g->scales   = calloc(g->n_scales, sizeof(int16_t));
    g->biases   = calloc(g->n_biases, sizeof(int16_t));
    g->weights  = calloc(g->n_weights, 1);
    g->row_seen = calloc(g->n_scales, 1);
    if (g->scales == NULL || g->biases == NULL || g->weights == NULL || g->row_seen == NULL) {
        free(g->scales); free(g->biases); free(g->weights); free(g->row_seen); free(g);
        return CLARUS_E_NOMEM;
    }
    c->g2p = g;
    return 0;
}

static int ltsc_line_chunk(clarus_ltsc *c, const uint8_t *const *f, const size_t *fn, size_t nf,
                           char *err, size_t errn)
{
    ltsc_g2p *g = c->g2p;
    int32_t   id, hp;
    size_t    slen;

    if (g == NULL) return ltsc_fail(err, errn, "chunk line before g2p header");
    if (nf != 4) return ltsc_fail(err, errn, "a chunk line is: chunk, id, str, has_prim");
    if (!ltsc_parse_i32(f[1], fn[1], 0, (int32_t)g->nchunks - 1, &id) ||
        !ltsc_parse_i32(f[3], fn[3], 0, 1, &hp))
        return ltsc_fail(err, errn, "invalid chunk id or has_prim");
    if (g->chunk_seen[id]) return ltsc_fail(err, errn, "duplicate chunk id");
    if (fn[2] == 1 && f[2][0] == '_') {
        slen = 0;
    } else {
        if (fn[2] == 0 || fn[2] > CLARUS_LT_V3_CHUNK_STR)
            return ltsc_fail(err, errn, "chunk string must be 1..6 bytes or '_'");
        for (size_t k = 0; k < fn[2]; k++)
            if (f[2][k] == 0) return ltsc_fail(err, errn, "chunk string contains NUL");
        slen = fn[2];
    }
    memset(g->chunks[id], 0, CLARUS_LT_V3_CHUNK_REC);
    g->chunks[id][0] = (uint8_t)slen;
    g->chunks[id][1] = (uint8_t)hp;
    if (slen > 0) memcpy(g->chunks[id] + 2u, f[2], slen);
    g->chunk_seen[id] = 1;
    return 0;
}

static int ltsc_line_lmap(clarus_ltsc *c, const uint8_t *const *f, const size_t *fn, size_t nf,
                          char *err, size_t errn)
{
    ltsc_g2p *g = c->g2p;
    unsigned  ch, cnt = 0;
    size_t    i = 0, st = 0;

    if (g == NULL) return ltsc_fail(err, errn, "lmap line before g2p header");
    if (nf != 3) return ltsc_fail(err, errn, "an lmap line is: lmap, letter, comma-separated chunk ids");
    if (fn[1] != 1 || f[1][0] < 'a' || f[1][0] > 'z')
        return ltsc_fail(err, errn, "lmap letter must be a..z");
    ch = (unsigned)(f[1][0] - 'a');
    if (g->l_seen[ch]) return ltsc_fail(err, errn, "duplicate lmap letter");
    if (fn[2] == 0) return ltsc_fail(err, errn, "empty lmap list");

    for (i = 0; i <= fn[2]; i++) {
        int32_t cid;

        if (i < fn[2] && f[2][i] != ',') continue;
        if (cnt >= CLARUS_LT_V3_LCHUNKS_MAX)
            return ltsc_fail(err, errn, "too many chunks in lmap");
        if (!ltsc_parse_i32(f[2] + st, i - st, 0, (int32_t)g->nchunks - 1, &cid))
            return ltsc_fail(err, errn, "invalid chunk id in lmap");
        g->l_chunks[ch][cnt++] = (uint8_t)cid;
        st = i + 1;
    }
    g->l_cnt[ch] = (uint8_t)cnt;
    g->l_seen[ch] = 1;
    return 0;
}

static int ltsc_line_qm(clarus_ltsc *c, const uint8_t *const *f, const size_t *fn, size_t nf,
                        char *err, size_t errn)
{
    ltsc_g2p *g = c->g2p;
    int       mid;
    int32_t   row, sc;
    uint32_t  cols, ridx;
    uint8_t  *dst;

    if (g == NULL) return ltsc_fail(err, errn, "qm line before g2p header");
    if (nf != 5) return ltsc_fail(err, errn, "a qm line is: qm, matrix, row, scale, hex");
    mid = ltsc_g2p_mat_id(f[1], fn[1]);
    if (mid < 0) return ltsc_fail(err, errn, "unknown g2p matrix name");
    if (!ltsc_parse_i32(f[2], fn[2], 0, (int32_t)g->m_rows[mid] - 1, &row) ||
        !ltsc_parse_i32(f[3], fn[3], 1, 32767, &sc))
        return ltsc_fail(err, errn, "invalid qm row or scale");
    cols = g->m_cols[mid];
    if (fn[4] != (size_t)cols * 2u) return ltsc_fail(err, errn, "qm hex length does not match matrix columns");
    ridx = g->m_soff[mid] + (uint32_t)row;
    if (g->row_seen[ridx]) return ltsc_fail(err, errn, "duplicate qm matrix row");

    dst = g->weights + g->m_woff[mid] + (uint32_t)row * cols;
    for (uint32_t k = 0; k < cols; k++) {
        int hi = ltsc_hex(f[4][2u * k]);
        int lo = ltsc_hex(f[4][2u * k + 1u]);

        if (hi < 0 || lo < 0) return ltsc_fail(err, errn, "invalid hex digit in qm");
        dst[k] = (uint8_t)(hi * 16 + lo);
    }
    g->scales[ridx] = (int16_t)sc;
    g->row_seen[ridx] = 1;
    return 0;
}

static int ltsc_line_qv(clarus_ltsc *c, const uint8_t *const *f, const size_t *fn, size_t nf,
                        char *err, size_t errn)
{
    ltsc_g2p *g = c->g2p;
    int       vid;
    uint32_t  len, cnt = 0;
    size_t    st = 0;

    if (g == NULL) return ltsc_fail(err, errn, "qv line before g2p header");
    if (nf != 3) return ltsc_fail(err, errn, "a qv line is: qv, vector, comma-separated int16 values");
    vid = ltsc_g2p_vec_id(f[1], fn[1]);
    if (vid < 0) return ltsc_fail(err, errn, "unknown g2p bias vector name");
    if (g->vec_seen[vid]) return ltsc_fail(err, errn, "duplicate qv bias vector");
    len = g->b_len[vid];
    if (fn[2] == 0) return ltsc_fail(err, errn, "empty qv bias vector");

    for (size_t i = 0; i <= fn[2]; i++) {
        int32_t val;

        if (i < fn[2] && f[2][i] != ',') continue;
        if (cnt >= len) return ltsc_fail(err, errn, "too many entries in qv vector");
        if (!ltsc_parse_i32(f[2] + st, i - st, -32768, 32767, &val))
            return ltsc_fail(err, errn, "invalid int16 value in qv vector");
        g->biases[g->b_off[vid] + cnt++] = (int16_t)val;
        st = i + 1;
    }
    if (cnt != len) return ltsc_fail(err, errn, "too few entries in qv vector");
    g->vec_seen[vid] = 1;
    return 0;
}

static int ltsc_finish_g2p(clarus_ltsc *c, uint8_t **section, size_t *size, char *err, size_t errn)
{
    const ltsc_g2p *g = c->g2p;
    uint32_t        tot_lc = 0, off_vocab, off_scales, off_biases, off_weights;
    uint64_t        total;
    uint8_t        *sec, *p;

    for (uint32_t i = 0; i < g->nchunks; i++)
        if (!g->chunk_seen[i]) return ltsc_fail(err, errn, "incomplete g2p chunk table");
    for (unsigned ch = 0; ch < 26u; ch++) {
        if (!g->l_seen[ch]) return ltsc_fail(err, errn, "incomplete g2p lmap table");
        tot_lc += g->l_cnt[ch];
    }
    for (uint32_t i = 0; i < g->n_scales; i++)
        if (!g->row_seen[i]) return ltsc_fail(err, errn, "incomplete g2p weight matrices");
    for (unsigned b = 0; b < CLARUS_LT_V3_NVECS; b++)
        if (!g->vec_seen[b]) return ltsc_fail(err, errn, "incomplete g2p bias vectors");

    off_vocab   = CLARUS_LT_V3_HEADER;
    off_scales  = off_vocab + (uint32_t)g->nchunks * CLARUS_LT_V3_CHUNK_REC + 26u + tot_lc;
    if ((off_scales & 1u) != 0) off_scales++;
    off_biases  = off_scales + g->n_scales * 2u;
    off_weights = off_biases + g->n_biases * 2u;
    total       = (uint64_t)off_weights + (uint64_t)g->n_weights;
    if (total > UINT32_MAX) return ltsc_fail(err, errn, "g2p section exceeds 4 GiB");

    sec = calloc(1, (size_t)total);
    if (sec == NULL) return CLARUS_E_NOMEM;
    memcpy(sec, CLARUS_LT_MAGIC, 4);
    clarus_ld_put32(sec + 4, CLARUS_LT_VERSION_V3);
    clarus_ld_put32(sec + 8, (uint32_t)total);
    sec[12] = g->schema;
    sec[13] = g->nchunks;
    sec[14] = g->d_emb;
    sec[15] = g->h1;
    sec[16] = g->h2;
    sec[17] = CLARUS_LT_V3_D_META;
    sec[18] = CLARUS_LT_V3_VOCAB_CH;
    sec[19] = 0;
    clarus_ld_put32(sec + 20, 64u);
    clarus_ld_put32(sec + 24, off_vocab);
    clarus_ld_put32(sec + 28, off_scales);
    clarus_ld_put32(sec + 32, off_biases);
    clarus_ld_put32(sec + 36, off_weights);
    clarus_ld_put32(sec + 40, g->n_scales);
    clarus_ld_put32(sec + 44, g->n_biases);
    clarus_ld_put32(sec + 48, g->n_weights);

    p = sec + off_vocab;
    for (uint32_t i = 0; i < g->nchunks; i++) {
        memcpy(p, g->chunks[i], CLARUS_LT_V3_CHUNK_REC);
        p += CLARUS_LT_V3_CHUNK_REC;
    }
    memcpy(p, g->l_cnt, 26u);
    p += 26u;
    for (unsigned ch = 0; ch < 26u; ch++) {
        memcpy(p, g->l_chunks[ch], g->l_cnt[ch]);
        p += g->l_cnt[ch];
    }
    for (uint32_t i = 0; i < g->n_scales; i++)
        clarus_ld_put16(sec + off_scales + i * 2u, (uint16_t)g->scales[i]);
    for (uint32_t i = 0; i < g->n_biases; i++)
        clarus_ld_put16(sec + off_biases + i * 2u, (uint16_t)g->biases[i]);
    memcpy(sec + off_weights, g->weights, g->n_weights);

    *section = sec;
    *size = (size_t)total;
    return 0;
}

int clarus_ltsc_line(clarus_ltsc *c, const uint8_t *line, size_t n, char *err, size_t errn)
{
    enum { MAXF = 16 };
    const uint8_t *f[MAXF];
    size_t         fn[MAXF], nf = 0, i, start = 0;
    unsigned       ncls;
    int            rc;

    if (c == NULL || (line == NULL && n != 0)) return CLARUS_E_ARG;
    if (n != 0 && line[n - 1] == '\r') n--;
    if (n == 0 || line[0] == '#') return 0;

    for (i = 0; i <= n; i++) {
        if (i < n && line[i] != '\t') continue;
        if (nf == MAXF) return ltsc_fail(err, errn, "more than sixteen fields");
        f[nf] = line + start;
        fn[nf] = i - start;
        nf++;
        start = i + 1;
    }

    if (fn[0] == 3 && memcmp(f[0], "g2p", 3) == 0)
        return ltsc_line_g2p(c, f, fn, nf, err, errn);
    if (fn[0] == 5 && memcmp(f[0], "chunk", 5) == 0)
        return ltsc_line_chunk(c, f, fn, nf, err, errn);
    if (fn[0] == 4 && memcmp(f[0], "lmap", 4) == 0)
        return ltsc_line_lmap(c, f, fn, nf, err, errn);
    if (fn[0] == 2 && memcmp(f[0], "qm", 2) == 0)
        return ltsc_line_qm(c, f, fn, nf, err, errn);
    if (fn[0] == 2 && memcmp(f[0], "qv", 2) == 0)
        return ltsc_line_qv(c, f, fn, nf, err, errn);

    if (c->g2p != NULL)
        return ltsc_fail(err, errn, "a g2p model cannot be mixed with rewrite rules");

    if (fn[0] == 3 && memcmp(f[0], "set", 3) == 0) {
        if (nf != 2) return ltsc_fail(err, errn, "a set line is: set, tab, the set's name");
        return ltsc_line_set(c, f[1], fn[1], err, errn);
    }
    if (fn[0] == 6 && memcmp(f[0], "budget", 6) == 0) {
        if (nf != 2) return ltsc_fail(err, errn, "a budget line is: budget, tab, a number of steps a letter");
        return ltsc_line_budget(c, f[1], fn[1], err, errn);
    }
    if (fn[0] == 5 && memcmp(f[0], "class", 5) == 0) {
        if (nf != 3) return ltsc_fail(err, errn, "a class line is: class, tab, its name, tab, its members");
        return ltsc_line_class(c, f[1], fn[1], f[2], fn[2], err, errn);
    }
    if (fn[0] == 4 && memcmp(f[0], "rule", 4) == 0) {
        ncls = c->ncls;
        rc = ltsc_line_rule(c, f, fn, nf, err, errn);
        if (rc < 0) c->ncls = ncls;             /* a refused rule leaves no class behind */
        return rc;
    }
    return ltsc_fail(err, errn, "a line begins with set, class, budget or rule");
}

int clarus_ltsc_text(clarus_ltsc *c, const uint8_t *text, size_t n, uint32_t *line_no,
                  char *err, size_t errn)
{
    size_t   start = 0, i;
    uint32_t no = 0;

    if (c == NULL || (text == NULL && n != 0)) return CLARUS_E_ARG;
    for (i = 0; i <= n; i++) {
        int rc;

        if (i < n && text[i] != '\n') continue;
        no++;
        if (i == n && start == n) break;            /* nothing after the last line feed */
        rc = clarus_ltsc_line(c, text + start, i - start, err, errn);
        if (rc < 0) {
            if (line_no != NULL) *line_no = no;
            return rc;
        }
        start = i + 1;
    }
    return 0;
}

int clarus_ltsc_finish(clarus_ltsc *c, uint8_t **section, size_t *size, char *err, size_t errn)
{
    uint64_t total;
    uint8_t *sec;
    uint32_t at, sets, classes;
    size_t   si, b;

    if (c == NULL || section == NULL || size == NULL) return CLARUS_E_ARG;
    *section = NULL;
    *size = 0;
    if (c->g2p != NULL) return ltsc_finish_g2p(c, section, size, err, errn);
    if (c->nset == 0) return ltsc_fail(err, errn, "no rule set: a rules file begins with a set line");

    sets    = CLARUS_LT_HEADER;
    classes = sets + (uint32_t)c->nset * CLARUS_LT_SET_SIZE;
    total   = (uint64_t)classes + (uint64_t)c->ncls * CLARUS_LT_CLASS_SIZE;
    for (si = 0; si < c->nset; si++) {
        const ltsc_set *s = &c->set[si];
        size_t          j;

        for (j = 0; j < s->nr; j++) total += s->r[j].size;
        for (b = 0; b < 256; b++)
            if (s->head[b] != LTSC_NONE) total += 2;        /* the nought that ends a list */
    }
    if (total > UINT32_MAX) return ltsc_fail(err, errn, "the rules section would pass 4 GiB");

    sec = calloc(1, (size_t)total);
    if (sec == NULL) return CLARUS_E_NOMEM;
    memcpy(sec, CLARUS_LT_MAGIC, 4);
    clarus_ld_put32(sec + 4, CLARUS_LT_VERSION);
    clarus_ld_put32(sec + 8, (uint32_t)total);
    clarus_ld_put32(sec + 12, (uint32_t)c->nset);
    clarus_ld_put32(sec + 16, c->ncls);
    clarus_ld_put32(sec + 20, sets);
    clarus_ld_put32(sec + 24, classes);
    memcpy(sec + classes, c->cls, (size_t)c->ncls * CLARUS_LT_CLASS_SIZE);

    at = classes + c->ncls * CLARUS_LT_CLASS_SIZE;
    for (si = 0; si < c->nset; si++) {
        const ltsc_set *s = &c->set[si];
        uint8_t        *rec = sec + sets + si * CLARUS_LT_SET_SIZE;
        uint64_t        worst = 0;

        memcpy(rec, s->name, CLARUS_LT_SET_NAME);
        clarus_ld_put32(rec + CLARUS_LT_SET_NAME + 4, (uint32_t)s->nr);
        for (b = 0; b < 256; b++) {
            uint64_t cost = 0;
            uint32_t j;

            if (s->head[b] == LTSC_NONE) continue;
            clarus_ld_put32(rec + CLARUS_LT_SET_GROUPS + 4 * b, at);
            for (j = s->head[b]; j != LTSC_NONE; j = s->r[j].next) {
                memcpy(sec + at, s->r[j].rec, s->r[j].size);
                at += s->r[j].size;
                cost += s->r[j].cost;
            }
            at += 2;                                        /* already nought */
            if (cost > worst) worst = cost;
        }
        /* The default budget, a letter: the place itself, and every rule of the fullest list
           tried and failed at its dearest. No word of at most CLARUS_LT_FREE_LEN letters needs more. */
        worst += 1;
        if (worst < s->floor) worst = s->floor;
        if (worst > UINT32_MAX) worst = UINT32_MAX;
        clarus_ld_put32(rec + CLARUS_LT_SET_NAME, (uint32_t)worst);
    }
    *section = sec;
    *size = (size_t)total;
    return 0;
}

static uint32_t ltsc_v2_ctx(const uint8_t *items, uint32_t nitems, uint8_t *out)
{
    uint32_t n = 0;

    for (uint32_t k = 0; k < nitems; k++) {
        uint8_t op  = items[2 * k];
        uint8_t arg = items[2 * k + 1];

        if (op == (CLARUS_LT_K_LIT | CLARUS_LT_Q_ONE) && arg < 0x80u) {
            if (out != NULL) out[n] = arg;
            n++;
        } else {
            if (out != NULL) {
                out[n]     = (uint8_t)(0x80u | op);
                out[n + 1] = arg;
            }
            n += 2;
        }
    }
    return n;
}

static uint32_t ltsc_v2_rule_size(const uint8_t *rec)
{
    uint32_t nmatch = rec[2], nleft = rec[3], nright = rec[4], nout = rec[5];
    const uint8_t *left  = rec + CLARUS_LT_RULE_HEAD + nmatch;
    const uint8_t *right = left + 2 * nleft;
    uint32_t lbytes = ltsc_v2_ctx(left, nleft, NULL);
    uint32_t rbytes = ltsc_v2_ctx(right, nright, NULL);

    if (nmatch == 1 && lbytes <= 31u && rbytes <= 31u && nout <= 15u)
        return 2u + lbytes + rbytes + nout;
    return 5u + (nmatch - 1u) + lbytes + rbytes + nout;
}

static uint32_t ltsc_v2_rule_write(const uint8_t *rec, uint8_t *dst)
{
    uint32_t nmatch = rec[2], nleft = rec[3], nright = rec[4], nout = rec[5];
    const uint8_t *match = rec + CLARUS_LT_RULE_HEAD;
    const uint8_t *left  = match + nmatch;
    const uint8_t *right = left + 2 * nleft;
    const uint8_t *out   = right + 2 * nright;
    uint8_t lbuf[2 * CLARUS_LT_ITEMS_MAX], rbuf[2 * CLARUS_LT_ITEMS_MAX];
    uint32_t lbytes = ltsc_v2_ctx(left, nleft, lbuf);
    uint32_t rbytes = ltsc_v2_ctx(right, nright, rbuf);
    uint32_t at = 0;

    if (nmatch == 1 && lbytes <= 31u && rbytes <= 31u && nout <= 15u) {
        uint32_t h14 = (lbytes << 9) | (rbytes << 4) | nout;

        dst[at++] = (uint8_t)(0x40u | (h14 >> 8));
        dst[at++] = (uint8_t)(h14 & 0xFFu);
    } else {
        dst[at++] = 0x80u;
        dst[at++] = (uint8_t)nmatch;
        dst[at++] = (uint8_t)lbytes;
        dst[at++] = (uint8_t)rbytes;
        dst[at++] = (uint8_t)nout;
        if (nmatch > 1) {
            memcpy(dst + at, match + 1, nmatch - 1u);
            at += nmatch - 1u;
        }
    }
    if (lbytes > 0) { memcpy(dst + at, lbuf, lbytes); at += lbytes; }
    if (rbytes > 0) { memcpy(dst + at, rbuf, rbytes); at += rbytes; }
    if (nout > 0)   { memcpy(dst + at, out, nout);    at += nout; }
    return at;
}

int clarus_ltsc_finish_v2(clarus_ltsc *c, uint8_t **section, size_t *size, char *err, size_t errn)
{
    uint64_t total;
    uint8_t *sec;
    uint32_t at, sets, classes;
    size_t   si, b;

    if (c == NULL || section == NULL || size == NULL) return CLARUS_E_ARG;
    *section = NULL;
    *size = 0;
    if (c->g2p != NULL) return ltsc_finish_g2p(c, section, size, err, errn);
    if (c->nset == 0) return ltsc_fail(err, errn, "no rule set: a rules file begins with a set line");

    sets    = CLARUS_LT_HEADER;
    classes = sets + (uint32_t)c->nset * CLARUS_LT_SET_SIZE;
    total   = (uint64_t)classes + (uint64_t)c->ncls * CLARUS_LT_CLASS_SIZE;
    for (si = 0; si < c->nset; si++) {
        const ltsc_set *s = &c->set[si];
        size_t          j;

        for (j = 0; j < s->nr; j++) total += ltsc_v2_rule_size(s->r[j].rec);
        for (b = 0; b < 256; b++)
            if (s->head[b] != LTSC_NONE) total += 1;        /* the 0x00 byte that ends a list */
    }
    if (total > UINT32_MAX) return ltsc_fail(err, errn, "the rules section would pass 4 GiB");

    sec = calloc(1, (size_t)total);
    if (sec == NULL) return CLARUS_E_NOMEM;
    memcpy(sec, CLARUS_LT_MAGIC, 4);
    clarus_ld_put32(sec + 4, CLARUS_LT_VERSION_V2);
    clarus_ld_put32(sec + 8, (uint32_t)total);
    clarus_ld_put32(sec + 12, (uint32_t)c->nset);
    clarus_ld_put32(sec + 16, c->ncls);
    clarus_ld_put32(sec + 20, sets);
    clarus_ld_put32(sec + 24, classes);
    memcpy(sec + classes, c->cls, (size_t)c->ncls * CLARUS_LT_CLASS_SIZE);

    at = classes + c->ncls * CLARUS_LT_CLASS_SIZE;
    for (si = 0; si < c->nset; si++) {
        const ltsc_set *s = &c->set[si];
        uint8_t        *rec = sec + sets + si * CLARUS_LT_SET_SIZE;
        uint64_t        worst = 0;

        memcpy(rec, s->name, CLARUS_LT_SET_NAME);
        clarus_ld_put32(rec + CLARUS_LT_SET_NAME + 4, (uint32_t)s->nr);
        for (b = 0; b < 256; b++) {
            uint64_t cost = 0;
            uint32_t j;

            if (s->head[b] == LTSC_NONE) continue;
            clarus_ld_put32(rec + CLARUS_LT_SET_GROUPS + 4 * b, at);
            for (j = s->head[b]; j != LTSC_NONE; j = s->r[j].next) {
                at += ltsc_v2_rule_write(s->r[j].rec, sec + at);
                cost += s->r[j].cost;
            }
            at += 1;                                        /* already nought */
            if (cost > worst) worst = cost;
        }
        worst += 1;
        if (worst < s->floor) worst = s->floor;
        if (worst > UINT32_MAX) worst = UINT32_MAX;
        clarus_ld_put32(rec + CLARUS_LT_SET_NAME, (uint32_t)worst);
    }
    *section = sec;
    *size = (size_t)total;
    return 0;
}

/* ---- the adapter to clarus-datac ----------------------------------------------------------------------- */
#ifdef CLARUS_HOST_TOOL
#include "datac.h"

static int lts_compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    clarus_ltsc *c = clarus_ltsc_new();
    uint8_t  *sec = NULL;
    size_t    size = 0;
    char      err[200];
    int       bad = 0;

    if (c == NULL) {
        clarus_datac_error(dc, NULL, 0, "out of memory");
        return -1;
    }
    for (int i = 0; i < nfile; i++)
        for (int j = 0; j < file[i]->nline; j++) {
            const clarus_datac_line *l = &file[i]->line[j];

            if (clarus_ltsc_line(c, (const uint8_t *)l->text, l->len, err, sizeof err) != 0) {
                clarus_datac_error(dc, file[i], l->no, "%s", err);
                bad = 1;
            }
        }
    if (!bad && clarus_ltsc_finish_v2(c, &sec, &size, err, sizeof err) != 0) {
        clarus_datac_error(dc, NULL, 0, "lts: %s", err);
        bad = 1;
    }
    if (!bad) clarus_datac_emit(dc, "lts", sec, size, 0, CLARUS_PK_LAYOUT);
    free(sec);
    clarus_ltsc_free(c);
    return bad ? -1 : 0;
}

const clarus_datac_kind clarus_datac_kind_lts = { "lts", CLARUS_DP_WORDS, lts_compile, NULL };
#endif
