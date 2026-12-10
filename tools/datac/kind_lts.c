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

struct clarus_ltsc {
    ltsc_set   *set;
    size_t      nset, capset;
    size_t      cur;            /* the set rules go to; meaningful once nset != 0                 */
    ltsc_named *named;
    size_t      nnamed, capnamed;
    uint8_t     cls[CLARUS_LT_CLASS_MAX][CLARUS_LT_CLASS_SIZE];   /* the classes rules use, by number   */
    unsigned    ncls;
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
