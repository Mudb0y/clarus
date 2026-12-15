/*
 * tests/unit/t_feat_second.c -- what the features say of a syllable with a two-vowel nucleus
 * (pack/schema.h, THE RULE OF THE NUCLEUS): the first vowel is the nucleus for every feature that
 * asks for one. A toy inventory with an extra vowel `x` (t_utt_second.h) exercises two-phoneme
 * diphthongs (as in British English): the fixture's last syllable, "tai", is modified from two
 * sounds of one phoneme into `t a x`, with the second half as its own phoneme.
 */
#include "test.h"
#include "t_feat_common.h"
#include "t_utt_second.h"

static clarus_langdata L;
static clarus_stretch *S;

static void rebuild(bool second)
{
    static clarus_arena *a;

    if (a != NULL)
        clarus_arena_destroy(a);
    CHECK_EQ(clarus_arena_create(&a, 1 << 12, 1 << 26), 0);
    CHECK_EQ(fx_build(a, &S, CLARUS_CHK_TIMED), 0);
    L.inv = sx_inventory(second);
    /* "tai" is phones 7 8 (t, ai), the last of the stretch, and segments 10 11 12 13 (t ? a y);
       make it t a x: the diphthong's sounds become the vowel and the second half, each a phoneme
       of its own */
    S->phone[8].ph = FX_PH_A;
    CHECK(clarus_stretch_add_phone(S) >= 0);
    S->phone[9].ph = SX_PH_X;
    S->phone[9].syl = 4;
    S->syl[4].nphone = 3;
    S->seg[12].of = FX_PH_A;
    S->seg[13].of = SX_PH_X;
}

static int32_t val(clarus_featset set, const char *name, uint32_t i)
{
    int32_t v[CLARUS_FEAT_MAX];
    int k = clarus_feat_index(set, name);

    CHECK(k >= 0);
    switch (set) {
    case CLARUS_FS_REALISE: clarus_feat_realise(&L, S, i, v); break;
    case CLARUS_FS_DUR:     clarus_feat_dur(&L, S, i, NULL, v); break;
    case CLARUS_FS_PITCH:   clarus_feat_pitch(&L, S, i, NULL, v); break;
    default:             clarus_feat_local(&L, S, i, v); break;
    }
    return k >= 0 ? v[k] : -99;
}

int main(int argc, char **argv)
{
    if (argc < 2 || feat_lang(&L, argv[1], "core") != 0) {
        fprintf(stderr, "no fixture pack\n");
        return 1;
    }
    for (int pass = 0; pass < 2; pass++) {
        const bool second = pass == 0;

        rebuild(second);
        /* the check agrees: this is a stretch of one nucleus a syllable only where x is flagged */
        const clarus_inventory inv = sx_inventory(second);
        CHECK_EQ(clarus_stretch_check(&inv, S, CLARUS_CHK_TIMED, NULL), second ? CLARUS_E_OK : CLARUS_E_INTERNAL);

        /* stage C, per phone: phones 7 t, 8 a, 9 x of the syllable "tai" */
        CHECK_EQ(val(CLARUS_FS_REALISE, "nucleus", 7), 0);
        CHECK_EQ(val(CLARUS_FS_REALISE, "nucleus", 8), 1);
        CHECK_EQ(val(CLARUS_FS_REALISE, "nucleus", 9), second ? 0 : 1);
        /* a flagged vowel alone in its syllable is the nucleus (the syllable "a" is phone 6) */
        S->phone[6].ph = SX_PH_X;
        CHECK_EQ(val(CLARUS_FS_REALISE, "nucleus", 6), 1);
        /* stages D and F, per segment: the segments 12 a and 13 x; the second is no nucleus, the
           first is, whatever the flag */
        for (int pass2 = 0; pass2 < 2; pass2++) {
            clarus_featset set = pass2 == 0 ? CLARUS_FS_DUR : CLARUS_FS_LOCAL;

            CHECK_EQ(val(set, "nucleus", 10), 0);
            CHECK_EQ(val(set, "nucleus", 12), 1);
            CHECK_EQ(val(set, "nucleus", 13), 0);
        }
        /* stage E: the nucleus's sound is the first vowel's and the sound after it is a coda's */
        CHECK_EQ(val(CLARUS_FS_PITCH, "nuc_snd", 4), S->seg[12].sound);
        CHECK_EQ(val(CLARUS_FS_PITCH, "coda_cls", 4), CLARUS_CL_GLIDE);
        CHECK_EQ(val(CLARUS_FS_PITCH, "onset_n", 4), 2);
    }
    return clarus_test_end();
}
