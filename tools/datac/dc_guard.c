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
    bool ordered[CLARUS_CLM_POS_MAX];
} grid;

/* --coverage preserves the original integer intervals for one feature.
   The proof can use a single representative for disjoint intervals. */
typedef struct projection {
    int pos;
    size_t n;
    int32_t *lo;
    uint8_t *group;
} projection;

static int compare_i32(const void *left, const void *right)
{
    int32_t a = *(const int32_t *)left, b = *(const int32_t *)right;
    return (a > b) - (a < b);
}

/* Thresholds split at the threshold. A set member or equality splits
   immediately before the value and again immediately after it. */
static void make_grid(clarus_datac *dc, const dc_reference *ref, int nref, const dc_predicate *tests,
                      int terms, grid *r, projection *report)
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
                r->ordered[t->pos] = true;
                r->count++;
            }
            if (t->op != CLM_N_LT)
                r->ordered[t->pos] = false;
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
                if (report && a->pos == report->pos && !r->ordered[a->pos]) {
                    report->n = n;
                    report->lo = clarus_datac_alloc(dc, n * sizeof *report->lo);
                    memcpy(report->lo, a->cut, n * sizeof *report->lo);
                    report->group = clarus_datac_alloc(dc, n * sizeof *report->group);
                }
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
    /* Each result consumes one guard. After a failed test, no
       deeper row can match until that guard has been consumed. */
    unsigned depth = 0, matched = 0;
    for (const dc_reference *n = root;; n++) {
        if (n->test.op == CLM_N_LEAF) {
            if (matched == depth)
                return n;
            depth--;
        } else {
            if (matched == depth && test(&n->test, v))
                matched++;
            depth++;
        }
    }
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
        if ((!strcmp(name, "snd") || !strncmp(name, "snd_", 4)) && x >= 0 && x < dc->nsound) {
            fprintf(stderr, " (");
            dc_print_escaped(stderr, dc->sound[x].name, strlen(dc->sound[x].name));
            fputc(')', stderr);
        }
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
    make_grid(dc, g->ref, g->nref, g->tests, g->result.terms, &r, NULL);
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
            if ((seen & (1u << k)) && g->entries[k] != n->entry)
                conflict = true;
            g->entries[k] = (uint8_t)n->entry;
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
    if (*want != n->test.arg || (*entry != CLM_NO_ENTRY && *entry != n->entry))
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
    make_grid(dc, g->ref, g->nref, g->tests, g->result.terms, &r, NULL);
    do {
        const dc_reference *n = reference(g->ref, r.v);
        uint32_t entry = CLM_NO_ENTRY;
        int32_t fast = 0, traced = 0;
        if (clarus_clm_int(model, output, r.v, &fast, NULL) ||
            clarus_clm_int(model, output, r.v, &traced, &entry) ||
            fast != n->test.arg || traced != fast || entry != n->entry) {
            clarus_datac_error(dc, d->file, d->line,
                "%s differs from timing model (fast %d, traced %d @%u, expected %d @%u)",
                d->name, (int)fast, (int)traced, entry, n->test.arg, n->entry);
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
static bool select_grid(clarus_datac *dc, const dc_select *s, grid *r, projection *report)
{
    make_grid(dc, s->ref, s->nref, s->tests, s->header.terms, r, report);
    for (unsigned j = 0; j < r->count; j++) {
        axis *a = r->axes + j;
        if (r->ordered[a->pos])
            continue;
        /* Refine the partition one distinct test at a time. Two
           intervals stay together only if every answer so far agrees.
           Number each class at its first interval to preserve witnesses
           and coverage order. Arena allocations start at zero. */
        uint8_t *group = a->pos == report->pos ? report->group : clarus_datac_alloc(dc, a->n);
        for (unsigned p = 0; p < s->header.total; p++) {
            const dc_predicate *t = s->tests + p;
            if (t->pos != a->pos)
                continue;
            uint8_t next[64][2] = { 0 };
            unsigned classes = 0;
            for (size_t i = 0; i < a->n; i++) {
                r->v[a->pos] = a->cut[i];
                uint8_t *id = &next[group[i]][test(t, r->v)];
                if (!*id) {
                    if (classes == 64) {
                        clarus_datac_error(dc, s->file, s->line, "more than 64 classes on feature '%s'", a->name);
                        return false;
                    }
                    *id = (uint8_t)++classes;
                }
                group[i] = (uint8_t)(*id - 1);
            }
            if (classes == a->n)
                break;
        }
        size_t used = 0;
        for (size_t i = 0; i < a->n; i++)
            if (group[i] == used)
                a->cut[used++] = a->cut[i];
        a->n = used;
        r->v[a->pos] = a->cut[0];
    }
    return true;
}

/* Source tests are keyed by name. After binding, diagnostic tests
   use feature positions. A singleton and an equality must probe the
   same slots, though we only reuse them in one direction below. */
static unsigned test_hash(const dc_predicate *t, bool diagnostic)
{
    uint32_t h = 0;
    if (diagnostic)
        h = (uint32_t)t->pos;
    else
        for (const char *p = t->name; *p; p++)
            h = h * 33 + (unsigned char)*p;
    if (t->op == CLM_N_IN) {
        for (int i = 0; i < t->n; i++)
            h = (h ^ (uint32_t)t->members[i]) * 16777619u;
    } else {
        h = (h ^ (uint32_t)t->arg) * 16777619u;
    }
    return h ^ (h >> 16);
}

static bool same_test(const dc_predicate *p, const dc_predicate *t, bool diagnostic)
{
    if (diagnostic) {
        if (p->pos != t->pos)
            return false;
        /* A source equality may also supply a measured singleton. */
        if (t->op == CLM_N_IN && t->n == 1 && p->op == CLM_N_EQ)
            return p->arg == t->members[0];
    } else if (p->arg != t->arg || strcmp(p->name, t->name)) {
        return false;
    }
    if (p->op != t->op)
        return false;
    if (t->op != CLM_N_IN)
        return p->arg == t->arg;
    return p->n == t->n && !memcmp(p->members, t->members, (size_t)t->n * sizeof *t->members);
}

static void index_tests(dc_select *s, unsigned count, bool diagnostic)
{
    unsigned mask = 2 * s->test_cap - 1;
    memset(s->test_index, 0, (size_t)(mask + 1) * sizeof *s->test_index);
    for (unsigned i = 0; i < count; i++) {
        unsigned k = test_hash(s->tests + i, diagnostic) & mask;
        while (s->test_index[k])
            k = (k + 1) & mask;
        s->test_index[k] = (uint16_t)(i + 1);
    }
}

unsigned dc_select_test(dc_select *s, const dc_predicate *t, bool diagnostic)
{
    uint16_t *count = diagnostic ? &s->header.total : &s->header.terms;
    unsigned hash = test_hash(t, diagnostic);
    unsigned mask = 2 * s->test_cap - 1;
    unsigned k = hash & mask;
    if (*count) {
        while (s->test_index[k]) {
            unsigned id = s->test_index[k] - 1u;
            if (same_test(s->tests + id, t, diagnostic))
                return id;
            k = (k + 1) & mask;
        }
    }
    if (*count == CLM_EXT_SIGN)
        return CLM_EXT_SIGN;
    if (*count == s->test_cap) {
        unsigned cap = s->test_cap ? 2 * s->test_cap : 8;
        dc_predicate *tests = clarus_datac_alloc(s->dc, (size_t)cap * sizeof *tests);
        if (*count)
            memcpy(tests, s->tests, (size_t)*count * sizeof *tests);
        s->tests = tests;
        s->test_cap = cap;
        s->test_index = clarus_datac_alloc(s->dc, 2 * cap * sizeof *s->test_index);
        index_tests(s, *count, diagnostic);
        mask = 2 * cap - 1;
        k = hash & mask;
        while (s->test_index[k])
            k = (k + 1) & mask;
    }
    unsigned id = (*count)++;
    s->test_index[k] = (uint16_t)(id + 1);
    s->tests[id] = *t;
    return id;
}

/* Source predicates drive synthesis. Append distinct reference tests
   only for diagnostics. A trace clause needs just the positive tests
   on its path. Every earlier alternative already won if it matched,
   including the entire left subtree at any negative branch. */
static bool trace_program(clarus_datac *dc, dc_select *s)
{
    dc_clause path = { 0 };
    unsigned limit = (unsigned)s->header.terms + (unsigned)s->nref;
    if (limit > CLM_EXT_SIGN)
        limit = CLM_EXT_SIGN;
    bool *active = clarus_datac_alloc(dc, limit * sizeof *active);
    bool added[CLM_STREAM];
    unsigned depth = 0;
    unsigned entry = 0;
    s->header.total = s->header.terms;
    if (s->test_cap)
        index_tests(s, s->header.total, true);
    s->header.traces = s->nentry <= UINT8_MAX ? (uint8_t)s->nentry : 0;
    s->traces = clarus_datac_alloc(dc, (size_t)s->nentry * sizeof *s->traces);
    if (dc->check)
        s->expected = clarus_datac_alloc(dc, (size_t)s->nentry * sizeof *s->expected);
    s->ref_test = clarus_datac_alloc(dc, (size_t)s->nref * sizeof *s->ref_test);
    for (int i = 0; i < s->nref; i++) {
        const dc_reference *node = s->ref + i;
        const dc_predicate *t = &node->test;
        if (t->op == CLM_N_LEAF) {
            if (node->entry != entry || entry >= (unsigned)s->nentry)
                return false;
            if (dc->check)
                s->expected[entry] = t->arg;
            s->traces[entry++] = path;
            if (!depth)
                return i + 1 == s->nref && entry == (unsigned)s->nentry;
            if (added[--depth])
                active[path.ops[--path.n]] = false;
            continue;
        }
        int upper = (s->result == DC_COUNT || s->result == DC_DURATION || dc_ranked(s)) && t->op == CLM_N_LT ? UINT16_MAX : INT16_MAX;
        if (t->op != CLM_N_IN && (t->arg < INT16_MIN || t->arg > upper))
            return false;
        unsigned id = dc_select_test(s, t, true);
        if (id == CLM_EXT_SIGN)
            return false;
        s->ref_test[i] = (uint16_t)id;
        /* Tagged traces drop exactly one condition per entry. Keep
           repeated conditions there so every drop remains implicit. */
        if (depth == CLM_STREAM)
            return false;
        added[depth] = dc_tagged(s) || !active[id];
        if (added[depth++]) {
            active[id] = true;
            path.ops[path.n++] = (uint16_t)id;
        }
    }
    return false;
}

/* Every axis is partitioned into equivalence classes of values. A
   region is the Cartesian product of its allowed classes. Split only
   on a predicate which can still change a reachable answer. This
   avoids enumerating millions of irrelevant neighbor combinations. */
/* A sequence of threshold tests can only narrow an interval. Keep its
   inclusive endpoints directly, irrespective of how many cuts the
   program contains. Disjoint sets still use a mask of classes. */
typedef struct interval {
    int32_t lo, hi;
} interval;

/* For each condition on a row, find the next row with a different
   condition at that position. A false test excludes the entire run,
   even when the earlier conditions differ. This is independent of
   the code generator's common-prefix grouping. */
typedef struct proof_rows {
    const dc_clause *rows;
    unsigned count;
    unsigned **next;
} proof_rows;

static proof_rows index_rows(const dc_clause *rows, unsigned count)
{
    proof_rows list = { rows, count, NULL };
    if (count < 64)
        return list;
    size_t words = 0;
    for (unsigned j = 0; j < count; j++)
        words += rows[j].n;
    if (!words)
        return list;
    list.next = dc_grow(NULL, count * sizeof *list.next);
    unsigned *ends = dc_grow(NULL, words * sizeof *ends);
    for (unsigned j = count; j-- > 0;) {
        words -= rows[j].n;
        list.next[j] = ends + words;
        for (unsigned k = 0; k < rows[j].n; k++) {
            bool same = j + 1 < count && k < rows[j + 1].n && rows[j].ops[k] == rows[j + 1].ops[k];
            list.next[j][k] = same ? list.next[j + 1][k] : j + 1;
        }
    }
    return list;
}

static void free_rows(proof_rows *list)
{
    if (list->next) {
        free(list->next[0]);
        free(list->next);
    }
}

typedef struct proof {
    proof_rows rules, spans, traces, contour;
    clarus_datac *dc;
    const dc_select *s;
    const clarus_clm *model;
    int output;
    grid r;
    projection report;
    interval range[CLARUS_CLM_POS_MAX];
    uint64_t allowed[CLARUS_CLM_POS_MAX], *matches;
    bool *used, *contour_used;
    bool collect_positions;
    unsigned cells;
} proof;

static int truth(const proof *q, unsigned op)
{
    unsigned id = op & DC_TEST_ID;
    const dc_predicate *t = &q->s->tests[id];
    if (q->r.ordered[t->pos]) {
        interval a = q->range[t->pos];
        if (a.lo < t->arg && a.hi >= t->arg)
            return -1;
        return (a.hi < t->arg) != ((op & DC_NEGATE) != 0);
    }
    uint64_t allowed = q->allowed[t->pos];
    uint64_t yes = allowed & q->matches[id];
    if (yes && yes != allowed)
        return -1;
    return (yes != 0) != ((op & DC_NEGATE) != 0);
}

/* Find the first rule whose answer is fixed over this region.
   A known false condition can exclude a whole conjunction even
   if an earlier test on that line is still undecided. */
static int choose(const proof *q, const proof_rows *list, int *split, unsigned *start)
{
    const dc_clause *rows = list->rows;
    for (unsigned j = *start; j < list->count;) {
        int unknown = -1;
        unsigned k;
        for (k = 0; k < rows[j].n; k++) {
            unsigned op = rows[j].ops[k];
            int hit = truth(q, op);
            if (!hit)
                break;
            if (hit < 0 && unknown < 0)
                unknown = (int)(op & DC_TEST_ID);
        }
        if (k == rows[j].n) {
            *start = j;
            *split = unknown;
            return unknown < 0 ? (int)j : -1;
        }
        j = list->next ? list->next[j][k] : j + 1;
    }
    *split = -1;
    return -1;
}

static interval coordinate_range(const proof *q, const char *name)
{
    for (unsigned k = 0; k < q->r.count; k++) {
        const axis *a = q->r.axes + k;
        if (q->r.ordered[a->pos] && !strcmp(a->name, name))
            return q->range[a->pos];
    }
    return (interval){ INT32_MIN, INT32_MAX };
}

/* Use the phrase geometry of syl_role in model/pitch.c. A nuclear
   syllable can also be the first. Only the interpolation uses this
   constraint. The result still has to match the reference on the
   whole signed input region, including impossible role combinations. */
static bool collect_position(proof *q, unsigned j)
{
    dc_decline_point *p = q->s->decline + j;
    if (!p->by_role)
        return true;
    interval position = coordinate_range(q, "syl_in_phrase");
    interval length = coordinate_range(q, "p_nsyl");
    const char *role = q->s->name + 2;  /* h- followed by the role and rank */
    bool first = role[0] == 'f';
    bool last = role[0] == 'l' || role[1] == 'l';
    int64_t lo = position.lo, hi = position.hi;
    int64_t shortest = length.lo, longest = length.hi;
    int minimum = role[0] == 'o' || role[0] == 'l' ? 1 : 0;
    if (lo < minimum)
        lo = minimum;
    if (first && hi > 0)
        hi = 0;
    if (last) {
        /* S = n + 1. Subtract in a wider type for unbounded intervals. */
        if (lo < shortest - 1)
            lo = shortest - 1;
        if (hi > longest - 1)
            hi = longest - 1;
        shortest = lo + 1;
        longest = hi + 1;
    } else {
        /* There must be at least one following syllable. */
        if (shortest < lo + 2)
            shortest = lo + 2;
        if (hi > longest - 2)
            hi = longest - 2;
    }
    if (lo > hi || shortest > longest)
        return true;  /* This diagnostic region has no such syllable. */
    if (lo != hi || shortest != longest || (p->length && (p->syllable != lo || p->length != shortest))) {
        clarus_datac_error(q->dc, q->s->file, q->s->lines[j],
                           "by-role needs just one phrase position for %s", q->s->name);
        return false;
    }
    p->syllable = (int32_t)lo;
    p->length = (int32_t)shortest;
    return true;
}

static bool resolve_decline(proof *q, unsigned j, unsigned id)
{
    const dc_select *s = q->s;
    const dc_decline *curve = s->curves;
    while (curve && curve->id != id)
        curve = curve->next;
    if (!curve || !s->decline)
        return false;
    dc_decline_point *p = s->decline + j;
    if (p->by_role) {
        if (!p->length) {
            clarus_datac_error(q->dc, s->file, s->lines[j], "no possible phrase position for by-role on %s", s->name);
            return false;
        }
    } else {
        interval pos = coordinate_range(q, "syl_in_phrase");
        interval len = coordinate_range(q, "p_nsyl");
        if (pos.lo != pos.hi || len.lo != len.hi || pos.lo < 0 || pos.lo >= len.lo ||
            (p->line && (p->syllable != pos.lo || p->length != len.lo))) {
            clarus_datac_error(q->dc, s->file, s->lines[j],
                               "decline '%s' needs one syllable-in-phrase and one phrase-syllables value with 0 <= position < length",
                               curve->name);
            witness(q->dc, &q->r);
            return false;
        }
        p->syllable = pos.lo;
        p->length = len.lo;
    }
    if (!p->line) {
        p->line = curve->line;
        s->rules[j].result |= dc_decline_value(curve, p->syllable, p->length) << 7;
    }
    return true;
}

/* Each row projects a winning region onto one input. An untested input
   spans all of int32_t. Intervals can overlap across distinct regions. */
static void report_cell(const proof *q, int line, unsigned entry)
{
    const projection *p = &q->report;
    if (!p->n) {
        interval a = q->r.ordered[p->pos] ? q->range[p->pos] : (interval){ INT32_MIN, INT32_MAX };
        printf("%d %u %ld %ld\n", line, entry, (long)a.lo, (long)a.hi);
        return;
    }
    for (size_t i = 0; i < p->n; i++) {
        if (!(q->allowed[p->pos] & (UINT64_C(1) << p->group[i])))
            continue;
        int32_t hi = i + 1 == p->n ? INT32_MAX : p->lo[i + 1] - 1;
        printf("%d %u %ld %ld\n", line, entry, (long)p->lo[i], (long)hi);
    }
}

static bool check_cell(proof *q, unsigned j, unsigned span, unsigned point, unsigned ordinal)
{
    const dc_select *s = q->s;
    clarus_datac *dc = q->dc;
    for (unsigned k = 0; k < q->r.count; k++) {
        const axis *ax = q->r.axes + k;
        if (q->r.ordered[ax->pos]) {
            interval a = q->range[ax->pos];
            q->r.v[ax->pos] = a.lo > 1 ? a.lo : a.hi < 1 ? a.hi : 1;
            continue;
        }
        unsigned i = 0;
        while (!(q->allowed[ax->pos] & (UINT64_C(1) << i)))
            i++;
        q->r.v[ax->pos] = ax->cut[i];
    }
    unsigned result = s->rules[j].result;
    if (q->contour.count && (result & DC_FROM_CONTOUR)) {
        if (result >> 16 && !resolve_decline(q, j, result >> 16))
            return false;
        /* Require the same source line even if two heights happen
           to agree. Editing either one must be unambiguous. */
        q->contour_used[point] = true;
        int line = s->contour->lines[point];
        if (q->used[j] && s->contour_line[j] != line) {
            clarus_datac_error(dc, s->file, s->lines[j],
                               "%s base crosses contour lines %d and %d. Split the rule or give an explicit tone pair",
                               s->name, s->contour_line[j], line);
            witness(dc, &q->r);
            return false;
        }
        if (!q->used[j]) {
            int h = (int)q->contour.rows[point].result + (int)(result & 127) - 1;
            if (h < 0 || h > 127) {
                clarus_datac_error(dc, s->file, s->lines[j], "%s adjusted contour height outside -16 to 492", s->name);
                return false;
            }
            s->contour_line[j] = line;
            s->rules[j].result = (s->rules[j].result & ~127u) | (unsigned)h;
        }
        result = s->rules[j].result & (DC_FROM_CONTOUR - 1u);
    }
    q->used[j] = true;
    q->cells++;
    if (q->report.pos >= 0)
        report_cell(q, s->lines[j], ordinal);
    const dc_action *a = s->actions ? s->actions + j : NULL;
    if (s->band) {
        if (!a->width)
            q->used[span] = true;
        unsigned pair = s->band->columns * result + s->rules[span].result;
        a = s->band->pairs + pair;
        if (a->width == 2 && a->values[1] != a->values[2]) {
            clarus_datac_error(dc, s->file, s->lines[j], "%s needs two points for unequal endpoints", s->name);
            witness(dc, &q->r);
            return false;
        }
        result = s->band->records[pair];
    }
    /* A rule edit can split one diagnostic entry into several answers.
       Collect the final value after resolving spans and contours. The
       trace is shared with the temporary view used to prove contours. */
    if (dc->fuse_rules && !q->model) {
        dc_clause *row = s->traces + ordinal;
        if (row->binding == DC_UNSEEN) {
            row->binding = DC_UNIFORM;
            row->result = result;
        } else if (row->result != result) {
            row->binding = DC_MIXED;
        }
    }
    if (dc->check && result != (unsigned)s->expected[ordinal]) {
        if (s->band && !s->actions[j].width)
            clarus_datac_error(dc, s->file, s->lines[span], "%s selected this span with %dHz at line %d",
                               s->name, a->values[1], s->lines[j]);
        clarus_datac_error(dc, s->file, s->lines[j], "%s differs from %s model at entry %u",
                           s->name, dc_ranked(s) ? "pitch" : s->result == DC_RECORD ? "targets" :
                           s->result == DC_OWNER || s->result == DC_COUNT ? "pitch" : "timing", ordinal);
        witness(dc, &q->r);
        return false;
    }
    if (!q->model)
        return true;
    uint32_t entry = CLM_NO_ENTRY;
    if (s->result != DC_RECORD) {
        int32_t fast, trace;
        if (clarus_clm_int(q->model, q->output, q->r.v, &fast, NULL) != CLARUS_E_OK ||
            clarus_clm_int(q->model, q->output, q->r.v, &trace, &entry) != CLARUS_E_OK ||
            fast != trace || (uint32_t)fast != s->rules[j].result || entry != ordinal) {
            clarus_datac_error(dc, s->file, s->lines[j], "%s serialized scalar result differs at entry %u", s->name, ordinal);
            witness(dc, &q->r);
            return false;
        }
        return true;
    }
    int w1 = 0, w2 = 0;
    const int16_t *fast = clarus_clm_record(q->model, q->output, q->r.v, &w1, NULL);
    const int16_t *trace = clarus_clm_record(q->model, q->output, q->r.v, &w2, &entry);
    if (!fast || trace != fast || w1 != a->width || w1 != w2 ||
        memcmp(fast, a->values, (size_t)w1 * sizeof *fast) || entry != ordinal) {
        clarus_datac_error(dc, s->file, s->lines[j], "%s serialized program differs at entry %u", s->name, ordinal);
        witness(dc, &q->r);
        return false;
    }
    if (s->placement || (s->band && w1 == 2)) {
        clarus_clm_tform tf[CLARUS_CLM_SHAPE_MAX];
        if (clarus_clm_shape(q->model, fast[0], tf) != 1 || memcmp(tf, &a->time, sizeof *tf)) {
            clarus_datac_error(dc, s->file, s->lines[j], "%s has an incorrect point placement", s->name);
            return false;
        }
    } else if (s->shaped) {
        clarus_clm_tform tf[CLARUS_CLM_SHAPE_MAX];
        int npoints = clarus_clm_shape(q->model, fast[0], tf);
        if (npoints != w1 - 1) {
            clarus_datac_error(dc, s->file, s->lines[j], "%s has an incorrect point count", s->name);
            return false;
        }
        if (s->timed) {
            if (npoints && memcmp(tf, a->points, (size_t)npoints * sizeof *tf)) {
                clarus_datac_error(dc, s->file, s->lines[j], "%s has incorrect level times", s->name);
                return false;
            }
            return true;
        }
        for (int i = 0; i < npoints; i++) {
            int anchor = i ? a->end : a->start;
            if (tf[i].a != anchor || tf[i].b != anchor || tf[i].num != 0 || tf[i].den != 1 || tf[i].offset) {
                clarus_datac_error(dc, s->file, s->lines[j], "%s has an incorrect time anchor", s->name);
                return false;
            }
        }
    }
    return true;
}

/* A row excluded in a region is still excluded after any split.
   Give both children the same first candidate in each ordered list. */
typedef struct proof_start {
    unsigned traces, rules, spans, contour;
} proof_start;

/* Host only. Each split fixes one additional predicate, so depth
   cannot exceed the number of tests in the bound program. */
static bool prove_region(proof *q, proof_start start)
{
    const dc_select *s = q->s;
    int split = -1;
    int trace = choose(q, &q->traces, &split, &start.traces);
    if (trace >= 0) {
        int j = choose(q, &q->rules, &split, &start.rules), span = 0, point = 0;
        if (j >= 0 && s->band)
            span = choose(q, &q->spans, &split, &start.spans);
        if (j >= 0 && q->contour.count && (s->rules[j].result & DC_FROM_CONTOUR))
            point = choose(q, &q->contour, &split, &start.contour);
        if (j >= 0 && span >= 0 && point >= 0) {
            if (q->collect_positions) {
                q->cells++;
                return collect_position(q, (unsigned)j);
            }
            return check_cell(q, (unsigned)j, q->rules.count + (unsigned)span, (unsigned)point, (unsigned)trace);
        }
    }
    if (split < 0 || q->cells >= 1000000u) {
        clarus_datac_error(q->dc, s->file, s->line, "cannot prove the selector for %s", s->name);
        return false;
    }
    const dc_predicate *t = &s->tests[split];
    if (q->r.ordered[t->pos]) {
        interval *bounds = q->range + t->pos;
        interval saved = *bounds;
        /* An undecided cut has lo < arg <= hi, so arg - 1 fits. */
        bounds->hi = t->arg - 1;
        if (!prove_region(q, start))
            return false;
        *bounds = (interval){ t->arg, saved.hi };
        if (!prove_region(q, start))
            return false;
        *bounds = saved;
        return true;
    }
    uint64_t *a = q->allowed + t->pos;
    uint64_t saved = *a;
    *a = saved & q->matches[split];
    if (!prove_region(q, start))
        return false;
    *a = saved & ~q->matches[split];
    if (!prove_region(q, start))
        return false;
    *a = saved;
    return true;
}

static bool prove(clarus_datac *dc, const dc_select *s, const clarus_clm *model, int output)
{
    proof q = { .dc = dc, .s = s, .model = model, .output = output };
    q.matches = clarus_datac_alloc(dc, (size_t)s->header.total * sizeof *q.matches);
    q.used = clarus_datac_alloc(dc, (size_t)s->header.rules * sizeof *q.used);
    q.report.pos = -1;
    if (!model && (s->timed || s->band || s->result == DC_DURATION) && dc->coverage) {
        const char *slash = strchr(dc->coverage, '/');
        if (slash && (size_t)(slash - dc->coverage) == strlen(s->name) &&
            !strncmp(dc->coverage, s->name, strlen(s->name))) {
            q.report.pos = dc_feat_find(dc, s->feature_set, slash + 1);
            dc->coverage_found = q.report.pos >= 0;
        }
    }
    if (!select_grid(dc, s, &q.r, &q.report))
        return false;
    for (unsigned i = 0; i < q.r.count; i++) {
        const axis *ax = q.r.axes + i;
        if (q.r.ordered[ax->pos]) {
            q.range[ax->pos] = (interval){ INT32_MIN, INT32_MAX };
            continue;
        }
        q.allowed[ax->pos] = UINT64_MAX >> (64u - (unsigned)ax->n);
        for (unsigned j = 0; j < s->header.total; j++) {
            if (s->tests[j].pos != ax->pos)
                continue;
            for (size_t k = 0; k < ax->n; k++) {
                q.r.v[ax->pos] = ax->cut[k];
                if (test(s->tests + j, q.r.v))
                    q.matches[j] |= UINT64_C(1) << k;
            }
        }
    }
    unsigned levels = s->band ? s->band->split : s->header.rules;
    q.rules = index_rows(s->rules, levels);
    q.spans = index_rows(s->rules + levels, s->header.rules - levels);
    q.traces = index_rows(s->traces, (unsigned)s->nentry);
    if (!model && s->contour) {
        q.contour = index_rows(s->contour->rules, s->contour->header.rules);
        q.contour_used = clarus_datac_alloc(dc, q.contour.count * sizeof *q.contour_used);
    }
    /* A diagnostic boundary can separate a possible syllable from an
       impossible one on the same line. Find the position first, then
       check the resulting value on both sides of every boundary. */
    if (q.contour.count && s->decline) {
        for (unsigned j = 0; j < levels; j++) {
            uint32_t *value = &s->rules[j].result;
            if (*value >> 16 && (*value & DC_BY_ROLE)) {
                *value &= ~DC_BY_ROLE;
                s->decline[j].by_role = true;
                q.collect_positions = true;
            }
        }
    }
    bool valid = true;
    if (q.collect_positions) {
        valid = prove_region(&q, (proof_start){ 0 });
        q.collect_positions = false;
        q.cells = 0;
    }
    if (valid)
        valid = prove_region(&q, (proof_start){ 0 });
    free_rows(&q.contour);
    free_rows(&q.traces);
    free_rows(&q.spans);
    free_rows(&q.rules);
    if (!valid)
        return false;
    for (unsigned j = 0; j < q.contour.count; j++) {
        if (!q.contour_used[j]) {
            clarus_datac_error(dc, s->file, s->contour->lines[j], "unused contour height for %s", s->name);
            return false;
        }
    }
    unsigned shadowed = 0, first = 0;
    for (unsigned j = 0; j < s->header.rules; j++) {
        if (!q.used[j]) {
            if (dc->preview) {
                if (!shadowed++)
                    first = j;
                continue;
            }
            clarus_datac_error(dc, s->file, s->lines[j], "unreachable %s for %s",
                               s->band ? (j < s->band->split ? "level" : "span") :
                               s->result == DC_HEIGHT ? "pitch height" : s->placement ? "pitch placement" :
                               s->timed ? "timed level" : s->result == DC_RECORD ? "adjustment" :
                               s->result == DC_OWNER || s->result == DC_COUNT ? "pitch rule" : "timing rule",
                               s->name);
            return false;
        }
    }
    if (shadowed)
        fprintf(stderr, "%s:%d: preview of %s has %u unreachable clause%s, starting here. "
                        "A normal build will reject this edit.\n",
                s->file->path, s->lines[first], s->name, shadowed, shadowed == 1 ? "" : "s");
    if (model)
        printf("%s: %s matches in %u regions, %d diagnostic entries, %u program bytes\n",
               dc->tag, s->name, q.cells, s->nentry, s->program_bytes);
    return true;
}

typedef struct {
    unsigned id, count, emitted;
    int32_t arg;
    dc_predicate test;
} test_rank;

static int most_used(const void *pa, const void *pb)
{
    const test_rank *a = pa, *b = pb;
    if (a->count != b->count)
        return a->count > b->count ? -1 : 1;
    return (int)a->id - (int)b->id;
}

static int by_feature(const void *pa, const void *pb)
{
    const test_rank *a = pa, *b = pb;
    if (a->test.pos != b->test.pos)
        return a->test.pos - b->test.pos;
    if (a->test.op != b->test.op)
        return a->test.op - b->test.op;
    if (a->arg != b->arg)
        return a->arg < b->arg ? -1 : 1;
    return (int)a->id - (int)b->id;
}

static void remap_clauses(dc_clause *rows, unsigned count, const uint16_t *map)
{
    for (unsigned i = 0; i < count; i++)
        for (unsigned j = 0; j < rows[i].n; j++) {
            uint16_t op = rows[i].ops[j];
            rows[i].ops[j] = (uint16_t)((op & DC_NEGATE) | map[op & DC_TEST_ID]);
        }
}

/* Only synthesis predicates move. Preserve the diagnostic-only suffix,
   clause order and entry numbers. Wait for set interning so that tests
   on the same feature can be sorted by their final operands. */
void dc_select_order(dc_select *s, const uint32_t *set_remap)
{
    unsigned n = s->header.terms;
    if (!dc_tagged(s) || n <= 32)
        return;
    test_rank *rank = dc_grow(NULL, (size_t)n * sizeof *rank);
    for (unsigned i = 0; i < n; i++) {
        const dc_predicate *t = s->tests + i;
        int32_t arg = t->op == CLM_N_IN ? (int32_t)set_remap[t->arg] : t->arg;
        rank[i] = (test_rank){ .id = i, .arg = arg, .test = *t };
    }
    for (unsigned i = 0; i < s->header.rules; i++) {
        const dc_clause *row = &s->rules[i];
        unsigned first = !i || (s->band && i == s->band->split) ? 0 : dc_shared_tests(row - 1, row);
        for (unsigned j = first; j < row->n; j++)
            rank[row->ops[j] & DC_TEST_ID].emitted++;
    }
    for (unsigned i = 0; i < n; i++)
        rank[i].count = rank[i].emitted;
    for (int i = 0; i < s->nref; i++)
        if (s->ref[i].test.op != CLM_N_LEAF && s->ref_test[i] < n)
            rank[s->ref_test[i]].count++;
    /* Two flag bits leave room for 32 IDs in one VM byte and 4096
       in two. The bundle stores synthesis IDs without flags. Within
       the two-byte tier, give IDs below 128 to the most frequently
       emitted tests. Diagnostic references use a separate stream. */
    qsort(rank, n, sizeof *rank, most_used);
    unsigned end = n < 4096 ? n : 4096;
    if (end > 128) {
        for (unsigned i = 32; i < end; i++)
            rank[i].count = rank[i].emitted;
        qsort(rank + 32, end - 32, sizeof *rank, most_used);
        qsort(rank + 128, end - 128, sizeof *rank, by_feature);
        end = 128;
    }
    qsort(rank, 32, sizeof *rank, by_feature);
    qsort(rank + 32, end - 32, sizeof *rank, by_feature);
    if (n > 4096)
        qsort(rank + 4096, n - 4096, sizeof *rank, by_feature);
    uint16_t *map = dc_grow(NULL, s->header.total * sizeof *map);
    for (unsigned i = 0; i < n; i++) {
        s->tests[i] = rank[i].test;
        map[rank[i].id] = (uint16_t)i;
    }
    for (unsigned i = n; i < s->header.total; i++)
        map[i] = (uint16_t)i;
    for (int i = 0; i < s->nref; i++)
        if (s->ref[i].test.op != CLM_N_LEAF)
            s->ref_test[i] = map[s->ref_test[i]];
    remap_clauses(s->rules, s->header.rules, map);
    remap_clauses(s->traces, (unsigned)s->nentry, map);
    free(map);
    free(rank);
}

bool dc_select_prepare(clarus_datac *dc, dc_select *s)
{
    if (!trace_program(dc, s)) {
        clarus_datac_error(dc, s->file, s->line, "diagnostics exceed selector limits for %s", s->name);
        return false;
    }
    if (s->contour) {
        /* Prove both selectors together. Only the resolved pairs go
           into the VM. Extra cuts here must not change its test IDs. */
        dc_select *c = s->contour;
        unsigned offset = s->header.total;
        unsigned total = offset + c->header.terms;
        if (total > CLM_EXT_SIGN) {
            clarus_datac_error(dc, s->file, c->line, "too many contour conditions for %s", s->name);
            return false;
        }
        s->contour_line = clarus_datac_alloc(dc, s->header.rules * sizeof *s->contour_line);
        if (s->curves)
            s->decline = clarus_datac_alloc(dc, s->header.rules * sizeof *s->decline);
        dc_select view = *s;
        dc_select extra = *c;
        view.contour = &extra;
        view.header.terms = view.header.total = (uint16_t)total;
        view.tests = clarus_datac_alloc(dc, total * sizeof *view.tests);
        if (offset)
            memcpy(view.tests, s->tests, offset * sizeof *view.tests);
        if (c->header.terms)
            memcpy(view.tests + offset, c->tests, c->header.terms * sizeof *view.tests);
        extra.rules = clarus_datac_alloc(dc, c->header.rules * sizeof *extra.rules);
        memcpy(extra.rules, c->rules, c->header.rules * sizeof *extra.rules);
        for (unsigned j = 0; j < c->header.rules; j++)
            for (unsigned k = 0; k < c->rules[j].n; k++)
                extra.rules[j].ops[k] += (uint16_t)offset;
        if (!prove(dc, &view, NULL, 0))
            return false;
        for (const dc_decline_run *run = s->runs; run; run = run->next) {
            const dc_decline_point *p = s->decline + run->row;
            for (int i = run->lo; i <= run->hi; i++, p++) {
                if (!p->line || (run->lengths ? p->length : p->syllable) != i) {
                    clarus_datac_error(dc, s->file, s->lines[run->row],
                                       "decline for %s does not cover %s %d", s->name,
                                       run->lengths ? "phrase length" : "syllable position", i);
                    return false;
                }
            }
        }
        for (unsigned j = 0; j < s->header.rules; j++)
            s->rules[j].result &= DC_FROM_CONTOUR - 1u;
        return true;
    }
    return prove(dc, s, NULL, 0);
}

void dc_select_vector(clarus_datac *dc, const dc_select *s, const int32_t *v, int32_t *want, uint32_t *entry)
{
    const dc_reference *n = reference(s->ref, v);
    if (*want != n->test.arg || (*entry != CLM_NO_ENTRY && *entry != n->entry))
        clarus_datac_error(dc, s->file, s->line, "check disagrees with reference '%s'", s->name);
    unsigned level = 0;
    for (unsigned j = 0; j < s->header.rules; j++) {
        const dc_clause *r = s->rules + j;
        unsigned k;
        for (k = 0; k < r->n; k++) {
            unsigned op = r->ops[k];
            if (test(&s->tests[op & DC_TEST_ID], v) == ((op & DC_NEGATE) != 0))
                break;
        }
        if (k == r->n) {
            if (s->band && j < s->band->split) {
                level = r->result;
                j = s->band->split - 1u;
                continue;
            }
            *want = (int32_t)(s->band ? s->band->records[s->band->columns * level + r->result] : r->result);
            return;
        }
    }
}

void dc_select_check(clarus_datac *dc, const dc_select *s, const clarus_clm *model, int output)
{
    (void)prove(dc, s, model, output);
}
