/*
 * Synthesiser fixed-point arithmetic primitives verified directly against expected check values
 * before any audio is synthesised:
 *
 *   Q, QDIV, LIN            15-bit fixed-point multiply, divide, and dB linear table
 *   the noise generator     PRNG sequence and scaling
 *   the period arithmetic   F0 period conversion
 *   the pulse slope         saturation threshold and 1 dB below
 *   RES                     two-pole resonator coefficients
 *   the frication gains     activation floor and saturation limit
 *   the domain              clamped resonator A bounds across all rates and table indices;
 *                           diplophonic lead never longer than the closed phase
 */
#include "synth/synth_int.h"
#include "test.h"

static int32_t asr5(int32_t x)
{
    return x >= 0 ? x >> 5 : ~((~x) >> 5);
}

/* 5.1: the pulse amplitude for a level sum v, and 3.5: the slope it gives at a rate. */
static int32_t slope_at(int32_t v, int32_t sr)
{
    int32_t amp = v > 0 ? asr5(clarus_mul32w(clarus_synth_lin(v), 591)) : 0;
    return clarus_synth_qdiv(clarus_mul32w(3, amp), 4 * sr);
}

int main(void)
{
    /* ---- 0.5: Q ----------------------------------------------------------------------------- */
    CHECK_EQ(clarus_synth_q(12345, 1000), 376);
    CHECK_EQ(clarus_synth_q(12345, -1000), -377);
    CHECK_EQ(clarus_synth_q(20000, 65535), 39999);
    CHECK_EQ(clarus_synth_q(20000, 65536), 40000);
    CHECK_EQ(clarus_synth_q(20000, -65535), -40000);
    CHECK_EQ(clarus_synth_q(30000, 1048575), 959985);          /* the exact floor would be 959999 */
    CHECK_EQ(clarus_synth_q(-31000, 5000000), -4730165);       /* exact floor -4730225            */
    CHECK_EQ(clarus_synth_q(123, -300000000), -1126188);       /* exact floor -1126099            */
    /* below 2^16 the result is the exact floor, for either sign */
    for (int32_t x = -65535; x <= 65535; x += 257) {
        int64_t exact = (int64_t)20011 * x;
        int32_t fl = (int32_t)(exact >= 0 ? exact / 32768 : -((-exact + 32767) / 32768));
        CHECK_EQ(clarus_synth_q(20011, x), fl);
    }
    CHECK_EQ(clarus_synth_q(0, INT32_MIN), 0);
    CHECK_EQ(clarus_synth_q(1, INT32_MIN), -65536);            /* shortened by fifteen bits */

    /* ---- 0.5: QDIV -------------------------------------------------------------------------- */
    CHECK_EQ(clarus_synth_qdiv(1, 3), 10923);
    CHECK_EQ(clarus_synth_qdiv(2, 3), 21845);
    CHECK_EQ(clarus_synth_qdiv(5, 7), 23406);
    CHECK_EQ(clarus_synth_qdiv(17, 58), 9604);
    CHECK_EQ(clarus_synth_qdiv(57, 58), 32203);
    CHECK_EQ(clarus_synth_qdiv(3, 1000), 98);
    CHECK_EQ(clarus_synth_qdiv(40000, 44100), 29722);
    CHECK_EQ(clarus_synth_qdiv(44099, 44100), 32767);
    CHECK_EQ(clarus_synth_qdiv(44100, 44100), 32767);
    CHECK_EQ(clarus_synth_qdiv(50000, 44100), 32767);
    CHECK_EQ(clarus_synth_qdiv(-1, 3), -10923);
    CHECK_EQ(clarus_synth_qdiv(1, -3), -10923);
    CHECK_EQ(clarus_synth_qdiv(-1, -3), 10923);
    CHECK_EQ(clarus_synth_qdiv(0, 3), 0);
    CHECK_EQ(clarus_synth_qdiv(5, 0), 32767);                  /* a nought denominator saturates,   */
    CHECK_EQ(clarus_synth_qdiv(-5, 0), -32767);                /* with the sign of the numerator    */
    CHECK_EQ(clarus_synth_qdiv(-50000, 44100), -32767);        /* one or more is -32767, never -32768 */
    CHECK_EQ(clarus_synth_qdiv(INT32_MIN, 1), -32767);
    CHECK_EQ(clarus_synth_qdiv(1, INT32_MIN), 0);
    /* Beyond what 02 defines (a numerator of 2^16 or more, below the denominator): the same
       formula, saturating; synth/synth_int.h. */
    CHECK_EQ(clarus_synth_qdiv(70000, 140000), 16384);
    CHECK_EQ(clarus_synth_qdiv((1 << 30) - 1, 1 << 30), 32767);
    CHECK_EQ(clarus_synth_qdiv(1 - (1 << 30), 1 << 30), -32767);

    /* ---- 0.5: LIN --------------------------------------------------------------------------- */
    for (int32_t d = -300; d <= 0; d++)
        CHECK_EQ(clarus_synth_lin(d), 0);                      /* nought or less is silence, not unity */
    CHECK_EQ(clarus_synth_lin(INT32_MIN), 0);
    for (int32_t d = 163; d <= 500; d++)
        CHECK_EQ(clarus_synth_lin(d), 134217728);              /* saturated from 163 dB, 2^27 */
    CHECK_EQ(clarus_synth_lin(INT32_MAX), 134217728);
    CHECK(clarus_synth_lin(162) < 134217728);
    CHECK_EQ(clarus_synth_lin(60), 989);                       /* t = 199: POW2_20[19] * 2^10 / 2^15 */
    CHECK_EQ(clarus_synth_lin(40), 97);                        /* t = 132: POW2_20[12] * 2^7 / 2^15  */
    CHECK_EQ(clarus_synth_lin(1), 1);                          /* t = 3: POW2_20[3] * 2 / 2^15       */
    for (int32_t d = 1; d < 163; d++)
        CHECK(clarus_synth_lin(d) <= clarus_synth_lin(d + 1));

    /* ---- 3.9: the noise generator from a state of 8 ------------------------------------------- */
    {
        static const int32_t first[6] = { 9159, 3706, 19345, -28740, 10219, -25522 };
        uint32_t state = 8;
        for (int i = 0; i < 6; i++)
            CHECK_EQ(clarus_synth_noise(&state), first[i]);
    }

    /* ---- 3.3: period arithmetic --------------------------------------------------------------- */
    {
        clarus_synth_period p = clarus_synth_period_at(11025, 1000, 50, 0);
        CHECK_EQ(p.T, 110250); CHECK_EQ(p.P, 111); CHECK_EQ(p.Lo, 55); CHECK_EQ(p.Lc, 56); CHECK_EQ(p.phase, 750);
        p = clarus_synth_period_at(11025, 1000, 50, p.phase);
        CHECK_EQ(p.P, 110); CHECK_EQ(p.Lo, 54); CHECK_EQ(p.Lc, 56); CHECK_EQ(p.phase, 500);
        p = clarus_synth_period_at(11025, 1044, 56, 397);
        CHECK_EQ(p.T, 105603); CHECK_EQ(p.P, 106); CHECK_EQ(p.Lo, 59); CHECK_EQ(p.Lc, 47); CHECK_EQ(p.phase, 794);
        p = clarus_synth_period_at(11025, 733, 100, 0);
        CHECK_EQ(p.P, 151); CHECK_EQ(p.Lo, 150); CHECK_EQ(p.Lc, 1);
        p = clarus_synth_period_at(8000, 1325, 56, 123);
        CHECK_EQ(p.T, 60377); CHECK_EQ(p.P, 61); CHECK_EQ(p.Lo, 34); CHECK_EQ(p.Lc, 27); CHECK_EQ(p.phase, 746);

        /* The phase stays in 0..999 and the average period is exact to a thousandth of a sample:
           after k periods the whole samples emitted exceed k exact periods by the phase. */
        int32_t phase = 0;
        int64_t emitted = 0;
        long strayed = 0;
        for (int k = 1; k <= 2000; k++) {
            p = clarus_synth_period_at(11025, 1044, 56, phase);
            emitted += p.P;
            phase = p.phase;
            if (phase < 0 || phase > 999 || 1000 * emitted - (int64_t)k * p.T != phase)
                strayed++;
        }
        CHECK_EQ(strayed, 0);

        /* OQ = 0 gives no open phase at any phase (3.4 step 2). */
        for (int32_t ph = 0; ph <= 999; ph++)
            CHECK_EQ(clarus_synth_period_at(11025, 1000, 0, ph).Lo, 0);
    }

    /* ---- 3.5: the pulse slope ------------------------------------------------------------------ */
    CHECK_EQ(slope_at(59, 11025), 32767);
    CHECK_EQ(slope_at(58, 11025), 31945);
    CHECK_EQ(slope_at(56, 8000), 32767);
    CHECK_EQ(slope_at(55, 8000), 31089);
    CHECK_EQ(slope_at(60, 11025), 32767);                   /* the worked example's AV = 60 */
    CHECK_EQ(slope_at(0, 11025), 0);
    CHECK_EQ(slope_at(-7, 8000), 0);

    /* ---- 4.2: RES ------------------------------------------------------------------------------ */
    {
        clarus_synth_abc k = clarus_synth_res(32000, 30000);
        CHECK_EQ(k.A, 1357); CHECK_EQ(k.B, 29296); CHECK_EQ(k.C, -31252);
        k = clarus_synth_res(32000, -30000);
        CHECK_EQ(k.A, 30654); CHECK_EQ(k.B, -29298); CHECK_EQ(k.C, -31252);
        k = clarus_synth_res(20000, 0);
        CHECK_EQ(k.A, 11244); CHECK_EQ(k.B, 0); CHECK_EQ(k.C, -12208);
    }

    /* ---- 5.2, 5.3: where the gains leave nought, stop growing, and wrap ------------------------- */
    CHECK_EQ(clarus_synth_q(4, clarus_synth_lin(78)), 0);
    CHECK(clarus_synth_q(4, clarus_synth_lin(79)) > 0);
    CHECK_EQ(clarus_synth_q(-4, clarus_synth_lin(1)), -1);
    CHECK_EQ(clarus_synth_q(-4, clarus_synth_lin(0)), 0);
    CHECK_EQ(clarus_synth_q(4, clarus_synth_lin(163)), 16384);
    CHECK_EQ(clarus_synth_q(-4, clarus_synth_lin(163)), -16384);
    CHECK_EQ(clarus_synth_q(-4, clarus_synth_lin(130)), -375);    /* the worked example's g_AB */
    CHECK(clarus_synth_q(12800, clarus_synth_lin(98)) <= 32767);
    CHECK(clarus_synth_q(12800, clarus_synth_lin(99)) > 32767);

    /* ---- domain invariants ---------------------------------------------------------------------- */
    {
        /* A of RES lies between 1 and 32,641 for every clamped frequency and bandwidth. */
        int32_t lo = INT32_MAX, hi = INT32_MIN;
        for (int ri = 0; ri < CLARUS_SYNTH_RATES; ri++)
            for (int b = 0; b < CLARUS_SYNTH_DECAY_N; b++)
                for (int f = 0; f < CLARUS_SYNTH_COS_N; f++) {
                    int32_t A = clarus_synth_res(clarus_synth_decay(ri, b + 10), clarus_synth_cos(ri, f + 10)).A;
                    if (A < lo) lo = A;
                    if (A > hi) hi = A;
                }
        CHECK_EQ(lo, 1);
        CHECK_EQ(hi, 32641);

        /* No period has a negative closed phase: the diplophonic lead never exceeds Lc, and the
           open phase never exceeds the period. A grid of pitches, open quotients and phases. */
        static const int32_t rates[2] = { 8000, 11025 };
        long bad = 0;
        for (int ri = 0; ri < 2; ri++)
            for (int32_t f0 = 14; f0 <= 10010; f0 += (f0 < 200 ? 1 : 13))
                for (int32_t oq = 0; oq <= 100; oq++)
                    for (int32_t ph = 0; ph <= 999; ph += 111) {
                        clarus_synth_period p = clarus_synth_period_at(rates[ri], f0, oq, ph);
                        int32_t shift = (int32_t)((int64_t)100 * rates[ri] * (100 - oq) / ((int64_t)1000 * f0));
                        if (p.P < 1 || p.Lo < 0 || p.Lc < 0 || shift > p.Lc)
                            bad++;
                    }
        CHECK_EQ(bad, 0);
    }

    CHECK_EQ(clarus_synth_rate_index(8000), 0);
    CHECK_EQ(clarus_synth_rate_index(11025), 1);
    CHECK_EQ(clarus_synth_rate_index(22050), -1);

    return clarus_test_end();
}
