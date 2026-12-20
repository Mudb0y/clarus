/*
 * dc_guard.c -- prove a conditional rule and preserve its diagnostic IDs.
 * Every old and new predicate is constant between consecutive cuts of
 * its input. One point per Cartesian cell therefore covers all int32_t
 * feature vectors, including edge values and impossible combinations.
 */
#include <stdlib.h>
#include <string.h>

#include "dc_guard.h"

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
static void partition(clarus_datac *dc, const dc_guard *g, grid *r)
{
    memset(r, 0, sizeof *r);
    int end = g->nref + g->result.terms;
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < end; i++) {
            const dc_predicate *t = i < g->nref ? &g->ref[i].test : &g->tests[i - g->nref];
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

static const dc_reference *reference(const dc_guard *g, const int32_t *v)
{
    const dc_reference *n = g->ref;
    while (n->test.op != CLM_N_LEAF)
        n = test(&n->test, v) ? n + 1 : g->ref + n->no;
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
bool dc_guard_prepare(clarus_datac *dc, const dc_duration *d)
{
    dc_guard *g = d->guard;
    grid r;
    partition(dc, g, &r);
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
            const dc_reference *n = reference(g, r.v);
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

void dc_guard_vector(clarus_datac *dc, const dc_duration *d, const int32_t *features,
                     int32_t *want, uint32_t *entry)
{
    const dc_guard *g = d->guard;
    const dc_reference *n = reference(g, features);
    if (*want != n->test.arg || (*entry != CLM_NO_ENTRY && *entry != n->no))
        clarus_datac_error(dc, d->file, d->line, "check disagrees with reference '%s'", d->name);
    unsigned bits = key(g, features);
    *want = predict(g, bits);
    if (*entry != CLM_NO_ENTRY)
        *entry = g->entries[bits];
}

/* Check the serialized program twice. The hot path short-circuits.
   Inspection uses all truth bits and must reproduce the leaf number. */
void dc_guard_check(clarus_datac *dc, const dc_duration *d, const clarus_clm *model, int output)
{
    grid r;
    const dc_guard *g = d->guard;
    unsigned cells = 0;
    partition(dc, g, &r);
    do {
        const dc_reference *n = reference(g, r.v);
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
