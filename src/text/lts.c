/*
 * text/lts.c -- the letter-to-sound interpreter: ordered rewrite rules with contexts, under a
 * step budget.
 *
 * Contract: text/lex.h (clarus_lts_run says what a rule set does). Layout of the section:
 * text/lexdata.h.
 *
 * Why it terminates, on any word and any section. The place in the word moves forward by at least
 * one byte for every rule applied and for every byte no rule applies to; a rule list is walked
 * forward by a record's own size, which is never 0, and ends at the section's end at the latest;
 * a context reads one symbol of the word at a time, outwards, and stops at the edge. So nothing
 * loops. What the budget adds is a bound on the time: every one of those movements is a step,
 * each step is a bounded amount of work, and the step that would pass the budget is not taken.
 *
 * A context is matched without going back over the word. It is a sequence of at most 31 items,
 * each taken once, at most once or any number of times, so the places a match can have reached
 * after some symbols are a set of at most 32 positions in the sequence, which fits a word of
 * bits; each symbol read turns one such set into the next. A context of items that all repeat,
 * against a long run of one letter, therefore costs one step a letter and not a number that
 * doubles with every item, which is what makes the cost of a rule something its compiler can
 * state (the set's default budget).
 */
#include <string.h>

#include "text/lex.h"
#include "text/lex_int.h"

int clarus_lt_open(clarus_lt_view *v, const void *sec, size_t n)
{
    const uint8_t *p = sec;
    uint32_t       ver, size, nset, nclass, sets, classes;

    if (v == NULL || p == NULL) return CLARUS_E_ARG;
    if (n < CLARUS_LT_HEADER || memcmp(p, CLARUS_LT_MAGIC, 4) != 0) return CLARUS_E_DATA;
    ver     = clarus_ld_u32(p + 4);
    if (ver == CLARUS_LT_VERSION_V3) return clarus_g2p_open(v, sec, n);
    if (ver != CLARUS_LT_VERSION && ver != CLARUS_LT_VERSION_V2) return CLARUS_E_DATA;
    size    = clarus_ld_u32(p + 8);
    nset    = clarus_ld_u32(p + 12);
    nclass  = clarus_ld_u32(p + 16);
    sets    = clarus_ld_u32(p + 20);
    classes = clarus_ld_u32(p + 24);
    if (size < CLARUS_LT_HEADER || size > n) return CLARUS_E_DATA;
    if (nset > CLARUS_LT_SETS_MAX || nclass > CLARUS_LT_CLASS_MAX) return CLARUS_E_DATA;
    if (sets < CLARUS_LT_HEADER || sets > size || (size - sets) / CLARUS_LT_SET_SIZE < nset) return CLARUS_E_DATA;
    if (classes < CLARUS_LT_HEADER || classes > size || (size - classes) / CLARUS_LT_CLASS_SIZE < nclass)
        return CLARUS_E_DATA;
    memset(v, 0, sizeof *v);
    v->p       = p;
    v->size    = size;
    v->version = ver;
    v->nset    = nset;
    v->nclass  = nclass;
    v->sets    = sets;
    v->classes = classes;
    return 0;
}

uint32_t clarus_lt_budget(const clarus_lt_view *v, uint32_t set, size_t n)
{
    uint64_t per, b;

    if (v == NULL || set >= v->nset) return 0;
    if (v->version == CLARUS_LT_VERSION_V3) return clarus_g2p_budget(v, n);
    if (n >= CLARUS_LTS_BUDGET_CEIL) return CLARUS_LTS_BUDGET_CEIL;
    per = clarus_ld_u32(v->p + v->sets + set * CLARUS_LT_SET_SIZE + CLARUS_LT_SET_NAME);
    if (per == 0) per = 1;
    b = per * (uint64_t)n;                      /* below 2^32 * 10^8: no overflow */
    if (b < 1) b = 1;
    return b > CLARUS_LTS_BUDGET_CEIL ? CLARUS_LTS_BUDGET_CEIL : (uint32_t)b;
}

int clarus_lt_set(const clarus_lt_view *v, const char *name)
{
    size_t   len;
    uint32_t i;

    if (v == NULL || name == NULL) return -1;
    if (v->version == CLARUS_LT_VERSION_V3) return strcmp(name, "default") == 0 ? 0 : -1;
    len = strlen(name);
    if (len == 0 || len >= CLARUS_LT_SET_NAME) return -1;
    for (i = 0; i < v->nset; i++) {
        const uint8_t *rec = v->p + v->sets + i * CLARUS_LT_SET_SIZE;

        if (memcmp(rec, name, len) == 0 && rec[len] == 0) return (int)i;
    }
    return -1;
}

/* ---- a rule record, checked ---------------------------------------------------------------------- */

typedef struct lt_rule {
    uint32_t       size;
    uint32_t       nmatch, nleft, nright, nout;
    const uint8_t *match, *left, *right, *out;
} lt_rule;

/* The rule record at offset g of a list: 1 and *r; 0 at the list's end; CLARUS_E_DATA. */
static int lt_rule_at(const clarus_lt_view *v, uint32_t g, lt_rule *r)
{
    const uint8_t *rec;

    if (g > v->size || v->size - g < 2) return CLARUS_E_DATA;
    rec = v->p + g;
    r->size = clarus_ld_u16(rec);
    if (r->size == 0) return 0;
    if (r->size < CLARUS_LT_RULE_HEAD || r->size > v->size - g) return CLARUS_E_DATA;
    r->nmatch = rec[2];
    r->nleft  = rec[3];
    r->nright = rec[4];
    r->nout   = rec[5];
    if (r->nmatch == 0 || r->nleft > CLARUS_LT_ITEMS_MAX || r->nright > CLARUS_LT_ITEMS_MAX) return CLARUS_E_DATA;
    if (CLARUS_LT_RULE_HEAD + r->nmatch + 2 * r->nleft + 2 * r->nright + r->nout != r->size) return CLARUS_E_DATA;
    r->match = rec + CLARUS_LT_RULE_HEAD;
    r->left  = r->match + r->nmatch;
    r->right = r->left + 2 * r->nleft;
    r->out   = r->right + 2 * r->nright;
    return 1;
}

/* Is the item one this library reads, naming a class that exists? */
static bool lt_item_ok(const clarus_lt_view *v, const uint8_t *it)
{
    unsigned op = it[0];

    if ((op & ~(unsigned)(CLARUS_LT_K_MASK | CLARUS_LT_Q_MASK)) != 0) return false;
    if ((op & CLARUS_LT_Q_MASK) > CLARUS_LT_Q_STAR) return false;
    switch (op & CLARUS_LT_K_MASK) {
    case CLARUS_LT_K_LIT:   return true;
    case CLARUS_LT_K_CLASS: return it[1] < v->nclass;
    default:             return false;
    }
}

/* Version 2 rule record at offset g: nleft and nright hold byte lengths of the compact contexts,
   and match holds match[1..nmatch-1] (match[0] is the group byte). */
static int lt_v2_rule_at(const clarus_lt_view *v, uint32_t g, lt_rule *r)
{
    uint8_t b0;

    if (g >= v->size) return CLARUS_E_DATA;
    b0 = v->p[g];
    if (b0 == 0) return 0;
    if ((b0 & 0xC0u) == 0x40u) {
        uint32_t h14;

        if (v->size - g < 2) return CLARUS_E_DATA;
        h14 = ((uint32_t)(b0 & 0x3Fu) << 8) | v->p[g + 1];
        r->nmatch = 1;
        r->nleft  = (h14 >> 9) & 0x1Fu;
        r->nright = (h14 >> 4) & 0x1Fu;
        r->nout   = h14 & 0x0Fu;
        r->size   = 2u + r->nleft + r->nright + r->nout;
        if (r->size > v->size - g) return CLARUS_E_DATA;
        r->match = v->p + g + 2;
        r->left  = v->p + g + 2;
        r->right = r->left + r->nleft;
        r->out   = r->right + r->nright;
        return 1;
    }
    if (b0 == 0x80u) {
        if (v->size - g < 5) return CLARUS_E_DATA;
        r->nmatch = v->p[g + 1];
        r->nleft  = v->p[g + 2];
        r->nright = v->p[g + 3];
        r->nout   = v->p[g + 4];
        if (r->nmatch == 0 || r->nleft > 2 * CLARUS_LT_ITEMS_MAX || r->nright > 2 * CLARUS_LT_ITEMS_MAX)
            return CLARUS_E_DATA;
        r->size = 5u + (r->nmatch - 1u) + r->nleft + r->nright + r->nout;
        if (r->size > v->size - g) return CLARUS_E_DATA;
        r->match = v->p + g + 5;
        r->left  = r->match + (r->nmatch - 1u);
        r->right = r->left + r->nleft;
        r->out   = r->right + r->nright;
        return 1;
    }
    return CLARUS_E_DATA;
}

/* Decodes a version 2 compact context stream into 2-byte (op, arg) items for lt_context. */
static int lt_v2_decode_ctx(const clarus_lt_view *v, const uint8_t *src, uint32_t nbytes,
                            uint8_t *dst, unsigned *nitems)
{
    uint32_t p = 0;
    unsigned k = 0;

    while (p < nbytes) {
        uint8_t b = src[p++];

        if (k >= CLARUS_LT_ITEMS_MAX) return CLARUS_E_DATA;
        if ((b & 0x80u) == 0) {
            dst[2 * k]     = CLARUS_LT_K_LIT | CLARUS_LT_Q_ONE;
            dst[2 * k + 1] = b;
        } else {
            if (p >= nbytes) return CLARUS_E_DATA;
            dst[2 * k]     = (uint8_t)(b & 0x7Fu);
            dst[2 * k + 1] = src[p++];
            if (!lt_item_ok(v, dst + 2 * k)) return CLARUS_E_DATA;
        }
        k++;
    }
    *nitems = k;
    return 0;
}

/* ---- a run -------------------------------------------------------------------------------------- */

typedef struct lt_run {
    const clarus_lt_view *v;
    const uint8_t     *in;
    size_t             n;
    uint32_t           budget, steps;
} lt_run;

/* Takes one step, unless it would pass the budget. */
static inline int lt_step(lt_run *r)
{
    if (r->steps >= r->budget) return CLARUS_E_LIMIT;
    r->steps++;
    return 0;
}

/* Does the item take the symbol (a byte value, or CLARUS_LT_BOUNDARY)? */
static inline bool lt_takes(const clarus_lt_view *v, const uint8_t *it, unsigned sym)
{
    const uint8_t *bits;

    if ((it[0] & CLARUS_LT_K_MASK) == CLARUS_LT_K_LIT) return sym == it[1];
    bits = v->p + v->classes + (uint32_t)it[1] * CLARUS_LT_CLASS_SIZE;
    return ((bits[sym >> 3] >> (sym & 7)) & 1u) != 0;
}

/* Everything reachable from the positions of s by leaving out items that may be left out. Bit j
   of s: the first j items have been read. */
static inline uint32_t lt_close(uint32_t s, uint32_t skip, unsigned k)
{
    unsigned j;

    for (j = 0; j < k; j++)
        if (((s & skip) >> j) & 1u) s |= 1u << (j + 1);
    return s;
}

/*
 * Can the k items at `it` be read from the word, starting at place `at` and moving by dir (-1 or
 * +1) a symbol? Place -1 and place n hold the edge; beyond them is nothing. 1, 0, or a negative
 * error (CLARUS_E_LIMIT, CLARUS_E_DATA).
 */
static int lt_context(lt_run *r, const uint8_t *it, unsigned k, ptrdiff_t at, int dir)
{
    uint32_t skip = 0, star = 0, s;
    uint32_t done = 1u << k;                    /* k <= 31 */
    unsigned j;

    for (j = 0; j < k; j++) {
        unsigned q = it[2 * j] & CLARUS_LT_Q_MASK;

        if (!lt_item_ok(r->v, it + 2 * j)) return CLARUS_E_DATA;
        if (q != CLARUS_LT_Q_ONE)  skip |= 1u << j;
        if (q == CLARUS_LT_Q_STAR) star |= 1u << j;
    }
    s = lt_close(1u, skip, k);
    for (;;) {
        unsigned sym;
        uint32_t t = 0;
        int      rc;

        if (s & done) return 1;
        if (at >= 0 && (size_t)at < r->n)             sym = r->in[at];
        else if (at == -1 || (size_t)at == r->n)      sym = CLARUS_LT_BOUNDARY;
        else                                          return 0;
        rc = lt_step(r);
        if (rc < 0) return rc;
        for (j = 0; j < k; j++) {
            if (((s >> j) & 1u) == 0 || !lt_takes(r->v, it + 2 * j, sym)) continue;
            t |= ((star >> j) & 1u) ? (1u << j) : (1u << (j + 1));
        }
        s = lt_close(t, skip, k);
        if (s == 0) return 0;
        at += dir;
    }
}

int clarus_lt_exec(const clarus_lt_view *v, uint32_t set, const uint8_t *letters, size_t n,
                uint32_t budget, const clarus_lt_sink *sink, clarus_lts_info *info)
{
    lt_run         r;
    const uint8_t *groups;
    uint32_t       applied = 0, unread = 0;
    size_t         at = 0;
    int            rc = 0;

    if (info != NULL) memset(info, 0, sizeof *info);
    if (v == NULL || sink == NULL || sink->emit == NULL || (letters == NULL && n != 0)) return CLARUS_E_ARG;
    if (set >= v->nset) return CLARUS_E_DATA;
    if (v->version == CLARUS_LT_VERSION_V3) return clarus_g2p_exec(v, letters, n, budget, sink, info);
    r.v      = v;
    r.in     = letters;
    r.n      = n;
    r.budget = budget != 0 ? budget : clarus_lt_budget(v, set, n);
    r.steps  = 0;
    groups   = v->p + v->sets + set * CLARUS_LT_SET_SIZE + CLARUS_LT_SET_GROUPS;

    while (at < n && rc == 0) {
        uint32_t g = clarus_ld_u32(groups + 4 * (uint32_t)letters[at]);
        uint32_t ordinal = 0;
        bool     read = false;

        rc = lt_step(&r);                               /* a place visited */
        while (rc == 0 && g != 0 && !read) {
            lt_rule rule;
            int     have = v->version == CLARUS_LT_VERSION_V2 ? lt_v2_rule_at(v, g, &rule)
                                                              : lt_rule_at(v, g, &rule);

            if (have <= 0) { rc = have; break; }
            rc = lt_step(&r);                           /* a rule tried */
            if (rc < 0) break;
            if (rule.nmatch <= n - at &&
                (v->version == CLARUS_LT_VERSION_V2
                     ? (rule.nmatch == 1 || memcmp(letters + at + 1, rule.match, rule.nmatch - 1) == 0)
                     : memcmp(letters + at, rule.match, rule.nmatch) == 0)) {
                int m;

                if (v->version == CLARUS_LT_VERSION_V2) {
                    uint8_t  dec[2 * CLARUS_LT_ITEMS_MAX];
                    unsigned dk = 0;

                    m = lt_v2_decode_ctx(v, rule.left, rule.nleft, dec, &dk);
                    if (m == 0) m = lt_context(&r, dec, dk, (ptrdiff_t)at - 1, -1);
                    if (m == 1) {
                        m = lt_v2_decode_ctx(v, rule.right, rule.nright, dec, &dk);
                        if (m == 0) m = lt_context(&r, dec, dk, (ptrdiff_t)(at + rule.nmatch), +1);
                    }
                } else {
                    m = lt_context(&r, rule.left, rule.nleft, (ptrdiff_t)at - 1, -1);
                    if (m == 1) m = lt_context(&r, rule.right, rule.nright, (ptrdiff_t)(at + rule.nmatch), +1);
                }
                if (m < 0) { rc = m; break; }
                if (m == 1) {
                    if (sink->rule != NULL) sink->rule(sink->ctx, at, rule.nmatch, ordinal);
                    rc = sink->emit(sink->ctx, rule.out, rule.nout);
                    if (rc > 0) rc = 0;
                    at += rule.nmatch;
                    applied++;
                    read = true;
                }
            }
            g += rule.size;
            ordinal++;
        }
        if (rc == 0 && !read) { unread++; at++; }
    }
    if (info != NULL) {
        info->steps   = r.steps;
        info->applied = applied;
        info->unread  = unread;
    }
    return rc;
}

int clarus_lt_validate(const clarus_lt_view *v)
{
    uint32_t s, b, i;

    if (v == NULL) return CLARUS_E_ARG;
    if (v->version == CLARUS_LT_VERSION_V3) return clarus_g2p_validate(v);
    if (v->nset == 0) return CLARUS_E_DATA;
    for (i = 0; i < v->nclass; i++) {
        const uint8_t *bits = v->p + v->classes + i * CLARUS_LT_CLASS_SIZE;

        /* Symbols 0 to 256 are bits 0 to 256; the rest of the 36 bytes is nought. */
        if ((bits[32] & 0xFEu) != 0 || bits[33] != 0 || bits[34] != 0 || bits[35] != 0) return CLARUS_E_DATA;
    }
    for (s = 0; s < v->nset; s++) {
        const uint8_t *rec = v->p + v->sets + s * CLARUS_LT_SET_SIZE;
        uint32_t       nrule = 0;

        if (rec[0] == 0 || memchr(rec, 0, CLARUS_LT_SET_NAME) == NULL) return CLARUS_E_DATA;
        if (clarus_ld_u32(rec + CLARUS_LT_SET_NAME) == 0) return CLARUS_E_DATA;
        for (b = 0; b < 256; b++) {
            uint32_t g = clarus_ld_u32(rec + CLARUS_LT_SET_GROUPS + 4 * b);

            while (g != 0) {
                lt_rule rule;
                int     have = v->version == CLARUS_LT_VERSION_V2 ? lt_v2_rule_at(v, g, &rule)
                                                                  : lt_rule_at(v, g, &rule);

                if (have < 0) return have;
                if (have == 0) break;
                if (v->version == CLARUS_LT_VERSION_V2) {
                    uint8_t  dec[2 * CLARUS_LT_ITEMS_MAX];
                    unsigned dk = 0;

                    if (lt_v2_decode_ctx(v, rule.left, rule.nleft, dec, &dk) < 0 ||
                        lt_v2_decode_ctx(v, rule.right, rule.nright, dec, &dk) < 0)
                        return CLARUS_E_DATA;
                } else {
                    if (rule.match[0] != b) return CLARUS_E_DATA;
                    for (i = 0; i < rule.nleft; i++)
                        if (!lt_item_ok(v, rule.left + 2 * i)) return CLARUS_E_DATA;
                    for (i = 0; i < rule.nright; i++)
                        if (!lt_item_ok(v, rule.right + 2 * i)) return CLARUS_E_DATA;
                }
                nrule++;
                g += rule.size;
            }
        }
        if (nrule != clarus_ld_u32(rec + CLARUS_LT_SET_NAME + 4)) return CLARUS_E_DATA;
    }
    return 0;
}

/* ---- text/lex.h --------------------------------------------------------------------------------- */

/* The language's rules: 1 and the view, 0 if its pack has none, or a negative error. */
static int lt_section(const clarus_langdata *L, clarus_lt_view *v)
{
    const clarus_pk_dirent *d;
    int                  rc;

    if (L->pack.base == NULL) return 0;
    d = clarus_pack_find(&L->pack, "lts");
    if (d == NULL) return 0;
    rc = clarus_lt_open(v, clarus_pack_data(&L->pack, d), d->size);
    return rc < 0 ? rc : 1;
}

static int lt_append(void *ctx, const uint8_t *bytes, size_t n)
{
    return n == 0 ? 0 : clarus_buf_append(ctx, bytes, n);
}

int clarus_lts_run_info(const clarus_langdata *L, int ruleset, const uint8_t *letters, size_t n,
                     uint32_t budget, clarus_buf *out, clarus_lts_info *info)
{
    clarus_lt_view v;
    clarus_lt_sink sink = { lt_append, NULL, out };
    size_t      mark;
    int         rc;

    if (info != NULL) memset(info, 0, sizeof *info);
    if (L == NULL || out == NULL || (letters == NULL && n != 0)) return CLARUS_E_ARG;
    rc = lt_section(L, &v);
    if (rc < 0) return rc;
    if (rc == 0 || ruleset < 0 || (uint32_t)ruleset >= v.nset) return CLARUS_E_DATA;
    mark = out->len;
    rc = clarus_lt_exec(&v, (uint32_t)ruleset, letters, n, budget, &sink, info);
    if (rc < 0 && out->p != NULL && out->len > mark) {
        out->len = mark;                    /* *out is what it was */
        out->p[mark] = 0;
    }
    return rc;
}

int clarus_lts_run(const clarus_langdata *L, int ruleset, const uint8_t *letters, size_t n,
                uint32_t budget, clarus_buf *out)
{
    return clarus_lts_run_info(L, ruleset, letters, n, budget, out, NULL);
}

typedef struct lt_where {
    clarus_buf *out;
    size_t  *at;
} lt_where;

static void lt_where_rule(void *ctx, size_t at, uint32_t nmatch, uint32_t ordinal)
{
    lt_where *w = ctx;

    (void)nmatch;
    (void)ordinal;
    w->at[at] = w->out->len;
}

static int lt_where_emit(void *ctx, const uint8_t *bytes, size_t n)
{
    return lt_append(((lt_where *)ctx)->out, bytes, n);
}

int clarus_lts_run_at(const clarus_langdata *L, int ruleset, const uint8_t *letters, size_t n,
                   uint32_t budget, clarus_buf *out, size_t *at)
{
    clarus_lt_view v;
    lt_where    w = { out, at };
    clarus_lt_sink sink = { lt_where_emit, lt_where_rule, &w };
    size_t      mark;
    int         rc;

    if (L == NULL || out == NULL || at == NULL || (letters == NULL && n != 0)) return CLARUS_E_ARG;
    rc = lt_section(L, &v);
    if (rc < 0) return rc;
    if (rc == 0 || ruleset < 0 || (uint32_t)ruleset >= v.nset) return CLARUS_E_DATA;
    mark = out->len;
    for (size_t i = 0; i < n; i++) at[i] = SIZE_MAX;
    rc = clarus_lt_exec(&v, (uint32_t)ruleset, letters, n, budget, &sink, NULL);
    if (rc < 0) {
        if (out->p != NULL && out->len > mark) {
            out->len = mark;
            out->p[mark] = 0;
        }
        return rc;
    }
    at[n] = out->len;
    for (size_t i = n; i-- > 0;)
        if (at[i] == SIZE_MAX) at[i] = at[i + 1];
    return 0;
}

int clarus_lts_rulesets(const clarus_langdata *L)
{
    clarus_lt_view v;
    int         rc;

    if (L == NULL) return CLARUS_E_ARG;
    rc = lt_section(L, &v);
    if (rc <= 0) return rc;
    return (int)v.nset;
}

int clarus_lts_ruleset(const clarus_langdata *L, const char *name)
{
    clarus_lt_view v;
    int         rc;

    if (L == NULL || name == NULL) return CLARUS_E_ARG;
    rc = lt_section(L, &v);
    if (rc < 0) return rc;
    if (rc == 0) return CLARUS_E_DATA;
    rc = clarus_lt_set(&v, name);
    return rc < 0 ? CLARUS_E_DATA : rc;
}

bool clarus_lts_is_g2p(const clarus_langdata *L)
{
    clarus_lt_view v;

    if (L == NULL) return false;
    return lt_section(L, &v) == 1 && v.version == CLARUS_LT_VERSION_V3;
}
