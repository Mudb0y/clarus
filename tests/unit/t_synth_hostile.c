/*
 * Hostile input below the seam (docs/DESIGN.md): frames holding arbitrary 32-bit values,
 * arbitrary settings, and calls in any order through the synthesiser. No frame and no order of
 * calls may make it fault, hang, or answer outside the contract of synth/synth.h; and after
 * each fuzz sequence the standard pulse example produces its exact expected samples.
 *
 * Under UndefinedBehaviorSanitizer (Zig's Debug and ReleaseSafe builds, or -Dsanitize=undefined)
 * this also checks that nothing in the synthesiser overflows a signed integer regardless of
 * input. The PRNG sequence is seeded deterministically.
 */
#include <stdlib.h>

#include "synth/synth.h"
#include "test.h"

static uint64_t rng_state;

static uint64_t rnd64(void)                     /* splitmix64 */
{
    uint64_t z = (rng_state += UINT64_C(0x9E3779B97F4A7C15));

    z = (z ^ (z >> 30)) * UINT64_C(0xBF58476D1CE4E5B9);
    z = (z ^ (z >> 27)) * UINT64_C(0x94D049BB133111EB);
    return z ^ (z >> 31);
}

static int32_t between(int64_t lo, int64_t hi)
{
    return (int32_t)(lo + (int64_t)(rnd64() % (uint64_t)(hi - lo + 1)));
}

static int32_t anything(void)
{
    static const int32_t odd[] = {
        INT32_MIN, INT32_MIN + 1, -100001, -100000, -32769, -32768, -101, -1, 0, 1, 9, 10, 19, 20, 35, 36, 100, 101,
        4000, 4001, 5000, 5001, 10000, 10001, 32767, 32768, 65535, 65536, 100000, 100001, INT32_MAX - 1, INT32_MAX
    };

    switch (rnd64() % 4) {
    case 0:  return odd[rnd64() % CLARUS_COUNT(odd)];
    case 1:  return between(-150, 150);
    case 2:  return between(-6000, 12000);
    default: return (int32_t)(uint32_t)rnd64();
    }
}

enum { MAXN = INT32_MAX / 100000 + 1 };         /* the longest frame there is */

int main(void)
{
    static const int32_t first[10] = { 0, 385, 750, 1092, 1414, 1714, 1992, 2248, 2483, 2696 };
    int32_t *out = malloc((size_t)MAXN * sizeof *out);
    long frames = 0, refused = 0, samples = 0;

    CHECK(out != NULL);
    if (out == NULL)
        return clarus_test_end();

    for (int round = 0; round < 24; round++) {
        clarus_synth *s = NULL;
        clarus_synth_cfg cfg = { 11025, 5, 8, 0, 0, 0, 0, 0, 100 };
        bool configured = false, open = false;
        int rc;

        rng_state = UINT64_C(0x5EED) + (uint64_t)round;
        rc = clarus_synth_create(&s);
        SKIP_IF_NOSYS(rc, "synth/synth.c");
        CHECK_EQ(rc, 0);
        if (s == NULL)
            break;

        for (int step = 0; step < 400; step++) {
            switch (rnd64() % 16) {
            case 0: {                                           /* configure, with anything */
                clarus_synth_cfg c;
                c.SR = rnd64() % 3 == 0 ? anything() : (rnd64() % 2 ? 11025 : 8000);
                c.NF = rnd64() % 4 == 0 ? anything() : between(1, 8);
                c.RS = rnd64() % 4 == 0 ? anything() : between(-32768, 32767);
                c.GV = anything(); c.GH = anything(); c.GF = anything(); c.G0 = anything();
                if (rnd64() % 2) { c.GV %= 100001; c.GH %= 100001; c.GF %= 100001; c.G0 %= 100001; }
                c.OS = rnd64() % 4 == 0 ? anything() : 0;
                c.time_scale = rnd64() % 3 == 0 ? anything() : rnd64() % 3 == 0 ? between(0, 400) : 100;
                rc = clarus_synth_configure(s, &c);
                CHECK_EQ(rc, clarus_synth_cfg_check(&c));
                CHECK(rc == 0 || rc == CLARUS_E_ARG);
                if (rc == 0) {
                    cfg = c;
                    configured = true;
                    open = false;                               /* configure closes */
                }
                break;
            }
            case 1:
                rc = clarus_synth_open(s);
                CHECK_EQ(rc, configured && !open ? 0 : CLARUS_E_STATE);
                if (rc == 0)
                    open = true;
                break;
            case 2:
                rc = clarus_synth_close(s);
                CHECK_EQ(rc, open ? 0 : CLARUS_E_STATE);
                open = false;
                break;
            case 3:
                clarus_synth_set_volume(s, anything());
                break;
            default: {                                          /* a frame of anything */
                int32_t f[CLARUS_FRAME_N];
                int64_t product;
                int pos = -1;

                for (int p = 0; p < CLARUS_FRAME_N; p++)
                    f[p] = anything();
                if (rnd64() % 8 != 0)
                    f[CLARUS_P_UI] = between(-3, 45);
                product = (int64_t)(f[CLARUS_P_UI] < 0 ? 0 : f[CLARUS_P_UI]) * cfg.time_scale * cfg.SR;
                rc = clarus_synth_frame(s, f, out, (size_t)MAXN);
                CHECK_EQ(clarus_synth_is_open(s), open);
                if (!open) {
                    CHECK_EQ(rc, CLARUS_E_STATE);
                } else if (product > INT32_MAX) {
                    CHECK_EQ(rc, CLARUS_E_ARG);
                    refused++;
                } else {
                    CHECK_EQ(rc, clarus_synth_frame_len(&cfg, f[CLARUS_P_UI]));
                    frames++;
                    samples += rc > 0 ? rc : 0;
                }
                /* the check and the player's refusal agree with the bounds of the header */
                if (configured && clarus_synth_frame_check(&cfg, f, 0, &pos) != 0)
                    CHECK(pos >= 0 && pos < CLARUS_FRAME_N);
                break;
            }
            }
        }

        /* Speak the canonical pulse utterance afterward to confirm healthy state. */
        {
            clarus_synth_cfg c = { 11025, 5, 8, 0, 0, 0, 0, 1, 100 };
            int32_t f[CLARUS_FRAME_N] = { 0 };
            int ok = 1;

            f[CLARUS_P_UI] = 5; f[CLARUS_P_F0] = 1000; f[CLARUS_P_AV] = 60; f[CLARUS_P_OQ] = 50;
            CHECK_EQ(clarus_synth_configure(s, &c), 0);
            clarus_synth_set_volume(s, 100);
            CHECK_EQ(clarus_synth_open(s), 0);
            CHECK_EQ(clarus_synth_frame(s, f, out, (size_t)MAXN), 55);
            for (int i = 0; i < 10; i++)
                ok &= out[i] == first[i];
            CHECK(ok);
            CHECK_EQ(out[54], -10140);
            CHECK_EQ(clarus_synth_close(s), 0);
        }
        clarus_synth_destroy(s);
    }
    /* The storm did reach the synthesiser: most frames were played, and some were long. */
    CHECK(frames > 1000);
    CHECK(samples > 100000);
    CHECK(refused > 0);

    free(out);
    return clarus_test_end();
}
