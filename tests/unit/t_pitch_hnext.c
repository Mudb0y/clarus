/*
 * t_pitch_hnext -- the feature h_next of stage E: the height chosen for the item's NEXT target.
 *
 * Where a language's pitch model says so (its output `h.next` is 1, pitch.h clarus_pitch_model_h_next)
 * the stage decides an item's heights from its last target to its first, and the tree of each height
 * reads, as feature h_next, the height chosen for the target after it; the last target reads none
 * (CLARUS_FEAT_NOTYET_INT), and so does every target of a model that does not say so. The self hashes
 * of the engine see this only by what it does to audio; this test sees it by itself.
 *
 * The model is laid out here by hand (t_clm_blob.h), with three targets to an item and a height
 * tree for each that asks only whether h_next is below 50. The last target's height is 90, the
 * middle one's is 70 when its next is below 50 and 30 when not, the first one's is 10 when its next
 * is below 50 and 20 when not. Read from the right place the middle target sees 90 (so 30, entry 1)
 * and the first sees 30 (so 10, entry 0). Read from the wrong one:
 *   this target's own height (not yet decided, 0): the middle one is 70, entry 0;
 *   the last target's height in place of the next one's: the first one sees 90, entry 1;
 *   nothing (a model without `h.next`): both see NOTYET and take entry 0.
 * The entry of the tree that gave each height is the low half of the point's rule; every number
 * here follows directly from the model as written.
 */
#include "test.h"
#include "t_feat_common.h"

#include "t_clm_blob.h"

#include "model/pitch.h"

static clarus_langdata L;
static clarus_stretch *S;

enum { NT = 3 };                                /* targets to an item                            */

static void rebuild(void)
{
    static clarus_arena *a;

    if (a != NULL)
        clarus_arena_destroy(a);
    CHECK_EQ(clarus_arena_create(&a, 1 << 12, 1 << 26), 0);
    CHECK_EQ(fx_build(a, &S, CLARUS_CHK_TIMED), 0);
}

static void out_name(char *buf, size_t n, const char *what, const char *role, int rank)
{
    snprintf(buf, n, "%s-%s%d", what, role, rank);
}

/* A height tree of one leaf: `v`, entry 0. */
static int const_height(tb *b, const char *name, int v)
{
    uint32_t first = tb_node(b, CLM_N_LEAF, 0, v, 0);

    return tb_out(b, name, CLM_O_TREE_INT, CLARUS_FS_PITCH, CLM_U_INT, first, 1, 1);
}

/* A height tree that asks whether h_next < 50: `below` (entry 0) if so, `above` (entry 1) if not. */
static int next_height(tb *b, const char *name, int feat, int below, int above)
{
    uint32_t first = tb_node(b, CLM_N_LT, feat, 50, b->n[CLM_T_NODE] + 2);

    tb_node(b, CLM_N_LEAF, 0, below, 0);
    tb_node(b, CLM_N_LEAF, 0, above, 1);
    return tb_out(b, name, CLM_O_TREE_INT, CLARUS_FS_PITCH, CLM_U_INT, first, 3, 2);
}

/* The pitch model of the test, for items whose role is `role`: three targets, at 10, 30 and 50 ms
   from the start of the item's segment; `h.next` is `h_next`. */
static uint8_t *model(const char *role, int h_next, size_t *size)
{
    tb b;
    char name[32];
    clarus_clm_feat f;
    int pos = clarus_feat_index(CLARUS_FS_PITCH, "h_next");
    uint32_t first;

    memset(&b, 0, sizeof b);
    CHECK(pos >= 0);
    CHECK(clarus_feat_schema_at(NULL, CLARUS_FS_PITCH, pos, &f));
    tb_use(&b, CLARUS_FS_PITCH, f.kind, f.domain, (uint32_t)pos, "h_next");

    snprintf(name, sizeof name, "count-%s", role);
    const_height(&b, name, NT);
    const_height(&b, "h.next", h_next);
    out_name(name, sizeof name, "h", role, 2);
    const_height(&b, name, 90);
    out_name(name, sizeof name, "h", role, 1);
    next_height(&b, name, pos, 70, 30);
    out_name(name, sizeof name, "h", role, 0);
    next_height(&b, name, pos, 10, 20);
    for (int r = 0; r < NT; r++) {
        clarus_clm_tform tf = { CLARUS_AN_S, CLARUS_AN_S, 0, 1, 10 + 20 * r };
        int16_t rec[1];
        uint32_t id;

        rec[0] = (int16_t)tb_shape(&b, &tf, 1);
        id = tb_rec(&b, rec, 1);
        first = tb_node(&b, CLM_N_LEAF, 0, (int32_t)id, 0);
        out_name(name, sizeof name, "t", role, r);
        tb_out(&b, name, CLM_O_TREE_REC, CLARUS_FS_PITCH, CLM_U_INT, first, 1, 1);
    }
    return tb_finish(&b, size);
}

/* Runs syllable 0 with a model whose `h.next` is h_next; the entry of the height tree each of the
   NT points came from, in the order of the ranks. */
static void run(int h_next, uint32_t entry[NT])
{
    clarus_pitch_state st;
    clarus_point p[CLARUS_PITCH_MAX];
    static uint8_t *kept;
    size_t size = 0;
    int role, n;
    int32_t v[NT];

    rebuild();
    role = clarus_pitch_role(&L, S, 0, false);
    CHECK(role >= 0 && role < CLARUS_PR_N);
    free(kept);
    kept = model(clarus_pitch_role_name(role), h_next, &size);
    CHECK_EQ(clarus_clm_open(&L.model[CLARUS_MODEL_PITCH], kept, size, clarus_feat_schema_at, NULL), CLARUS_E_OK);
    L.has_model[CLARUS_MODEL_PITCH] = true;
    CHECK_EQ(clarus_pitch_model_h_next(&L), h_next);

    clarus_pitch_begin(&st);
    n = clarus_pitch_syllable(&L, S, 0, &st, p, CLARUS_PITCH_MAX, NULL);
    CHECK_EQ(n, NT);
    for (int r = 0; r < NT && r < n; r++) {
        CHECK_EQ(CLARUS_PITCH_RULE_CLASS(p[r].rule), role * CLARUS_PITCH_RANKS + r);
        entry[r] = p[r].rule & 0xFFFFu;
        v[r] = p[r].v;
    }
    CHECK(v[0] != v[1] && v[1] != v[2]);        /* three different heights, three different values */
}

int main(int argc, char **argv)
{
    uint32_t e[NT] = { 9, 9, 9 };

    if (argc < 2 || feat_lang(&L, argv[1], "core") != 0) {
        fprintf(stderr, "no fixture pack\n");
        return 1;
    }
    CHECK(L.has_model[CLARUS_MODEL_PITCH] == false);       /* the fixture's pack has no pitch model */

    /* decided from the last target to the first, each reading the next one's height */
    run(1, e);
    CHECK_EQ(e[2], 0u);                                 /* the last: the one leaf                        */
    CHECK_EQ(e[1], 1u);                                 /* sees 90: not below 50                         */
    CHECK_EQ(e[0], 0u);                                 /* sees the middle one's 30: below 50            */

    /* the model does not say so: in rank order, every target sees "not yet" */
    run(0, e);
    CHECK_EQ(e[1], 0u);
    CHECK_EQ(e[0], 0u);

    return clarus_test_end();
}
