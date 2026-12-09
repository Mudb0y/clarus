/*
 * tests/unit/t_feat_pitchctx.c -- stage E pitch-context features describing the next accent,
 * next stress, and sounds around a syllable's nucleus (model/feat_list.h, CLARUS_FL_PITCH), on the
 * hand-made stretch of t_utt_fixture.h.
 *
 * The expected numbers derive directly from the fixture's tables:
 *   syllables  0 "ba" 1 "ka" (word 0, phrase 0, accent 5, stresses 1 0); 2 "sa" (word 1, phrase
 *              1, accent -2, stress 2); 3 "a" (word 2, accent 3, stress 0); 4 "tai" (word 3,
 *              accent 5, stress 1), whose segments are t ? a y with the diphthong as two sounds;
 *   segments   0 b 1 a | 2 k 3 a | 4 pause | 5 s 6 a | 7 8 pauses | 9 a | 10 t 11 ? 12 a 13 y | 14.
 */
#include "test.h"
#include "t_feat_common.h"

static clarus_langdata L;
static clarus_stretch *S;

static int32_t pit(const char *name, uint32_t syl)
{
    int32_t v[CLARUS_FEAT_MAX];
    int i = clarus_feat_index(CLARUS_FS_PITCH, name);

    CHECK(i >= 0);
    clarus_feat_pitch(&L, S, syl, NULL, v);
    return i >= 0 ? v[i] : -99;
}

static void rebuild(void)
{
    static clarus_arena *a;

    if (a != NULL)
        clarus_arena_destroy(a);
    CHECK_EQ(clarus_arena_create(&a, 1 << 12, 1 << 26), 0);
    CHECK_EQ(fx_build(a, &S, CLARUS_CHK_TIMED), 0);
}

#define ED CLARUS_FEAT_EDGE

static void ahead(void)
{
    rebuild();
    /* the levels of the next three syllables of the phrase, where primary-stressed */
    CHECK_EQ(pit("acc_syl1", 0), ED);               /* "ka" is unstressed */
    CHECK_EQ(pit("acc_syl2", 0), ED);               /* "sa" is in the next phrase */
    CHECK_EQ(pit("acc_syl1", 2), ED);               /* "a": stress 0 */
    CHECK_EQ(pit("acc_syl2", 2), 5);                /* "tai": primary, its word at 5 */
    CHECK_EQ(pit("acc_syl3", 2), ED);               /* past the end of the phrase */
    CHECK_EQ(pit("acc_syl1", 3), 5);
    CHECK_EQ(pit("acc_syl1", 4), ED);
    /* how far the next stressed syllable is, secondary or primary; 0 for none in the phrase */
    CHECK_EQ(pit("syl_to_stress", 0), 0);           /* "ka" is unstressed and ends the phrase */
    CHECK_EQ(pit("syl_to_stress", 1), 0);
    CHECK_EQ(pit("syl_to_stress", 2), 2);
    CHECK_EQ(pit("syl_to_stress", 3), 1);
    CHECK_EQ(pit("syl_to_stress", 4), 0);
    /* a secondary stress counts, and a primary one on a word at a low level counts as stress
       while its level is still given as it is */
    S->syl[3].stress = 2;
    CHECK_EQ(pit("syl_to_stress", 2), 1);
    CHECK_EQ(pit("acc_syl1", 2), ED);
    S->syl[3].stress = 1;
    CHECK_EQ(pit("acc_syl1", 2), 3);
    S->word[2].accent = -1;
    CHECK_EQ(pit("acc_syl1", 2), -1);
}

static void sounds(void)
{
    rebuild();
    /* "ba": begins the stretch, one sound before the nucleus, open, a stop after it */
    CHECK_EQ(pit("onset_cls", 0), CLARUS_CL_STOP);
    CHECK_EQ(pit("onset_n", 0), 1);
    CHECK_EQ(pit("prev_cls", 0), ED);
    CHECK_EQ(pit("coda_cls", 0), ED);
    CHECK_EQ(pit("next_cls", 0), CLARUS_CL_STOP);
    /* "ka": a pause after it */
    CHECK_EQ(pit("prev_cls", 1), CLARUS_CL_VOWEL);
    CHECK_EQ(pit("next_cls", 1), CLARUS_CL_PAUSE);
    /* "sa": after a pause */
    CHECK_EQ(pit("onset_cls", 2), CLARUS_CL_FRICATIVE);
    CHECK_EQ(pit("prev_cls", 2), CLARUS_CL_PAUSE);
    /* "a": no onset, nothing after the nucleus in the syllable */
    CHECK_EQ(pit("onset_cls", 3), ED);
    CHECK_EQ(pit("onset_n", 3), 0);
    CHECK_EQ(pit("coda_cls", 3), ED);
    CHECK_EQ(pit("next_cls", 3), CLARUS_CL_STOP);
    /* "tai": the inserted glottal stop is the last sound before the nucleus; the diphthong's
       second sound is the nucleus, not a coda */
    CHECK_EQ(pit("onset_cls", 4), CLARUS_CL_GLOTTAL);
    CHECK_EQ(pit("onset_n", 4), 2);
    CHECK_EQ(pit("prev_cls", 4), CLARUS_CL_VOWEL);
    CHECK_EQ(pit("coda_cls", 4), ED);
    CHECK_EQ(pit("next_cls", 4), CLARUS_CL_PAUSE);
    /* a closed syllable: "ba" given the k as its third sound, "bak" */
    S->syl[0].nseg = 3;
    CHECK_EQ(pit("coda_cls", 0), CLARUS_CL_STOP);
    CHECK_EQ(pit("next_cls", 0), CLARUS_CL_VOWEL);
    CHECK_EQ(pit("onset_n", 0), 1);
    /* the segment after the syllable in a word the schedule has not realised is not yet */
    rebuild();
    S->words_realised = 3;
    CHECK_EQ(pit("next_cls", 3), CLARUS_FEAT_NOTYET);
    CHECK_EQ(pit("onset_cls", 3), ED);
}

int main(int argc, char **argv)
{
    if (argc < 2 || feat_lang(&L, argv[1], "core") != 0) {
        fprintf(stderr, "no fixture pack\n");
        return 1;
    }
    ahead();
    sounds();
    return clarus_test_end();
}
