/*
 * tests/unit/t_targets_eval.c -- stage F on a hand-made stretch with a hand-written model.
 *
 * The model is tests/vectors/targets/packs/toy/targets.rules (two tracks, five records, every
 * number invented); the stretch is the toy language's of t_utt_fixture.h. Every expected point
 * below is worked out by hand from the two: the tree picks a record, the record's shape places
 * its points on the segment's anchors (pack/clm.h: a + trunc(num * (b - a) / den) + offset), and
 * the record gives the values. What is held: the points and their order (track by track, a
 * track's in its shape's order), the entry each was stamped with, what the watcher is handed,
 * the three refusals of the contract (not timed, too little room, no model), and what an anchor
 * not yet settled is taken to be.
 */
#include "test.h"

#include <stdio.h>
#include <stdlib.h>

#include "t_utt_fixture.h"
#include "t_clm_blob.h"
#include "model/voice.h"

#include "lang/langdata.h"
#include "model/feat.h"
#include "model/feat_schema.h"
#include "model/targets.h"
#include "seam/frame.h"

static uint8_t *kept;

static int toy_lang(clarus_langdata *L, const char *build)
{
    char path[512];
    FILE *fp;
    long n;

    snprintf(path, sizeof path, "%s/tests/packs/targets-toy.pack", build);
    if ((fp = fopen(path, "rb")) == NULL)
        return -1;
    fseek(fp, 0, SEEK_END);
    n = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    kept = malloc(n > 0 ? (size_t)n : 1);
    if (kept == NULL || fread(kept, 1, (size_t)n, fp) != (size_t)n) {
        fclose(fp);
        return -1;
    }
    fclose(fp);
    if (clarus_langdata_open(L, kept, (size_t)n, clarus_feat_schema_at, NULL) != CLARUS_E_OK)
        return -1;
    L->inv = fx_inventory();
    return 0;
}

typedef struct want { int track; clarus_ms t; int32_t v; uint32_t entry; } want;

static void expect(const clarus_langdata *L, const clarus_stretch *s, uint32_t seg, const want *w, int n)
{
    clarus_point p[CLARUS_TARGETS_MAX];
    int got = clarus_targets_default(L, s, seg, p, CLARUS_TARGETS_MAX, NULL);

    CHECK_EQ(got, n);
    for (int i = 0; i < n && i < got; i++) {
        CHECK_EQ(p[i].track, w[i].track);
        CHECK_EQ(p[i].t, w[i].t);
        CHECK_EQ(p[i].v, w[i].v);
        CHECK_EQ(p[i].kind, CLARUS_PT_POINT);
        CHECK_EQ(p[i].rule, ((uint32_t)w[i].track << 24) | w[i].entry);
    }
}

static int calls_local, calls_anchors;
static int32_t seen_dur, seen_r;

static void watch(void *ctx, const clarus_stretch *s, int set, uint32_t item, const int32_t *vec, int n)
{
    int count = 0;

    (void)ctx; (void)s;
    clarus_feat_schema(CLARUS_FS_LOCAL, &count);
    if (set == CLARUS_FS_LOCAL && n == count && item == 0) {
        calls_local++;
        seen_dur = vec[clarus_feat_index(CLARUS_FS_LOCAL, "dur")];
    } else if (set == CLARUS_FEAT_ANCHORS && n == CLARUS_AN_N && item == 0) {
        calls_anchors++;
        seen_r = vec[CLARUS_AN_R];
    }
}

static void single_record(tb *b, const char *name, uint32_t record)
{
    uint32_t first = tb_node(b, CLM_N_LEAF, 0, (int32_t)record, 0);
    tb_out(b, name, CLM_O_TREE_REC, CLARUS_FS_LOCAL, CLM_U_INT, first, 1, 1);
}

/* Some voice outputs have no points on this segment. FNZ has an
   adjustment with the wrong point count. Neither must change the
   index or value of the next track. */
static void binding(clarus_langdata L, clarus_stretch *s)
{
    tb b = { 0 };
    size_t size;
    clarus_clm *m = &L.model[CLARUS_MODEL_TARGETS];
    static const clarus_clm_tform ends[] = {
        { CLARUS_AN_A, CLARUS_AN_A, 0, 1, 0 }, { CLARUS_AN_B, CLARUS_AN_B, 0, 1, 0 }
    };
    tb_shape(&b, NULL, 0);
    tb_shape(&b, ends, 2);
    const int16_t empty[] = { 0 }, full[] = { 1, 200, 300 };
    const int16_t shift[] = { CLARUS_VC_LIN, 50, 0, CLARUS_VC_LIN, -50, 0 };
    uint32_t skip = tb_rec(&b, empty, 1), pair = tb_rec(&b, full, 3);
    for (int tr = CLARUS_T_AV; tr <= CLARUS_T_AB; tr++) {
        const char *name = clarus_frame_name[clarus_track_pos[tr]];
        single_record(&b, name, tr == CLARUS_T_FNP || tr == CLARUS_T_FNZ || tr == CLARUS_T_AB ? pair : skip);
    }
    uint32_t one = tb_rec(&b, shift, 3), two = tb_rec(&b, shift, 6);
    single_record(&b, "AV.voice", one);
    single_record(&b, "FNP.voice", two);
    single_record(&b, "FNZ.voice", one);
    single_record(&b, "AB.voice", two);
    uint8_t *bytes = tb_finish(&b, &size);
    uint8_t *reordered = malloc(size);
    memcpy(reordered, bytes, size);
    clm_out *outs = TB_TAB(reordered, CLM_T_OUT, clm_out);
    clm_out tmp = outs[CLARUS_TRACK_N];
    outs[CLARUS_TRACK_N] = outs[CLARUS_TRACK_N + 1];
    outs[CLARUS_TRACK_N + 1] = tmp;
    clarus_voice_state *v = &s->voice[s->seg[0].voice];
    int32_t saved = v->v[4];
    v->v[4] = 15;
    for (int pass = 0; pass < 4; pass++) {
        /* Ordinary lookup, bound, different model, then rebind. */
        if (!(pass & 1))
            CHECK_EQ(clarus_clm_open(m, pass ? reordered : bytes, size, clarus_feat_schema_at, NULL), CLARUS_E_OK);
        else
            clarus_targets_bind(&L);
        CHECK_EQ(L.ordered_targets == m->blob, pass == 1);
        CHECK_EQ(clarus_targets_ready(&L), CLARUS_E_OK);
        clarus_point pts[6];
        int n = clarus_targets_segment(&L, s, 0, pts, 6, NULL);
        static const int expected[] = { 250, 250, 200, 300, 250, 250 };
        CHECK_EQ(n, 6);
        for (int i = 0; i < n && i < 6; i++)
            CHECK_EQ(pts[i].v, expected[i]);
    }
    v->v[4] = saved;
    free(reordered);
    free(bytes);
}

int main(int argc, char **argv)
{
    clarus_langdata L, empty;
    clarus_arena *a = NULL;
    clarus_stretch *s = NULL;
    clarus_point p[CLARUS_TARGETS_MAX];

    if (argc < 2 || toy_lang(&L, argv[1]) != 0) {
        fprintf(stderr, "no fixture pack\n");
        return 1;
    }
    CHECK_EQ(clarus_arena_create(&a, 1 << 12, 1 << 26), 0);
    CHECK_EQ(fx_build(a, &s, CLARUS_CHK_TIMED), 0);
    clarus_targets_bind(&L);
    CHECK(L.ordered_targets == NULL);
    CHECK_EQ(clarus_targets_ready(&L), 0);
    binding(L, s);

    /* segment 0, b: 0 to 60 ms, no lead, a tail of 15 (R = 45); the next lead ends at 90 */
    static const want w0[] = {
        { CLARUS_T_AV, 0, 0, 2 }, { CLARUS_T_AV, 45, 0, 2 }, { CLARUS_T_AV, 45, 60, 2 }, { CLARUS_T_AV, 60, 60, 2 },
        { CLARUS_T_F1, 75, 7, 0 }, { CLARUS_T_F1, 90, 0, 0 }
    };
    expect(&L, s, 0, w0, 6);
    /* segment 1, a: 60 to 160, lead 30, primary stress, 100 ms: a pair, and nothing on F1 */
    static const want w1[] = { { CLARUS_T_AV, 90, 400, 0 }, { CLARUS_T_AV, 160, 500, 0 } };
    expect(&L, s, 1, w1, 2);
    /* segment 2, k: 160 to 230, lead 20, tail 10; the next lead ends at 255 */
    static const want w2[] = {
        { CLARUS_T_AV, 180, 0, 2 }, { CLARUS_T_AV, 220, 0, 2 }, { CLARUS_T_AV, 220, 60, 2 }, { CLARUS_T_AV, 230, 60, 2 },
        { CLARUS_T_F1, 242, 7, 0 }, { CLARUS_T_F1, 260, 0, 0 }
    };
    expect(&L, s, 2, w2, 6);
    /* segment 3, a: 230 to 350, lead 25, unstressed: half way through its interior, 255 + 47 */
    static const want w3[] = { { CLARUS_T_AV, 302, 250, 1 } };
    expect(&L, s, 3, w3, 1);

    /* the watcher is handed the vector and the anchors the points are computed from */
    clarus_feat_watch fw = { NULL, watch };
    CHECK_EQ(clarus_targets_features(&L, s, 0, &fw), 0);
    CHECK_EQ(clarus_targets_default(&L, s, 0, p, CLARUS_TARGETS_MAX, &fw), 6);
    CHECK_EQ(calls_local, 2);
    CHECK_EQ(calls_anchors, 2);
    CHECK_EQ(seen_dur, 60);
    CHECK_EQ(seen_r, 45);

    /* too little room */
    CHECK_EQ(clarus_targets_default(&L, s, 0, p, 3, NULL), CLARUS_E_LIMIT);
    /* the voice comes after: this stage answers what the voice answers (model/voice.h) */
    int n = clarus_targets_segment(&L, s, 1, p, CLARUS_TARGETS_MAX, NULL);
    CHECK_EQ(n, 2);
    CHECK_EQ(p[0].v, 400);                      /* the default voice asks for no codes */
    /* a voice that asks for codes: the record of AV.voice decides AV's points (model/voice.h) */
    {
        clarus_voice_state *v = &s->voice[s->seg[1].voice];
        int32_t y = v->v[5];
        v->v[5] = 50;                           /* breathiness: the toy has no voice model for a female voice */
        CHECK_EQ(clarus_targets_segment(&L, s, 1, p, CLARUS_TARGETS_MAX, NULL), 2);
        CHECK_EQ(p[0].v, 398);
        CHECK_EQ(p[1].v, 500);
        /* a record of another length than the track's points: the laws stand */
        CHECK_EQ(clarus_targets_segment(&L, s, 0, p, CLARUS_TARGETS_MAX, NULL), 6);
        CHECK_EQ(p[2].v, 60);
        v->v[5] = y;
    }
    /* an anchor not yet settled: segment 2's F1 reads the end of segment 3's lead, which is then
       taken to be the horizon, the end of the lead of the first segment after segment 2's
       syllable (segment 4's, at 380): B>NA@1/2 gives 230 + 75, and B+30, 260, waits for it so
       that the track's times do not go back (model/targets.c, form_time) */
    s->seg[3].timed &= (uint8_t)~CLARUS_SEG_LEAD_FINAL;
    static const want w2u[] = {
        { CLARUS_T_AV, 180, 0, 2 }, { CLARUS_T_AV, 220, 0, 2 }, { CLARUS_T_AV, 220, 60, 2 }, { CLARUS_T_AV, 230, 60, 2 },
        { CLARUS_T_F1, 305, 7, 0 }, { CLARUS_T_F1, 305, 0, 0 }
    };
    expect(&L, s, 2, w2u, 6);
    s->seg[3].timed |= CLARUS_SEG_LEAD_FINAL;
    expect(&L, s, 2, w2, 6);
    /* a very short interior: segment 2 writes F1 7 then 0; with its span cut to 35 ms its
       interior is 35 - 20 = 15 and both points take the mean, 7 / 2 toward zero = 3; at 16 ms
       the two targets stand */
    {
        clarus_ms dur = s->seg[2].dur;
        int32_t f1[2] = { -1, -1 };
        int k = 0;

        s->seg[2].dur = 35;
        n = clarus_targets_default(&L, s, 2, p, CLARUS_TARGETS_MAX, NULL);
        CHECK_EQ(n, 6);
        for (int i = 0; i < n; i++)
            if (p[i].track == CLARUS_T_F1 && k < 2)
                f1[k++] = p[i].v;
        CHECK_EQ(k, 2);
        CHECK_EQ(f1[0], 3);
        CHECK_EQ(f1[1], 3);
        s->seg[2].dur = 36;
        n = clarus_targets_default(&L, s, 2, p, CLARUS_TARGETS_MAX, NULL);
        k = 0;
        for (int i = 0; i < n; i++)
            if (p[i].track == CLARUS_T_F1 && k < 2)
                f1[k++] = p[i].v;
        CHECK_EQ(k, 2);
        CHECK_EQ(f1[0], 7);
        CHECK_EQ(f1[1], 0);
        s->seg[2].dur = dur;
    }
    /* a segment whose pieces are not settled */
    s->seg[0].timed &= (uint8_t)~CLARUS_SEG_DUR_SET;
    CHECK_EQ(clarus_targets_default(&L, s, 0, p, CLARUS_TARGETS_MAX, NULL), CLARUS_E_STATE);
    CHECK_EQ(clarus_targets_features(&L, s, 0, &fw), CLARUS_E_STATE);
    CHECK_EQ(clarus_targets_default(&L, s, 99, p, CLARUS_TARGETS_MAX, NULL), CLARUS_E_ARG);
    /* a language with no targets model */
    memset(&empty, 0, sizeof empty);
    CHECK_EQ(clarus_targets_ready(&empty), CLARUS_E_DATA);
    CHECK_EQ(clarus_targets_default(&empty, s, 1, p, CLARUS_TARGETS_MAX, NULL), CLARUS_E_DATA);

    clarus_arena_destroy(a);
    free(kept);
    return clarus_test_end();
}
