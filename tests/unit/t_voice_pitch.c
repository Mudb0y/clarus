/*
 * tests/unit/t_voice_pitch.c -- pitch frame construction and declination curves: reference pitch
 * baselines, hand-calculated values, pitch window and floor bounds, phrase declination, and
 * confirming that the generated log/exp lookup tables agree across double and long double rounding
 * at every entry (checking sensitivity to host libm rounding).
 */
#include <math.h>

#include "test.h"
#include "t_voice_common.h"

static clarus_langdata T, LT;

static int target(int b, int f, int h, int x, int n)
{
    clarus_voice_pitch p;

    CHECK_EQ(clarus_voice_pitch_frame(&T, b, f, &p), 0);
    return clarus_voice_pitch_target(&p, h, x, n);
}

static void reference_pitch(void)
{
    /* 4.1, the formula of model/voice.h: R(b) = round(351.1128 + 48.8990 * 2^(0.063064 b)) in tenths
       of a hertz, worked out by hand (the power from e^(x ln 2), the sum rounded half up):
         b = 12: 0.063064 * 12 = 0.756768, 2^0.756768 = 1.68970, 48.8990 * 1.68970 = 82.625,
                 351.1128 + 82.625 = 433.74 -> 434
         b = 30: 1.89192, 2^1.89192 = 3.71129, * 48.8990 = 181.478, + 351.1128 = 532.59 -> 533
         b = 45: 2.83788, 2^2.83788 = 7.14969, * 48.8990 = 349.613, + 351.1128 = 700.73 -> 701
         b = 75: 4.7298, 2^4.7298 = 26.53455, * 48.8990 = 1297.51, + 351.1128 = 1648.63 -> 1649
         b = 90: 5.67576, 2^5.67576 = 51.11802, * 48.8990 = 2499.62, + 351.1128 = 2850.73 -> 2851 */
    CHECK_EQ(clarus_voice_ref_pitch(&T, 12), 434);
    CHECK_EQ(clarus_voice_ref_pitch(&T, 30), 533);
    CHECK_EQ(clarus_voice_ref_pitch(&T, 45), 701);
    CHECK_EQ(clarus_voice_ref_pitch(&T, 75), 1649);
    CHECK_EQ(clarus_voice_ref_pitch(&T, 90), 2851);
    for (int b = 1; b <= 100; b++)
        CHECK(clarus_voice_ref_pitch(&T, b) > clarus_voice_ref_pitch(&T, b - 1));
    /* b = 0: 2^0 = 1, 351.1128 + 48.8990 = 400.01 -> 400. b = 100: 2^6.3064 = 2^6 * 2^0.3064 =
       64 * 1.23662 = 79.144, * 48.8990 = 3870.0, + 351.1128 = 4221.1: a hertz band round it
       is held, 40 to 424 hertz, since the exact sum is not worked to the last digit here. */
    CHECK_EQ(clarus_voice_ref_pitch(&T, 0), 400);
    CHECK(clarus_voice_ref_pitch(&T, 100) > 4200 && clarus_voice_ref_pitch(&T, 100) < 4240);
    CHECK_EQ(clarus_voice_ref_pitch(&T, -1), CLARUS_E_ARG);
    CHECK_EQ(clarus_voice_ref_pitch(&T, 101), CLARUS_E_ARG);
    /* the later lineage's formula, its integer part: R(b) = floor(351.1024 + 48.8976 * 2^(0.0631 b))
         b = 2:  0.1262, 2^0.1262 = 1.09142, * 48.8976 = 53.368, + 351.1024 = 404.47 -> 404
         b = 40: 2.524, 2^2.524 = 5.75175, * 48.8976 = 281.247, + 351.1024 = 632.35 -> 632
         b = 70: 4.417, 2^4.417 = 21.36237, * 48.8976 = 1044.57, + 351.1024 = 1395.67 -> 1395
         b = 95: 5.9945, 2^5.9945 = 63.75648, * 48.8976 = 3117.54, + 351.1024 = 3468.64 -> 3468 */
    CHECK_EQ(clarus_voice_ref_pitch(&LT, 2), 404);
    CHECK_EQ(clarus_voice_ref_pitch(&LT, 40), 632);
    CHECK_EQ(clarus_voice_ref_pitch(&LT, 70), 1395);
    CHECK_EQ(clarus_voice_ref_pitch(&LT, 95), 3468);
}

static void frame(void)
{
    clarus_voice_pitch p;
    int differs = 0;

    for (int b = 0; b <= 100; b += 5) {
        int R = clarus_voice_ref_pitch(&T, b);
        /* f = 0: a monotone at the reference pitch, whatever the height and the syllable */
        CHECK_EQ(target(b, 0, 70, 3, 11), R);
        CHECK_EQ(target(b, 0, -20, 0, 1), R);
        CHECK_EQ(target(b, 0, 300, 40, 40), R);
        for (int f = 1; f <= 100; f += 3) {
            CHECK_EQ(clarus_voice_pitch_frame(&T, b, f, &p), 0);
            CHECK(p.W >= 4);                                    /* "for f >= 1, W >= 4" */
            CHECK_EQ(p.W, f * R / 100);
            CHECK_EQ(p.B0, R - 9 * p.W / 10);
            CHECK_EQ(p.Fmin, R / 2);
            /* "a height of 90 is the reference pitch itself, 0 is the bottom and 100 the top" (x = 0) */
            CHECK_EQ(target(b, f, 90, 0, 7), R);
            CHECK_EQ(target(b, f, 0, 0, 7), p.B0 > p.Fmin ? p.B0 : p.Fmin);
            CHECK_EQ(target(b, f, 100, 0, 7), p.B0 + p.W);
            /* "a target can never go below half the reference pitch" */
            CHECK_EQ(target(b, f, -1000000, 2, 9), p.Fmin);
            differs += target(b, f, 90, 5, 9) != R;
        }
    }
    CHECK(differs > 0);                                         /* declination is in force somewhere */
    CHECK_EQ(clarus_voice_pitch_frame(&T, 50, 101, &p), CLARUS_E_ARG);
    CHECK_EQ(clarus_voice_pitch_frame(&T, 101, 50, &p), CLARUS_E_ARG);
    CHECK_EQ(clarus_voice_pitch_target(&p, 90, 0, 0), CLARUS_E_ARG);
    CHECK_EQ(clarus_voice_pitch_target(&p, 90, -1, 5), CLARUS_E_ARG);
}

static void declination(void)
{
    clarus_voice_pitch p;

    /* the floor falls from B0 toward B0 - D, never rises, never below 0.9399 B0 (4.3: k stops at 127) */
    for (int b = 0; b <= 100; b += 10)
        for (int f = 10; f <= 100; f += 30)
            for (int n = 1; n <= 30; n += 4) {
                int prev, last;

                CHECK_EQ(clarus_voice_pitch_frame(&T, b, f, &p), 0);
                prev = clarus_voice_pitch_target(&p, 100, 0, n) - p.W;      /* the floor at x = 0 */
                CHECK_EQ(prev, p.B0);
                for (int x = 1; x <= n; x++) {
                    int fl = clarus_voice_pitch_target(&p, 100, x, n) - p.W;
                    CHECK(fl <= prev || fl == p.Fmin - p.W);
                    CHECK(fl >= (int)(p.B0 * 0.9399) - 1 || clarus_voice_pitch_target(&p, 100, x, n) == p.Fmin);
                    prev = fl;
                }
                last = clarus_voice_pitch_target(&p, 100, n, n) - p.W;
                /* the floor reaches B0 - D by the end, unless the cap of k stops it first */
                {
                    int D = 3 * n < p.Fmin ? 3 * n : p.Fmin, E = p.B0 - D > 0 ? p.B0 - D : 20;
                    CHECK(last >= E - 2 - E / 50 || last >= (int)(p.B0 * 0.9399) - 1);
                    CHECK(last <= p.B0);
                }
            }
    /* a phrase of one syllable: x = 1 is its end */
    CHECK_EQ(clarus_voice_pitch_frame(&T, 65, 100, &p), 0);
    CHECK(clarus_voice_pitch_target(&p, 0, 1, 1) <= clarus_voice_pitch_target(&p, 0, 0, 1));
}

static void tables(void)
{
    /* The code evaluates round(2048 ln(16 i)) and round(16384 e^(-k / 2048)) with the host's libm. Both
       tables are generated by formula (4.3), and these are all their entries: the host's double and
       a long double must round every one the same way, with room to spare. */
    double nearest = 1.0;

    for (int i = 1; i <= 262; i++) {
        double d = 2048.0 * log(16.0 * i);
        long double q = 2048.0L * logl(16.0L * i);
        CHECK_EQ((long long)floor(d + 0.5), (long long)floorl(q + 0.5L));
        double m = fabs(fmod(d, 1.0) - 0.5);
        if (m < nearest) nearest = m;
    }
    for (int k = 0; k <= 127; k++) {
        double d = 16384.0 * exp(-(double)k / 2048.0);
        long double q = 16384.0L * expl(-(long double)k / 2048.0L);
        CHECK_EQ((long long)floor(d + 0.5), (long long)floorl(q + 0.5L));
        double m = fabs(fmod(d, 1.0) - 0.5);
        if (m < nearest) nearest = m;
    }
    CHECK(nearest > 1e-4);                                  /* it is 0.0013: the host's libm has room to spare */
}

int main(int argc, char **argv)
{
    if (argc < 2 || voice_toy(&T, argv[1], "toy", 0) != 0 || voice_toy(&LT, argv[1], "toy", 1) != 0) {
        fprintf(stderr, "cannot open the fixture packs of the voice\n");
        return 1;
    }
    reference_pitch();
    frame();
    declination();
    tables();
    return clarus_test_end();
}
