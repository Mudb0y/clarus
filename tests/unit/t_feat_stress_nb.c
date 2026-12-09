/*
 * tests/unit/t_feat_stress_nb.c -- stage D features reporting the stress of the syllables one
 * and two steps before and after the segment's own (stress_prev, stress_next, stress_prev2,
 * stress_next2), on the hand-made stretch of t_utt_fixture.h:
 *   syllables  0 "ba" 1 "ka" | 2 "sa" | 3 "a" | 4 "tai", stresses 1 0 2 0 1;
 *   segments   0 b 1 a | 2 k 3 a | 4 pause | 5 s 6 a | 7 8 pauses | 9 a | 10 t 11 ? 12 a 13 y | 14.
 * The features count syllables in the stretch, across pauses and phrases; a pause, which is in no
 * syllable, has none.
 */
#include "test.h"
#include "t_feat_common.h"

static clarus_langdata core;
static clarus_stretch *S;

#define ED CLARUS_FEAT_EDGE

static void rebuild(void)
{
    static clarus_arena *a;

    if (a != NULL)
        clarus_arena_destroy(a);
    CHECK_EQ(clarus_arena_create(&a, 1 << 12, 1 << 26), 0);
    CHECK_EQ(fx_build(a, &S, CLARUS_CHK_TIMED), 0);
}

static int32_t feat(const char *name, uint32_t seg)
{
    int32_t v[CLARUS_FEAT_MAX];
    int i = clarus_feat_index(CLARUS_FS_DUR, name);

    CHECK(i >= 0);
    clarus_feat_dur(&core, S, seg, NULL, v);
    return i >= 0 ? v[i] : -99;
}

/* the four values of one segment: before two, before one, after one, after two */
static void four(uint32_t seg, int32_t p2, int32_t p1, int32_t n1, int32_t n2)
{
    CHECK_EQ(feat("stress_prev2", seg), p2);
    CHECK_EQ(feat("stress_prev", seg), p1);
    CHECK_EQ(feat("stress_next", seg), n1);
    CHECK_EQ(feat("stress_next2", seg), n2);
}

static void neighbours(void)
{
    rebuild();
    four(0, ED, ED, 0, 2);                  /* the first syllable: nothing before it */
    four(1, ED, ED, 0, 2);                  /* every segment of a syllable answers alike */
    four(3, ED, 1, 2, 0);
    four(4, ED, ED, ED, ED);                /* a pause is in no syllable */
    four(5, 1, 0, 0, 1);                    /* across the pause and into the next phrase */
    four(6, 1, 0, 0, 1);
    four(8, ED, ED, ED, ED);
    four(9, 0, 2, 1, ED);
    four(12, 2, 0, ED, ED);                 /* the last syllable: nothing after it */
    four(13, 2, 0, ED, ED);
    /* the values are the syllables' own and follow the plan */
    S->syl[2].stress = 1;
    four(3, ED, 1, 1, 0);
    four(12, 1, 0, ED, ED);
    four(6, 1, 0, 0, 1);                    /* not the syllable's own stress */
}

int main(int argc, char **argv)
{
    if (argc < 2 || feat_lang(&core, argv[1], "core") != 0) {
        fprintf(stderr, "no fixture pack\n");
        return 1;
    }
    neighbours();
    return clarus_test_end();
}
