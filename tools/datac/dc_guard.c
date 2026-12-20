/*
 * dc_guard.c -- prove a conditional rule and preserve its diagnostic IDs.
 * Every old and new predicate is constant between consecutive cuts of
 * its input. One point per Cartesian cell therefore covers all int32_t
 * feature vectors, including edge values and impossible combinations.
 */
#include <stdlib.h>
#include <string.h>

#include "dc_select.h"

typedef struct axis {
    const char *name;
    int pos;
    int32_t *cut;
    size_t n, index;
} axis;

typedef struct grid {
    axis axes[CLARUS_CLM_POS_MAX];
    unsigned count;
    int32_t v[CLARUS_CLM_POS_MAX];
} grid;

static int compare_i32(const void *left, const void *right)
{
    int32_t a = *(const int32_t *)left, b = *(const int32_t *)right;
    return (a > b) - (a < b);
}

/* Thresholds split at the threshold. A set member or equality splits
   immediately before the value and again immediately after it. */
static void make_grid(clarus_datac *dc, const dc_reference *ref, int nref, const dc_predicate *tests, int terms, grid *r)
{
    memset(r, 0, sizeof *r);
    int end = nref + terms;
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < end; i++) {
            const dc_predicate *t = i < nref ? &ref[i].test : &tests[i - nref];
            if (t->op == CLM_N_LEAF)
                continue;
            unsigned j = 0;
            while (j < r->count && r->axes[j].pos != t->pos)
                j++;
            axis *a = &r->axes[j];
            if (j == r->count) {
                a->pos = t->pos;
                a->name = t->name;
                r->count++;
            }
            int n = t->op == CLM_N_IN ? t->n : 1;
            if (pass == 0) {
                a->n += 2u * (size_t)n;
                continue;
            }
            for (int k = 0; k < n; k++) {
                int32_t x = t->op == CLM_N_IN ? t->members[k] : t->arg;
                a->cut[a->n++] = x;
                if (t->op != CLM_N_LT && x < INT32_MAX)
                    a->cut[a->n++] = x + 1;
            }
        }
        for (unsigned j = 0; j < r->count; j++) {
            axis *a = &r->axes[j];
            if (!pass) {
                a->cut = clarus_datac_alloc(dc, (a->n + 1) * sizeof *a->cut);
                a->n = 1;
                a->cut[0] = INT32_MIN;
            } else {
                size_t n = 1;
                qsort(a->cut, a->n, sizeof *a->cut, compare_i32);
                for (size_t k = 1; k < a->n; k++)
                    if (a->cut[k] != a->cut[n - 1])
                        a->cut[n++] = a->cut[k];
                a->n = n;
                /* Prefer a small nonnegative witness in a region
                   crossing zero, e.g. segment one after a stop. */
                for (size_t k = 0; k < n; k++) {
                    if (a->cut[k] <= 0 && (k + 1 == n || a->cut[k + 1] > 0))
                        a->cut[k] = k + 1 == n || a->cut[k + 1] > 1 ? 1 : 0;
                }
                r->v[a->pos] = a->cut[0];
            }
        }
    }
}

static bool advance(grid *r)
{
    for (unsigned j = 0; j < r->count; j++) {
        axis *a = &r->axes[j];
        if (++a->index == a->n)
            a->index = 0;
        r->v[a->pos] = a->cut[a->index];
        if (a->index)
            return true;
    }
    return false;
}

static bool test(const dc_predicate *p, const int32_t *v)
{
    int32_t x = v[p->pos];
    switch (p->op) {
    case CLM_N_LT: return x < p->arg;
    case CLM_N_EQ: return x == p->arg;
    case CLM_G_NE: return x != p->arg;
    default:
        for (int i = 0; i < p->n; i++)
            if (p->members[i] == x)
                return true;
        return false;
    }
}

static const dc_reference *reference(const dc_reference *root, const int32_t *v)
{
    const dc_reference *n = root;
    while (n->test.op != CLM_N_LEAF)
        n = test(&n->test, v) ? n + 1 : root + n->no;
    return n;
}

static unsigned key(const dc_guard *g, const int32_t *v)
{
    unsigned bits = 0;
    for (unsigned j = 0; j < g->result.total; j++)
        if (test(&g->tests[j], v))
            bits |= 1u << j;
    return bits;
}

static int predict(const dc_guard *g, unsigned bits)
{
    unsigned mask = (1u << g->result.terms) - 1;
    return (bits & mask) == mask ? g->result.yes : g->result.no;
}

static void witness(const clarus_datac *dc, const grid *r)
{
    for (unsigned i = 0; i < r->count; i++) {
        const char *name = r->axes[i].name;
        int32_t x = r->v[r->axes[i].pos];
        fprintf(stderr, "  %s=%d", name, (int)x);
        if (!strcmp(name, "snd_prev") && x >= 0 && x < dc->nsound)
            fprintf(stderr, " (%.5s)", dc->sound[x].name);
        fputc('\n', stderr);
    }
}

/* The truth bits usually identify the old entry uniquely. Two stop
   rules combine overlapping sound sets. Retain one distinguishing
   predicate for diagnostics only if the authored conditions merge
   different entry IDs. Normal synthesis never executes this test. */
bool dc_guard_prepare(clarus_datac *dc, const dc_setting *d)
{
    dc_guard *g = d->guard;
    grid r;
    make_grid(dc, g->ref, g->nref, g->tests, g->result.terms, &r);
    g->result.total = g->result.terms;
    for (int i = -1; i < g->nref; i++) {
        if (i >= 0) {
            dc_predicate p = g->ref[i].test;
            if (g->result.terms == CLM_G_MAX)
                break;
            if (p.op == CLM_N_LEAF || (p.op != CLM_N_IN && (p.arg < INT16_MIN || p.arg > INT16_MAX)))
                continue;
            g->tests[g->result.terms] = p;
            g->result.total = g->result.terms + 1;
        }
        unsigned seen = 0;
        bool conflict = false;
        memset(g->entries, 0, sizeof g->entries);
        do {
            const dc_reference *n = reference(g->ref, r.v);
            unsigned k = key(g, r.v);
            if (i < 0 && dc->check && predict(g, k) != n->test.arg) {
                clarus_datac_error(dc, d->file, d->line, "%s differs from timing model (%d instead of %d)",
                                   d->name, predict(g, k), n->test.arg);
                witness(dc, &r);
                return false;
            }
            if ((seen & (1u << k)) && g->entries[k] != n->no)
                conflict = true;
            g->entries[k] = (uint8_t)n->no;
            seen |= 1u << k;
        } while (advance(&r));
        if (!conflict)
            return true;
    }
    if (dc->check) {
        clarus_datac_error(dc, d->file, d->line, "%s cannot distinguish reference entries", d->name);
        return false;
    }
    /* A deliberate change may remove a distinction that the original
       measured model made. Give the edited program match/miss entries. */
    g->result.total = g->result.terms;
    g->nentry = 2;
    unsigned match = (1u << g->result.terms) - 1;
    memset(g->entries, 1, sizeof g->entries);
    g->entries[match] = 0;
    return true;
}

void dc_guard_vector(clarus_datac *dc, const dc_setting *d, const int32_t *features,
                     int32_t *want, uint32_t *entry)
{
    const dc_guard *g = d->guard;
    const dc_reference *n = reference(g->ref, features);
    if (*want != n->test.arg || (*entry != CLM_NO_ENTRY && *entry != n->no))
        clarus_datac_error(dc, d->file, d->line, "check disagrees with reference '%s'", d->name);
    unsigned bits = key(g, features);
    *want = predict(g, bits);
    if (*entry != CLM_NO_ENTRY)
        *entry = g->entries[bits];
}

/* Check the serialized program twice. The hot path short-circuits.
   Inspection uses all truth bits and must reproduce the leaf number. */
void dc_guard_check(clarus_datac *dc, const dc_setting *d, const clarus_clm *model, int output)
{
    grid r;
    const dc_guard *g = d->guard;
    unsigned cells = 0;
    make_grid(dc, g->ref, g->nref, g->tests, g->result.terms, &r);
    do {
        const dc_reference *n = reference(g->ref, r.v);
        uint32_t entry = CLM_NO_ENTRY;
        int32_t fast = 0, traced = 0;
        if (clarus_clm_int(model, output, r.v, &fast, NULL) ||
            clarus_clm_int(model, output, r.v, &traced, &entry) ||
            fast != n->test.arg || traced != fast || entry != n->no) {
            clarus_datac_error(dc, d->file, d->line,
                "%s differs from timing model (fast %d, traced %d @%u, expected %d @%u)",
                d->name, (int)fast, (int)traced, entry, n->test.arg, n->no);
            witness(dc, &r);
            return;
        }
        cells++;
    } while (advance(&r));
    printf("%s: %s matches in %u regions, %u diagnostic entries\n", dc->tag, d->name, cells, g->nentry);
}

/* Collapse disjoint intervals only when every condition on the axis
   gives the same answer in both programs. This matters for sets of
   vowels or nasals, which seldom have consecutive sound numbers. */
static bool select_grid(clarus_datac *dc, const dc_select *s, grid *r)
{
    make_grid(dc, s->ref, s->nref, s->tests, s->header.terms, r);
    unsigned cells = 1;
    for (unsigned j = 0; j < r->count; j++) {
        axis *a = r->axes + j;
        size_t used = 0;
        for (size_t i = 0; i < a->n; i++) {
            size_t k;
            for (k = 0; k < used; k++) {
                int p;
                for (p = 0; p < s->nref + s->header.terms; p++) {
                    const dc_predicate *t = p < s->nref ? &s->ref[p].test : &s->tests[p - s->nref];
                    if (t->op == CLM_N_LEAF || t->pos != a->pos)
                        continue;
                    r->v[a->pos] = a->cut[k];
                    bool x = test(t, r->v);
                    r->v[a->pos] = a->cut[i];
                    if (test(t, r->v) != x)
                        break;
                }
                if (p == s->nref + s->header.terms)
                    break;
            }
            if (k == used)
                a->cut[used++] = a->cut[i];
        }
        a->n = used;
        r->v[a->pos] = a->cut[0];
        if (used > 65536u / cells) {
            clarus_datac_error(dc, s->file, s->line, "too many distinct contexts for '%s'", s->name);
            return false;
        }
        cells *= (unsigned)used;
    }
    return true;
}

static unsigned select_key(const dc_select *s, const int32_t *v)
{
    unsigned bits = 0;
    for (unsigned j = 0; j < s->header.total; j++)
        if (test(&s->tests[j], v))
            bits |= 1u << j;
    return bits;
}

/* Each attainable key knows its diagnostic entry. Starting from one
   uncovered key, forget any bit that cannot change its entry among
   the remaining keys. Earlier cases have already consumed the rest. */
static bool trace_cases(dc_select *s, const dc_reference **seen, unsigned *keys, unsigned n)
{
    while (n) {
        if (s->header.traces == UINT8_MAX)
            return false;
        unsigned bits = keys[0], entry = seen[bits]->no;
        unsigned mask = (1u << s->header.total) - 1;
        for (unsigned i = s->header.total; i > 0; i--) {
            unsigned next = mask & ~(1u << (i - 1u));
            unsigned j;
            for (j = 1; j < n; j++)
                if (seen[keys[j]]->no != entry && !((bits ^ keys[j]) & next))
                    break;
            if (j == n)
                mask = next;
        }
        s->traces[s->header.traces++] = (clm_case){ (uint16_t)mask, (uint16_t)(bits & mask), entry };
        unsigned remain = 0;
        for (unsigned j = 0; j < n; j++)
            if ((bits ^ keys[j]) & mask)
                keys[remain++] = keys[j];
        n = remain;
    }
    return true;
}

bool dc_select_prepare(clarus_datac *dc, dc_select *s)
{
    grid r;
    if (!select_grid(dc, s, &r))
        return false;
    s->header.total = s->header.terms;
    for (;;) {
        unsigned capacity = 1u << s->header.total, count = 0;
        const dc_reference **seen = clarus_datac_alloc(dc, capacity * sizeof *seen);
        unsigned *keys = clarus_datac_alloc(dc, capacity * sizeof *keys);
        const dc_reference *split = NULL;
        bool used[UINT8_MAX] = { false };
        do {
            const dc_reference *n = reference(s->ref, r.v);
            unsigned k = select_key(s, r.v), row = clm_choose(s->rules, k);
            used[row] = true;
            if (dc->check && s->rules[row].result != (unsigned)n->test.arg) {
                clarus_datac_error(dc, s->file, s->lines[row], "%s differs from targets model at entry %u",
                                   s->name, n->no);
                witness(dc, &r);
                return false;
            }
            if (!seen[k]) {
                seen[k] = n;
                keys[count++] = k;
            } else if (seen[k] != n && !split) {
                /* The first separating test depends only on the two
                   leaves' positions in the host's preorder listing. */
                split = s->ref;
                while (split->test.op != CLM_N_LEAF) {
                    const dc_reference *right = s->ref + split->no;
                    if ((seen[k] < right) != (n < right))
                        break;
                    split = n < right ? split + 1 : right;
                }
            }
        } while (advance(&r));
        for (unsigned j = 0; j < s->header.rules; j++) {
            if (!used[j]) {
                clarus_datac_error(dc, s->file, s->lines[j], "unreachable adjustment for %s", s->name);
                return false;
            }
        }
        if (!split) {
            if (trace_cases(s, seen, keys, count))
                return true;
            break;
        }
        if (s->header.total == CLM_SELECT_MAX || split->test.op == CLM_N_LEAF ||
            (split->test.op != CLM_N_IN && (split->test.arg < INT16_MIN || split->test.arg > INT16_MAX)))
            break;
        s->tests[s->header.total++] = split->test;
    }
    clarus_datac_error(dc, s->file, s->line, "diagnostics exceed selector limits for %s", s->name);
    return false;
}

void dc_select_vector(clarus_datac *dc, const dc_select *s, const int32_t *v, int32_t *want, uint32_t *entry)
{
    const dc_reference *n = reference(s->ref, v);
    if (*want != n->test.arg || (*entry != CLM_NO_ENTRY && *entry != n->no))
        clarus_datac_error(dc, s->file, s->line, "check disagrees with reference '%s'", s->name);
    *want = (int32_t)s->rules[clm_choose(s->rules, select_key(s, v))].result;
}

void dc_select_check(clarus_datac *dc, const dc_select *s, const clarus_clm *model, int output)
{
    grid r;
    unsigned cells = 0;
    if (!select_grid(dc, s, &r))
        return;
    do {
        const dc_reference *n = reference(s->ref, r.v);
        unsigned k = select_key(s, r.v), j = clm_choose(s->rules, k);
        const dc_action *a = &s->actions[j];
        uint32_t entry = CLM_NO_ENTRY;
        int w1 = 0, w2 = 0;
        const int16_t *fast = clarus_clm_record(model, output, r.v, &w1, NULL);
        const int16_t *trace = clarus_clm_record(model, output, r.v, &w2, &entry);
        if (!fast || trace != fast || w1 != a->width || w1 != w2 ||
            memcmp(fast, a->values, (size_t)w1 * sizeof *fast) || entry != n->no ||
            s->rules[j].result != (unsigned)n->test.arg) {
            clarus_datac_error(dc, s->file, s->lines[j], "%s serialized program differs at entry %u", s->name, n->no);
            witness(dc, &r);
            return;
        }
        if (s->shaped) {
            const clarus_clm_tform *tf = NULL;
            int npoints = clarus_clm_shape(model, fast[0], &tf);
            if (npoints != w1 - 1) {
                clarus_datac_error(dc, s->file, s->lines[j], "%s has an incorrect point count", s->name);
                return;
            }
            for (int i = 0; i < npoints; i++) {
                int anchor = i ? a->end : a->start;
                if (tf[i].a != anchor || tf[i].b != anchor || tf[i].num != 0 || tf[i].den != 1 || tf[i].offset) {
                    clarus_datac_error(dc, s->file, s->lines[j], "%s has an incorrect time anchor", s->name);
                    return;
                }
            }
        }
        cells++;
    } while (advance(&r));
    printf("%s: %s matches in %u contexts, %d diagnostic entries, %u program bytes\n",
           dc->tag, s->name, cells, s->nentry, 4u * clm_select_words(&s->header));
}
