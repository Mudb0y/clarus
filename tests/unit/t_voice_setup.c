/*
 * tests/unit/t_voice_setup.c -- voice setup computation on the synthetic packs of
 * tests/vectors/voice/packs: formant count, voice class, gains, moving formant bandwidth/cap
 * constants, volume scaling across voice modes (including both volume-0 modes), and B5F memory.
 */
#include "test.h"
#include "t_voice_common.h"

#include "synth/synth.h"

static clarus_langdata T, S, LT;

static clarus_setup su(const clarus_langdata *L, int g, int H, int v, int rate)
{
    clarus_voice_state st = voice_of(g, H, 65, 30, 0, 0, 50, v, rate);
    clarus_setup out;
    memset(&out, 0xAA, sizeof out);
    CHECK_EQ(clarus_voice_setup(L, &st, &out), 0);
    return out;
}

static void formants_and_gains(void)
{
    /* 2.1 */
    CHECK_EQ(su(&T, 0, 31, 80, 11025).NF, 5);
    CHECK_EQ(su(&T, 0, 30, 80, 11025).NF, 4);
    CHECK_EQ(su(&T, 1, 41, 80, 11025).NF, 5);
    CHECK_EQ(su(&T, 1, 40, 80, 11025).NF, 4);
    CHECK_EQ(su(&T, 1, 0, 80, 11025).NF, 4);
    CHECK_EQ(su(&T, 0, 31, 80, 8000).NF, 4);
    CHECK_EQ(su(&T, 0, 30, 80, 8000).NF, 3);
    CHECK_EQ(su(&T, 1, 41, 80, 8000).NF, 4);
    CHECK_EQ(su(&T, 1, 40, 80, 8000).NF, 3);
    /* 2.3: at volume 80 the level is 100 and G0 is the base */
    CHECK_EQ(su(&T, 0, 50, 80, 11025).G0, 4);
    CHECK_EQ(su(&T, 1, 50, 80, 11025).G0, 3);
    CHECK_EQ(su(&T, 1, 20, 80, 11025).G0, 5);               /* a small female voice, at either rate */
    CHECK_EQ(su(&T, 1, 20, 80, 8000).G0, 5);
    CHECK_EQ(su(&T, 0, 30, 80, 8000).G0, 7);                /* "a male voice has base 7 up to H = 30 and 4 above it" */
    CHECK_EQ(su(&T, 0, 31, 80, 8000).G0, 4);
    CHECK_EQ(su(&T, 1, 29, 80, 8000).G0, 5);                /* "a female voice has 5 below 30, 7 from 30 to 40, 3 above" */
    CHECK_EQ(su(&T, 1, 30, 80, 8000).G0, 7);
    CHECK_EQ(su(&T, 1, 40, 80, 8000).G0, 7);
    CHECK_EQ(su(&T, 1, 41, 80, 8000).G0, 3);
    for (int g = 0; g < 2; g++) {
        clarus_setup s = su(&T, g, 50, 80, 11025);
        CHECK_EQ(s.GH, 6);
        CHECK_EQ(s.GV, g ? -3 : -5);
        CHECK_EQ(s.GF, g ? -7 : 0);
        CHECK_EQ(s.SR, 11025);
        CHECK_EQ(s.RS, 8);
        CHECK_EQ(s.OS, 0);
        CHECK_EQ(s.time_scale, 100);
    }
}

static void volume(void)
{
    /* 3: m = 100 + tdiv(17 (v - 80), 2) above 80: 108 at 81, 202 at 92, 270 at 100; G0 stays at the base */
    CHECK_EQ(su(&T, 0, 50, 81, 11025).volume, 108);
    CHECK_EQ(su(&T, 0, 50, 92, 11025).volume, 202);
    CHECK_EQ(su(&T, 0, 50, 100, 11025).volume, 270);
    CHECK_EQ(su(&T, 0, 50, 100, 11025).G0, 4);
    /* "base - 2 at 72, base - 6 at 60, base - 9 at 50, base - 21 at 13, base - 24 at 1", multiplier 100 */
    CHECK_EQ(su(&T, 0, 50, 72, 11025).G0, 4 - 2);
    CHECK_EQ(su(&T, 0, 50, 60, 11025).G0, 4 - 6);
    CHECK_EQ(su(&T, 0, 50, 50, 11025).G0, 4 - 9);
    CHECK_EQ(su(&T, 0, 50, 13, 11025).G0, 4 - 21);
    CHECK_EQ(su(&T, 0, 50, 1, 11025).G0, 4 - 24);
    CHECK_EQ(su(&T, 0, 50, 60, 11025).volume, 100);
    CHECK_EQ(su(&T, 0, 50, 80, 11025).volume, 100);
    /* volume 0 is language data: the toy language's volume 0 is not silent (multiplier 100, level 0:
       G0 = base - 25), the other's is (multiplier 0, level 100: G0 = base) */
    CHECK_EQ(su(&T, 0, 50, 0, 11025).volume, 100);
    CHECK_EQ(su(&T, 0, 50, 0, 11025).G0, 4 - 25);
    CHECK_EQ(su(&S, 0, 50, 0, 11025).volume, 0);
    CHECK_EQ(su(&S, 0, 50, 0, 11025).G0, 4);
    CHECK_EQ(su(&S, 0, 50, 1, 11025).volume, 100);
    /* the later lineage, in real arithmetic: 109 at 81 and 126 at 83 (equal to the other's at even v),
       and G0 truncated at the end: at v = 68 (level 85) a male voice has 0 where the other has 1 */
    CHECK_EQ(su(&LT, 0, 50, 81, 11025).volume, 109);
    CHECK_EQ(su(&LT, 0, 50, 83, 11025).volume, 126);
    CHECK_EQ(su(&T, 0, 50, 83, 11025).volume, 125);
    CHECK_EQ(su(&LT, 0, 50, 92, 11025).volume, 202);
    CHECK_EQ(su(&LT, 0, 50, 100, 11025).volume, 270);
    CHECK_EQ(su(&LT, 0, 50, 68, 11025).G0, 0);
    CHECK_EQ(su(&T, 0, 50, 68, 11025).G0, 1);
    CHECK_EQ(su(&LT, 0, 50, 72, 11025).G0, 1);             /* trunc(4 - 2.5) */
}

static void constants(void)
{
    clarus_setup s = su(&T, 0, 50, 92, 11025);
    /* 2.4: the five that move, for an ordinary voice */
    CHECK_EQ(s.konst[CLARUS_P_DF1], 0);
    CHECK_EQ(s.konst[CLARUS_P_BTZ], 90);
    CHECK_EQ(s.konst[CLARUS_P_B3F], 350);
    CHECK_EQ(s.konst[CLARUS_P_B4F], 500);
    CHECK_EQ(s.konst[CLARUS_P_B5F], 500);
    /* the others are the language's: the toy table gives each position plus 1000 */
    CHECK_EQ(s.konst[CLARUS_P_F6], 1000 + CLARUS_P_F6);
    CHECK_EQ(s.konst[CLARUS_P_B8F], 1000 + CLARUS_P_B8F);
    CHECK_EQ(s.konst[CLARUS_P_ATV], 1000 + CLARUS_P_ATV);
    CHECK_EQ(s.konst[CLARUS_P_DB1], 1000 + CLARUS_P_DB1);
    /* what no request carries: the frame period and the driven positions */
    CHECK_EQ(s.konst[CLARUS_P_UI], 0);
    for (int pos = 1; pos < CLARUS_FRAME_N; pos++)
        if (clarus_frame_track(pos) >= 0)
            CHECK_EQ(s.konst[pos], 0);
    /* the three-formant voice: 8,000 Hz with a male voice of H <= 30 or a female voice of 30..40 */
    s = su(&T, 0, 30, 92, 8000);
    CHECK_EQ(s.konst[CLARUS_P_DF1], 100);
    CHECK_EQ(s.konst[CLARUS_P_BTZ], 15);
    CHECK_EQ(s.konst[CLARUS_P_B3F], 1000);
    CHECK_EQ(s.konst[CLARUS_P_B4F], 1000);
    CHECK_EQ(s.konst[CLARUS_P_B5F], 0);                        /* "not written": 0 on a new instance */
    s = su(&T, 1, 35, 92, 8000);
    CHECK_EQ(s.konst[CLARUS_P_BTZ], 15);
    /* the small female voice, at either rate */
    for (int rate = 8000; rate <= 11025; rate += 3025) {
        s = su(&T, 1, 29, 92, rate);
        CHECK_EQ(s.konst[CLARUS_P_DF1], 0);
        CHECK_EQ(s.konst[CLARUS_P_BTZ], 90);
        CHECK_EQ(s.konst[CLARUS_P_B3F], 1000);
        CHECK_EQ(s.konst[CLARUS_P_B4F], 1000);
        CHECK_EQ(s.konst[CLARUS_P_B5F], 0);
    }
    /* B5F retains the last active value when switching to a voice that leaves B5F unchanged */
    {
        clarus_voice_state ord = voice_of(0, 50, 65, 30, 0, 0, 50, 92, 11025);
        clarus_voice_state small = voice_of(1, 20, 65, 30, 0, 0, 50, 92, 11025);
        clarus_setup a, b;
        CHECK_EQ(clarus_voice_setup_from(&T, &ord, NULL, &a), 0);
        CHECK_EQ(clarus_voice_setup_from(&T, &small, &a, &b), 0);
        CHECK_EQ(b.konst[CLARUS_P_B5F], 500);
        CHECK_EQ(clarus_voice_setup_from(&T, &ord, &b, &a), 0);
        CHECK_EQ(a.konst[CLARUS_P_B5F], 500);
    }
}

static void independence_and_domain(void)
{
    /* setup depends only on gender, head size, volume, and sample rate */
    clarus_voice_state a = voice_of(1, 35, 0, 0, 0, 0, 0, 70, 8000);
    clarus_voice_state b = voice_of(1, 35, 100, 100, 100, 100, 250, 70, 8000);
    clarus_setup x, y;

    CHECK_EQ(clarus_voice_setup(&T, &a, &x), 0);
    CHECK_EQ(clarus_voice_setup(&T, &b, &y), 0);
    CHECK(clarus_setup_equal(&x, &y));
    /* the domain */
    a = voice_of(2, 50, 65, 30, 0, 0, 50, 92, 11025);
    CHECK_EQ(clarus_voice_setup(&T, &a, &x), CLARUS_E_ARG);
    a = voice_of(0, 101, 65, 30, 0, 0, 50, 92, 11025);
    CHECK_EQ(clarus_voice_setup(&T, &a, &x), CLARUS_E_ARG);
    a = voice_of(0, 50, 65, 30, 0, 0, 251, 92, 11025);
    CHECK_EQ(clarus_voice_setup(&T, &a, &x), CLARUS_E_ARG);
    a = voice_of(0, 50, 65, 30, 0, 0, 50, 92, 22050);
    CHECK_EQ(clarus_voice_setup(&T, &a, &x), CLARUS_E_ARG);
}

/* every set-up this module makes, for every gender, head size, volume and native rate, in both
   lineages and with volume 0 silent and not, is inside the domain the synthesiser is specified in */
static void domain_of_the_synthesiser(void)
{
    const clarus_langdata *ls[4] = { &T, &S, &LT, &T };

    for (int li = 0; li < 3; li++)
        for (int rate = 8000; rate <= 11025; rate += 3025)
            for (int g = 0; g < 2; g++)
                for (int H = 0; H <= 100; H++)
                    for (int v = 0; v <= 100; v++) {
                        clarus_setup x = su(ls[li], g, H, v, rate);
                        clarus_synth_cfg cfg = clarus_synth_cfg_of(&x);
                        CHECK_EQ(clarus_synth_cfg_check(&cfg), 0);
                        CHECK(x.NF >= 3 && x.NF <= 5);
                        CHECK(x.volume >= 0 && x.volume <= 270);
                    }
}

static void readiness(void)
{
    clarus_langdata empty;
    uint8_t none[32] = { 0 };

    CHECK_EQ(clarus_voice_ready(&T), 0);
    CHECK_EQ(clarus_voice_ready(&S), 0);
    memset(&empty, 0, sizeof empty);
    CHECK_EQ(clarus_voice_ready(&empty), CLARUS_E_DATA);
    (void)none;
}

int main(int argc, char **argv)
{
    if (argc < 2 || voice_toy(&T, argv[1], "toy", 0) != 0 || voice_toy(&S, argv[1], "silent", 0) != 0 ||
        voice_toy(&LT, argv[1], "toy", 1) != 0) {
        fprintf(stderr, "cannot open the fixture packs of the voice\n");
        return 1;
    }
    formants_and_gains();
    volume();
    constants();
    independence_and_domain();
    domain_of_the_synthesiser();
    readiness();
    return clarus_test_end();
}
