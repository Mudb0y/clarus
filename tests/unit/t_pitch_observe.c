/*
 * t_pitch_observe -- stage E's observe entry on the hand-made stretch of t_utt_fixture.h: the
 * class it writes into each point it is shown, the state it leaves, the refusal of a point no
 * class describes, and the unit of the lengths the stage's decisions read.
 *
 * The lengths: speed changes durations without altering target placement logic, so the stage
 * normalises a syllable's lengths as they would be at speed 50: round(100 d / P). The fixture's
 * first syllable is 160 ms with a nucleus of 100 and an onset of 60 (t_feat_golden.c); at P = 67
 * the stage reads 239, 149 and 90, and keeps the nominal length of the pause after the second
 * syllable (150). Values follow from the fixture by that arithmetic.
 *
 * The syllable a target is made on (clarus_pitch_made_on) and the segment a time form reads
 * (clarus_pitch_base_seg), on the fixture's pieces: syllable 1 begins with a consonant at 160 ms whose
 * lead is 20 ms, syllable 3 with a vowel at 1,086 ms whose lead of 30 ms is divided at 12.
 */
#include "test.h"
#include "t_feat_common.h"

#include "model/pitch.h"

static clarus_langdata L;
static clarus_stretch *S;
static int32_t seen[CLARUS_FEAT_MAX];
static int nseen;

static void watch_fn(void *ctx, const clarus_stretch *s, int set, uint32_t item, const int32_t *vec, int n)
{
    (void)ctx;
    (void)s;
    (void)item;
    if (set == CLARUS_FS_PITCH && n <= CLARUS_FEAT_MAX) {
        memcpy(seen, vec, (size_t)n * sizeof *vec);
        nseen = n;
    }
}

static const clarus_feat_watch W = { NULL, watch_fn };

static void rebuild(void)
{
    static clarus_arena *a;

    if (a != NULL)
        clarus_arena_destroy(a);
    CHECK_EQ(clarus_arena_create(&a, 1 << 12, 1 << 26), 0);
    CHECK_EQ(fx_build(a, &S, CLARUS_CHK_TIMED), 0);
}

static int32_t f(const char *name)
{
    return seen[clarus_feat_index(CLARUS_FS_PITCH, name)];
}

static void set_speed(int32_t P)
{
    for (uint32_t v = 0; v < S->nvoice; v++)
        S->voice[v].work[CLARUS_VW_SPEED] = P;
}

static void lengths(void)
{
    clarus_pitch_state st;

    rebuild();
    clarus_pitch_begin(&st);
    CHECK_EQ(clarus_pitch_observe(&L, S, 0, false, &st, NULL, 0, &W), 0);
    CHECK(nseen > 0);
    CHECK_EQ(f("syl_dur"), 160);
    CHECK_EQ(f("nuc_dur"), 100);
    CHECK_EQ(f("pre_dur"), 60);

    rebuild();
    set_speed(67);
    clarus_pitch_begin(&st);
    CHECK_EQ(clarus_pitch_observe(&L, S, 0, false, &st, NULL, 0, &W), 0);
    CHECK_EQ(f("syl_dur"), 239);                        /* 16000 / 67 = 238.8 */
    CHECK_EQ(f("nuc_dur"), 149);                        /* 10000 / 67 = 149.3 */
    CHECK_EQ(f("pre_dur"), 90);                         /*  6000 / 67 =  89.6 */
    CHECK_EQ(clarus_pitch_observe(&L, S, 1, false, &st, NULL, 0, &W), 0);
    CHECK_EQ(f("pause_ms"), 150);                       /* nominal: not scaled */
    CHECK_EQ(f("v_speed"), 67);

    /* a length that is not there stays "not yet" */
    rebuild();
    set_speed(67);
    S->seg[5].timed &= (uint8_t)~CLARUS_SEG_DUR_SET;
    clarus_pitch_begin(&st);
    st.next_syl = 2;
    CHECK_EQ(clarus_pitch_observe(&L, S, 2, false, &st, NULL, 0, &W), 0);
    CHECK_EQ(f("syl_dur"), CLARUS_FEAT_NOTYET_INT);
}

static void labels(void)
{
    clarus_pitch_state st;
    clarus_point p[5];
    int role;

    rebuild();
    clarus_pitch_begin(&st);
    memset(p, 0, sizeof p);
    for (int k = 0; k < 5; k++) {
        p[k].track = CLARUS_T_F0;
        p[k].kind = CLARUS_PT_POINT;
        p[k].t = 10 + 20 * k;
        p[k].v = 1000 + k;
    }
    role = clarus_pitch_role(&L, S, 0, false);
    CHECK(role >= 0 && role < CLARUS_PR_N);
    CHECK_EQ(clarus_pitch_observe(&L, S, 0, false, &st, p, 5, &W), 0);
    for (int k = 0; k < 5; k++)                         /* the last rank stands for every later one */
        CHECK_EQ(CLARUS_PITCH_RULE_CLASS(p[k].rule),
                 role * CLARUS_PITCH_RANKS + (k < CLARUS_PITCH_RANKS ? k : CLARUS_PITCH_RANKS - 1));
    CHECK_EQ(st.last_t, 90);
    CHECK_EQ(st.last_v, 1004);
    CHECK_EQ(st.next_syl, 1);

    /* the next item reads that state, and a point not later than the last one is refused */
    CHECK_EQ(clarus_pitch_observe(&L, S, 1, false, &st, NULL, 0, &W), 0);
    CHECK_EQ(f("last_v"), 1004);
    p[0].t = 90;
    CHECK_EQ(clarus_pitch_observe(&L, S, 2, false, &st, p, 1, &W), CLARUS_E_DATA);
    /* syllables are taken in order */
    CHECK_EQ(clarus_pitch_observe(&L, S, 0, false, &st, NULL, 0, &W), CLARUS_E_STATE);
}

/* Back-recovering target heights from given F0 points: recovers heights from the item's frame
   at the target syllable; the next item in the phrase reads them while a new phrase resets them.
   When pitch fluctuation range is below the threshold, heights cannot be inverted and remain unset. */
static void heights(void)
{
    clarus_pitch_state st;
    clarus_pitch_item it;
    clarus_point p[2];
    static const int32_t h[2] = { 50, 120 };

    rebuild();
    CHECK_EQ(clarus_pitch_item_of(&L, S, 0, false, NULL, &it), 0);
    CHECK(it.frame.W >= 100);
    memset(p, 0, sizeof p);
    for (int k = 0; k < 2; k++) {
        int dn;

        p[k].track = CLARUS_T_F0;
        p[k].kind = CLARUS_PT_POINT;
        p[k].t = 20 + 60 * k;
        dn = clarus_pitch_made_on(&L, S, 0, p[k].t, p[k].t);
        dn = dn < 0 ? 1 : dn;
        p[k].v = clarus_pitch_value(&it.frame, it.n - dn > 0 ? it.n - dn : 0, h[k]);
    }
    clarus_pitch_begin(&st);
    CHECK_EQ(st.last_h, CLARUS_PITCH_H_NONE);
    CHECK_EQ(clarus_pitch_observe(&L, S, 0, false, &st, p, 2, &W), 0);
    CHECK_EQ(st.last_h, 120);
    if (it.role == CLARUS_PR_OTHER || it.role == CLARUS_PR_FIRST)
        CHECK_EQ(st.last_high, 120);
    CHECK_EQ(clarus_pitch_observe(&L, S, 1, false, &st, NULL, 0, &W), 0);
    CHECK_EQ(f("last_h"), 120);
    CHECK_EQ(clarus_pitch_observe(&L, S, 2, false, &st, NULL, 0, &W), 0);
    CHECK_EQ(f("last_h"), CLARUS_FEAT_NOTYET_INT);         /* syllable 2 is in the next phrase */
    CHECK_EQ(f("last_high"), CLARUS_FEAT_NOTYET_INT);

    /* the fluctuation at its least: no height */
    rebuild();
    for (uint32_t v = 0; v < S->nvoice; v++)
        S->voice[v].work[CLARUS_VW_RANGE] = 1;
    CHECK_EQ(clarus_pitch_item_of(&L, S, 0, false, NULL, &it), 0);
    CHECK(it.frame.W < 100);
    clarus_pitch_begin(&st);
    CHECK_EQ(clarus_pitch_observe(&L, S, 0, false, &st, p, 2, &W), 0);
    CHECK_EQ(st.last_h, CLARUS_PITCH_H_NONE);
}

/* Two points at the same millisecond: refused in integer-frame mode except at time 0 (where a
   track may open with two); accepted at any time in scaled-rational later-frame mode, whose points
   go straight to the track (pitch.c too_early). Out-of-order decreasing times are always refused. */
static void same_time(void)
{
    clarus_pitch_state st;
    clarus_point p[2];

    memset(p, 0, sizeof p);
    for (int k = 0; k < 2; k++) {
        p[k].track = CLARUS_T_F0;
        p[k].kind = CLARUS_PT_POINT;
        p[k].t = 0;
        p[k].v = 1000;
    }
    rebuild();
    clarus_pitch_begin(&st);
    CHECK_EQ(clarus_pitch_observe(&L, S, 0, false, &st, p, 2, &W), 0);     /* both at 0: taken */
    p[0].t = p[1].t = 7;
    rebuild();
    clarus_pitch_begin(&st);
    CHECK_EQ(clarus_pitch_observe(&L, S, 0, false, &st, p, 2, &W), CLARUS_E_DATA);
    p[0].t = p[1].t = 0;
    rebuild();
    for (uint32_t v = 0; v < S->nvoice; v++) {
        S->voice[v].frac = 1;
        S->voice[v].work[CLARUS_VW_PITCH] *= CLARUS_VW_FRAC;
    }
    clarus_pitch_begin(&st);
    CHECK_EQ(clarus_pitch_observe(&L, S, 0, false, &st, p, 2, &W), 0);
    rebuild();
    for (uint32_t v = 0; v < S->nvoice; v++) {
        S->voice[v].frac = 1;
        S->voice[v].work[CLARUS_VW_PITCH] *= CLARUS_VW_FRAC;
    }
    p[0].t = 5;
    p[1].t = 4;
    clarus_pitch_begin(&st);
    CHECK_EQ(clarus_pitch_observe(&L, S, 0, false, &st, p, 2, &W), CLARUS_E_DATA);
}

static void made_on(void)
{
    uint32_t g;

    rebuild();
    CHECK_EQ(clarus_pitch_made_on(&L, S, 1, 150, 150), 1);      /* before the syllable */
    CHECK_EQ(clarus_pitch_made_on(&L, S, 1, 160, 160), 1);      /* in the consonant's lead */
    CHECK_EQ(clarus_pitch_made_on(&L, S, 1, 179, 179), 1);
    CHECK_EQ(clarus_pitch_made_on(&L, S, 1, 180, 180), 0);      /* past it */
    CHECK_EQ(clarus_pitch_made_on(&L, S, 1, 260, 260), 0);
    CHECK_EQ(clarus_pitch_made_on(&L, S, 3, 1097, 1097), 1);     /* the first piece of a vowel's lead */
    CHECK_EQ(clarus_pitch_made_on(&L, S, 3, 1098, 1098), 0);     /* its second piece */
    CHECK_EQ(clarus_pitch_made_on(&L, S, 3, 1116, 1116), 0);
    CHECK_EQ(clarus_pitch_made_on(&L, S, 3, 1000, 1116), 0);   /* a span from before, past the lead */
    CHECK_EQ(clarus_pitch_made_on(&L, S, 1, 150, 190), 1);     /* not so for a consonant */
    S->seg[9].fold = 0;                                 /* a lead of one piece: the tree's */
    CHECK_EQ(clarus_pitch_made_on(&L, S, 3, 1100, 1100), CLARUS_PITCH_DN_FITTED);
    CHECK_EQ(clarus_pitch_made_on(&L, S, 5, 1100, 1100), CLARUS_E_ARG);

    rebuild();
    CHECK_EQ(clarus_pitch_base_seg(&L, S, 1, false, CLARUS_PITCH_BASE_FIRST, &g), 0);
    CHECK_EQ(g, 2u);
    CHECK_EQ(clarus_pitch_base_seg(&L, S, 1, false, CLARUS_PITCH_BASE_BEFORE, &g), 0);
    CHECK_EQ(g, 1u);
    CHECK_EQ(clarus_pitch_base_seg(&L, S, 3, false, CLARUS_PITCH_BASE_BEFORE, &g), 0);
    CHECK_EQ(g, 8u);
    CHECK_EQ(clarus_pitch_base_seg(&L, S, 4, true, CLARUS_PITCH_BASE_FIRST, &g), 0);
    CHECK_EQ(g, 4u);
    CHECK_EQ(clarus_pitch_base_seg(&L, S, 0, false, CLARUS_PITCH_BASE_BEFORE, &g), CLARUS_E_STATE);
    CHECK_EQ(clarus_pitch_base_seg(&L, S, 0, false, CLARUS_PITCH_BASES, &g), CLARUS_E_ARG);
}

/* A flat floor (pitch.h clarus_pitch_model_flat, clarus_pitch_state.flat): the fixture's pack has no
   `frame.flat`, so the frame declines (x > 0 for this phrase and voice) unless the state asks for
   a flat floor, which makes x 0 and every syllable's floor B0; asking for a declining floor
   leaves the frame as it was. */
static void flat(void)
{
    clarus_pitch_state st;
    clarus_pitch_item it, it2;

    rebuild();
    CHECK_EQ(clarus_pitch_model_flat(&L), 0);
    clarus_pitch_begin(&st);
    CHECK_EQ(clarus_pitch_item_of(&L, S, 1, false, &st, &it), 0);
    CHECK(it.frame.x > 0);
    st.flat = 2;
    CHECK_EQ(clarus_pitch_item_of(&L, S, 1, false, &st, &it2), 0);
    CHECK_EQ(it2.frame.x, 0);
    CHECK_EQ(clarus_pitch_floor(&it2.frame, 5), it2.frame.B0);
    CHECK_EQ(it2.frame.W, it.frame.W);
    st.flat = 1;
    CHECK_EQ(clarus_pitch_item_of(&L, S, 1, false, &st, &it2), 0);
    CHECK_EQ(it2.frame.x, it.frame.x);
}

/* Japanese's frame (pitch.h clarus_pitch_model_group, clarus_pitch_state.group): the unit of the frame is
   the pause group, the syllables between two pauses of the plan, and not the plan's phrase. The
   fixture has a comma before word 1 and two pauses before word 2, so its groups are syllables 0-1,
   2, and 3-4, where its phrases are syllables 0-1 and 2-4. Syllable 4 is then n = 2 of S = 3 in
   its phrase and n = 1 of S = 2 in its group; syllable 3 is n = 1 of 3, and n = 0 of 2. When the
   two pauses before word 2 are voided (a repeated setting), there is no pause there, and the
   group runs from word 1 to the end: syllable 4 is again n = 2 of S = 3. The fixture's pack has
   no `frame.group`, so without the state's asking the frame is the phrase's. */
static void group(void)
{
    clarus_pitch_state st;
    clarus_pitch_item it;

    rebuild();
    CHECK_EQ(clarus_pitch_model_group(&L), 0);
    clarus_pitch_begin(&st);
    CHECK_EQ(clarus_pitch_item_of(&L, S, 4, false, &st, &it), 0);
    CHECK_EQ(it.n, 2);
    CHECK_EQ(it.S, 3);
    CHECK_EQ(it.frame.group, 0);
    st.group = 2;
    CHECK_EQ(clarus_pitch_item_of(&L, S, 4, false, &st, &it), 0);
    CHECK_EQ(it.n, 1);
    CHECK_EQ(it.S, 2);
    CHECK_EQ(it.frame.group, 1);
    CHECK_EQ(clarus_pitch_item_of(&L, S, 3, false, &st, &it), 0);
    CHECK_EQ(it.n, 0);
    CHECK_EQ(it.S, 2);
    CHECK_EQ(clarus_pitch_item_of(&L, S, 2, false, &st, &it), 0);
    CHECK_EQ(it.n, 0);
    CHECK_EQ(it.S, 1);
    CHECK_EQ(clarus_pitch_item_of(&L, S, 1, false, &st, &it), 0);
    CHECK_EQ(it.n, 1);
    CHECK_EQ(it.S, 2);
    /* the pause after syllable 4 stands for it, in its group */
    CHECK_EQ(clarus_pitch_item_of(&L, S, 14, true, &st, &it), 0);
    CHECK_EQ(it.n, 1);
    CHECK_EQ(it.S, 2);
    S->brk[1].voided = 1;
    S->brk[2].voided = 1;
    CHECK_EQ(clarus_pitch_item_of(&L, S, 4, false, &st, &it), 0);
    CHECK_EQ(it.n, 2);
    CHECK_EQ(it.S, 3);
    st.group = 1;
    rebuild();
    CHECK_EQ(clarus_pitch_item_of(&L, S, 4, false, &st, &it), 0);
    CHECK_EQ(it.n, 2);
    CHECK_EQ(it.frame.group, 0);
}

int main(int argc, char **argv)
{
    if (argc < 2 || feat_lang(&L, argv[1], "core") != 0) {
        fprintf(stderr, "no fixture pack\n");
        return 1;
    }
    lengths();
    labels();
    heights();
    same_time();
    made_on();
    flat();
    group();
    return clarus_test_end();
}
