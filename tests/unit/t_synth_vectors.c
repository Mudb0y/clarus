/*
 * Synthesiser conformance tests: frame lengths (including 1 ms period), the glottal pulse and
 * bypass noise worked examples, volume scaling, noise modulation, keep-alive timers at 11,025
 * and 8,000 Hz (and 1 ms frames), configure/open/close lifecycle state, and error handling for
 * out-of-order calls and invalid parameters (synth/synth.h).
 *
 * Exercises synth/synth.h only; skips (status 77) while synth/synth.c is a stub, after running
 * the parameter checks that require no synthesiser state.
 */
#include "synth/synth.h"
#include "test.h"

enum { MAXN = 40000 };
static int32_t out[MAXN];

static clarus_synth_cfg settings(int32_t sr, int32_t nf, int32_t os)
{
    clarus_synth_cfg c = { sr, nf, 8, 0, 0, 0, 0, os, 100 };   /* RS = 8, every gain 0 dB */
    return c;
}

/* Plays `count` copies of one frame, appending to out[at..); returns the new fill, or -1. */
static int play(clarus_synth *s, const int32_t par[CLARUS_FRAME_N], int count, int at)
{
    for (int i = 0; i < count; i++) {
        int n = clarus_synth_frame(s, par, out + at, (size_t)(MAXN - at));
        if (n < 0)
            return -1;
        at += n;
    }
    return at;
}

static void expect_samples(const char *what, const int32_t *got, const int32_t *want, int n)
{
    for (int i = 0; i < n; i++) {
        clarus_test_checks++;
        if (got[i] != want[i]) {
            clarus_test_failures++;
            fprintf(stderr, "%s: sample %d is %d, expected %d\n", what, i, got[i], want[i]);
        }
    }
}

static int all_zero(const int32_t *p, int n)
{
    for (int i = 0; i < n; i++)
        if (p[i] != 0)
            return 0;
    return 1;
}

/* A fresh synthesiser, configured, at volume 100, open. */
static clarus_synth *ready(int32_t sr, int32_t nf, int32_t os)
{
    clarus_synth *s = NULL;
    clarus_synth_cfg c = settings(sr, nf, os);

    if (clarus_synth_create(&s) != 0 || s == NULL)
        return NULL;
    CHECK_EQ(clarus_synth_configure(s, &c), 0);
    clarus_synth_set_volume(s, 100);
    CHECK_EQ(clarus_synth_open(s), 0);
    return s;
}

int main(void)
{
    clarus_synth *s = NULL;
    int rc, n;

    /* ---- 2.1: samples per frame. Needs no synthesiser. ------------------------------------- */
    {
        static const int ui[] = { 1, 2, 3, 4, 5, 10, 20 };
        static const int at8k[] = { 8, 16, 24, 32, 40, 80, 160 };
        static const int at11k[] = { 11, 22, 33, 44, 55, 110, 220 };
        clarus_synth_cfg c8 = settings(8000, 4, 0), c11 = settings(11025, 5, 0);
        for (int i = 0; i < (int)CLARUS_COUNT(ui); i++) {
            CHECK_EQ(clarus_synth_frame_len(&c8, ui[i]), at8k[i]);
            CHECK_EQ(clarus_synth_frame_len(&c11, ui[i]), at11k[i]);
        }
        CHECK_EQ(clarus_synth_frame_len(&c11, 0), 0);
        CHECK_EQ(clarus_synth_frame_len(&c11, -3), 0);
        c11.time_scale = 200;
        CHECK_EQ(clarus_synth_frame_len(&c11, 5), 110);
        c11.time_scale = 37;
        CHECK_EQ(clarus_synth_frame_len(&c11, 5), 20);         /* trunc(5 * 37 * 11025 / 100000) */
    }

    rc = clarus_synth_create(&s);
    SKIP_IF_NOSYS(rc, "synth/synth.c");
    CHECK_EQ(rc, 0);
    if (s == NULL)
        return clarus_test_end();

    /* ---- the life cycle and calls out of order (1.1; synth/synth.h) ------------------------ */
    {
        clarus_synth_cfg c = settings(11025, 5, 0), bad;
        int32_t silent[CLARUS_FRAME_N] = { 0 };
        silent[CLARUS_P_UI] = 5;

        CHECK(!clarus_synth_is_open(s));
        CHECK_EQ(clarus_synth_open(s), CLARUS_E_STATE);                       /* not configured yet */
        CHECK_EQ(clarus_synth_frame(s, silent, out, MAXN), CLARUS_E_STATE);   /* not open           */
        CHECK_EQ(clarus_synth_close(s), CLARUS_E_STATE);

        /* Nothing where something is wanted: refused, never followed. */
        CHECK_EQ(clarus_synth_create(NULL), CLARUS_E_ARG);
        CHECK_EQ(clarus_synth_cfg_check(NULL), CLARUS_E_ARG);
        CHECK_EQ(clarus_synth_configure(NULL, &c), CLARUS_E_ARG);
        CHECK_EQ(clarus_synth_configure(s, NULL), CLARUS_E_ARG);
        CHECK_EQ(clarus_synth_open(NULL), CLARUS_E_STATE);
        CHECK_EQ(clarus_synth_close(NULL), CLARUS_E_STATE);
        CHECK(!clarus_synth_is_open(NULL));
        CHECK_EQ(clarus_synth_frame(NULL, silent, out, MAXN), CLARUS_E_ARG);
        CHECK_EQ(clarus_synth_frame(s, NULL, out, MAXN), CLARUS_E_ARG);
        CHECK_EQ(clarus_synth_frame_check(NULL, silent, 0, NULL), CLARUS_E_ARG);
        CHECK_EQ(clarus_synth_frame_check(&c, NULL, 0, NULL), CLARUS_E_ARG);
        clarus_synth_set_volume(NULL, 100);

        bad = c; bad.SR = 22050;  CHECK_EQ(clarus_synth_cfg_check(&bad), CLARUS_E_ARG);
        bad = c; bad.SR = 0;      CHECK_EQ(clarus_synth_configure(s, &bad), CLARUS_E_ARG);
        bad = c; bad.NF = 0;      CHECK_EQ(clarus_synth_cfg_check(&bad), CLARUS_E_ARG);
        bad = c; bad.NF = 9;      CHECK_EQ(clarus_synth_cfg_check(&bad), CLARUS_E_ARG);
        bad = c; bad.RS = 32768;  CHECK_EQ(clarus_synth_cfg_check(&bad), CLARUS_E_ARG);
        bad = c; bad.time_scale = -1; CHECK_EQ(clarus_synth_cfg_check(&bad), CLARUS_E_ARG);
        bad = c; bad.time_scale = 100001; CHECK_EQ(clarus_synth_cfg_check(&bad), CLARUS_E_ARG);
        bad = c; bad.GV = 100001; CHECK_EQ(clarus_synth_cfg_check(&bad), CLARUS_E_ARG);
        bad = c; bad.G0 = -100001; CHECK_EQ(clarus_synth_cfg_check(&bad), CLARUS_E_ARG);
        bad = c; bad.GH = 100000; bad.GF = -100000; CHECK_EQ(clarus_synth_cfg_check(&bad), 0);
        bad = c; bad.OS = 12345;  CHECK_EQ(clarus_synth_cfg_check(&bad), 0);
        bad = c; bad.NF = 1; bad.RS = -32768; CHECK_EQ(clarus_synth_cfg_check(&bad), 0);
        CHECK_EQ(clarus_synth_open(s), CLARUS_E_STATE);           /* a refused configure configures nothing */

        CHECK_EQ(clarus_synth_configure(s, &c), 0);
        CHECK_EQ(clarus_synth_open(s), 0);
        CHECK(clarus_synth_is_open(s));
        CHECK_EQ(clarus_synth_open(s), CLARUS_E_STATE);           /* open while open: refused, still open */
        CHECK(clarus_synth_is_open(s));

        /* The volume was never set: the frame has its samples, and they are zeros. */
        n = clarus_synth_frame(s, silent, out, MAXN);
        CHECK_EQ(n, 55);
        CHECK(all_zero(out, 55));
        CHECK_EQ(clarus_synth_frame(s, silent, out, 54), CLARUS_E_LIMIT);
        silent[CLARUS_P_UI] = 0;
        CHECK_EQ(clarus_synth_frame(s, silent, out, MAXN), 0); /* a frame of no samples is a frame */

        CHECK_EQ(clarus_synth_configure(s, &c), 0);            /* configure closes an open synthesiser */
        CHECK(!clarus_synth_is_open(s));
        CHECK_EQ(clarus_synth_open(s), 0);
        CHECK_EQ(clarus_synth_close(s), 0);
        CHECK(!clarus_synth_is_open(s));
        CHECK_EQ(clarus_synth_close(s), CLARUS_E_STATE);
    }
    clarus_synth_destroy(s);
    clarus_synth_destroy(NULL);

    /* ---- 3.5: the glottal pulse, alone (OS = 1) --------------------------------------------- */
    {
        static const int32_t first[10] = { 0, 385, 750, 1092, 1414, 1714, 1992, 2248, 2483, 2696 };
        static const int32_t second[3] = { 0, 392, 763 };
        int32_t f[CLARUS_FRAME_N] = { 0 };
        f[CLARUS_P_UI] = 5; f[CLARUS_P_F0] = 1000; f[CLARUS_P_AV] = 60; f[CLARUS_P_OQ] = 50;

        s = ready(11025, 5, 1);
        CHECK(s != NULL);
        if (s != NULL) {
            CHECK_EQ(play(s, f, 3, 0), 165);
            expect_samples("pulse", out, first, 10);
            CHECK_EQ(out[54], -10140);                      /* the instant of closure          */
            CHECK(all_zero(out + 55, 56));                  /* Lo = 55, Lc = 56                */
            expect_samples("second pulse", out + 111, second, 3);
            clarus_synth_destroy(s);
        }
    }

    /* ---- 5.3, 3.9, 3.10, 5.4, 6.3: the noise generator through the bypass -------------------- */
    {
        static const int32_t plain[8]  = { -105, -43, -222, 328, -117, 292, 25, -284 };
        static const int32_t half[8]   = { -52, -21, -111, 164, -58, 146, 12, -142 };  /* vol. 50 */
        static const int32_t minus[8]  = { 157, 64, 333, -492, 175, -438, -37, 426 }; /* -150    */
        static const int32_t closed[8] = { -53, -22, -111, 164, -59, 146, 12, -142 };  /* 3.10    */
        int32_t f[CLARUS_FRAME_N] = { 0 }, three[165];
        clarus_synth_cfg c = settings(11025, 5, 0);
        f[CLARUS_P_UI] = 5; f[CLARUS_P_AF] = 70; f[CLARUS_P_AB] = 60;

        /* The worked example: level sum 130, g_AB = -375 (-128 while LIN saturated from 121 dB;
           it saturates from 163 dB now), nothing else is alive. */
        s = ready(11025, 5, 0);
        CHECK(s != NULL);
        if (s == NULL)
            return clarus_test_end();
        CHECK_EQ(play(s, f, 3, 0), 165);
        expect_samples("bypass", out, plain, 8);
        memcpy(three, out, sizeof three);

        /* close and open do not touch the generators: a third frame after a re-open is the third
           frame of the uninterrupted run. */
        CHECK_EQ(clarus_synth_close(s), 0);
        CHECK_EQ(clarus_synth_configure(s, &c), 0);            /* configure restarts both generators */
        CHECK_EQ(clarus_synth_open(s), 0);
        CHECK_EQ(play(s, f, 2, 0), 110);
        CHECK_EQ(clarus_synth_close(s), 0);
        CHECK_EQ(clarus_synth_open(s), 0);
        CHECK_EQ(play(s, f, 1, 110), 165);
        expect_samples("re-open", out, three, 165);

        /* ... and after a configure, with or without a close before it, the run starts again. */
        CHECK_EQ(clarus_synth_configure(s, &c), 0);
        CHECK_EQ(clarus_synth_open(s), 0);
        CHECK_EQ(play(s, f, 1, 0), 55);
        expect_samples("re-configure", out, three, 55);

        /* The volume is applied to each delivered sample, rounding toward zero. */
        CHECK_EQ(clarus_synth_configure(s, &c), 0);
        CHECK_EQ(clarus_synth_open(s), 0);
        clarus_synth_set_volume(s, 50);
        CHECK_EQ(play(s, f, 1, 0), 55);
        expect_samples("volume 50", out, half, 8);
        CHECK_EQ(clarus_synth_configure(s, &c), 0);
        CHECK_EQ(clarus_synth_open(s), 0);
        clarus_synth_set_volume(s, -150);
        CHECK_EQ(play(s, f, 1, 0), 55);
        expect_samples("volume -150", out, minus, 8);

        /* At volume 0 the samples are zeros, and the state runs on underneath them. */
        CHECK_EQ(clarus_synth_configure(s, &c), 0);
        CHECK_EQ(clarus_synth_open(s), 0);
        clarus_synth_set_volume(s, 0);
        CHECK_EQ(play(s, f, 1, 0), 55);
        CHECK(all_zero(out, 55));
        clarus_synth_set_volume(s, 100);
        CHECK_EQ(play(s, f, 1, 55), 110);
        expect_samples("after volume 0", out + 55, three + 55, 55);

        /* AV non-zero with no pitch and no aspiration: the stretch is tagged closed and every
           noise value is halved before the multiplication. */
        CHECK_EQ(clarus_synth_configure(s, &c), 0);
        CHECK_EQ(clarus_synth_open(s), 0);
        f[CLARUS_P_AV] = 60;
        CHECK_EQ(play(s, f, 1, 0), 55);
        expect_samples("closed-phase noise", out, closed, 8);
        f[CLARUS_P_AV] = 0;

        /* A call that fails changes no state. */
        CHECK_EQ(clarus_synth_configure(s, &c), 0);
        CHECK_EQ(clarus_synth_open(s), 0);
        CHECK_EQ(clarus_synth_frame(s, f, out, 10), CLARUS_E_LIMIT);
        CHECK_EQ(play(s, f, 1, 0), 55);
        expect_samples("after a refused frame", out, three, 55);

        /* Two synthesisers do not influence each other. */
        {
            clarus_synth *t = ready(11025, 5, 0);
            int32_t other[55];
            CHECK(t != NULL);
            if (t != NULL) {
                CHECK_EQ(clarus_synth_configure(s, &c), 0);
                CHECK_EQ(clarus_synth_open(s), 0);
                CHECK_EQ(clarus_synth_frame(s, f, out, MAXN), 55);
                CHECK_EQ(clarus_synth_frame(t, f, other, 55), 55);
                CHECK_EQ(clarus_synth_frame(s, f, out + 55, MAXN - 55), 55);
                expect_samples("two synthesisers, first", out, three, 110);
                expect_samples("two synthesisers, second", other, three, 55);
                clarus_synth_destroy(t);
            }
        }
        clarus_synth_destroy(s);
    }

    /* ---- 2.4: the cascade rings for twenty milliseconds of blocks, then stops dead ----------- */
    {
        static const struct { int32_t sr; int voiced_n, ring_n; } k[2] = { { 11025, 550, 275 }, { 8000, 400, 160 } };
        int32_t v[CLARUS_FRAME_N] = { 0 }, q[CLARUS_FRAME_N];
        v[CLARUS_P_UI] = 5; v[CLARUS_P_F0] = 1000; v[CLARUS_P_AV] = 60; v[CLARUS_P_OQ] = 50;
        v[CLARUS_P_F1] = 500; v[CLARUS_P_B1] = 60;
        memcpy(q, v, sizeof q);
        q[CLARUS_P_AV] = 0;                                    /* the same frame, silent */

        for (int i = 0; i < 2; i++) {
            s = ready(k[i].sr, 1, 0);
            CHECK(s != NULL);
            if (s == NULL)
                continue;
            n = play(s, v, 10, 0);
            CHECK_EQ(n, k[i].voiced_n);
            n = play(s, q, 20, n);
            CHECK_EQ(n, 3 * k[i].voiced_n);
            int stop = k[i].voiced_n + k[i].ring_n;
            CHECK(!all_zero(out + stop - 20, 20));          /* still ringing in its last frame */
            CHECK(all_zero(out + stop, n - stop));          /* and then exactly nought         */
            clarus_synth_destroy(s);
        }

        /* The timers count blocks, not time: with one-millisecond frames a block at 11,025 Hz is
           11 samples, counts as 0 ms, and the cascade never stops; at 8,000 Hz it is 8 samples,
           counts as 1 ms, and the cascade stops after twenty frames. */
        v[CLARUS_P_UI] = 1; q[CLARUS_P_UI] = 1;
        s = ready(11025, 1, 0);
        CHECK(s != NULL);
        if (s != NULL) {
            n = play(s, v, 50, 0);
            CHECK_EQ(n, 550);
            n = play(s, q, 3000, n);
            CHECK_EQ(n, 33550);
            CHECK(out[n - 1] != 0);
            CHECK(!all_zero(out + n - 11, 11));
            clarus_synth_destroy(s);
        }
        s = ready(8000, 1, 0);
        CHECK(s != NULL);
        if (s != NULL) {
            n = play(s, v, 50, 0);
            CHECK_EQ(n, 400);
            n = play(s, q, 3000, n);
            CHECK_EQ(n, 24400);
            CHECK(!all_zero(out + 400, 160));
            CHECK(all_zero(out + 560, n - 560));
            clarus_synth_destroy(s);
        }
    }

    /* ---- outside the domain: never a failure, never a fault (synth/synth.h) ------------------ */
    {
        clarus_synth_cfg c = settings(11025, 8, 0);
        int32_t f[CLARUS_FRAME_N], g[CLARUS_FRAME_N] = { 0 };
        int pos = -1;

        g[CLARUS_P_UI] = 5; g[CLARUS_P_F0] = 1000; g[CLARUS_P_AV] = 60; g[CLARUS_P_OQ] = 50;
        CHECK_EQ(clarus_synth_frame_check(&c, g, 0, &pos), 0);
        g[CLARUS_P_F1] = INT32_MAX; g[CLARUS_P_B1] = INT32_MIN; g[CLARUS_P_ATV] = -77; g[CLARUS_P_TL] = 5000;
        CHECK_EQ(clarus_synth_frame_check(&c, g, 0, &pos), 0);     /* clamped or ignored: in the domain */
        g[CLARUS_P_OQ] = 101;
        CHECK_EQ(clarus_synth_frame_check(&c, g, 0, &pos), CLARUS_E_ARG);
        CHECK_EQ(pos, CLARUS_P_OQ);
        g[CLARUS_P_OQ] = 50; g[CLARUS_P_F0] = 19;
        CHECK_EQ(clarus_synth_frame_check(&c, g, 0, &pos), CLARUS_E_ARG);
        CHECK_EQ(pos, CLARUS_P_F0);
        g[CLARUS_P_F0] = 1000; g[CLARUS_P_FL] = 1;
        CHECK_EQ(clarus_synth_frame_check(&c, g, 821217, &pos), 0);
        CHECK_EQ(clarus_synth_frame_check(&c, g, 821218, &pos), CLARUS_E_ARG);
        CHECK_EQ(pos, CLARUS_P_FL);

        s = ready(11025, 8, 0);
        CHECK(s != NULL);
        if (s != NULL) {
            static const int32_t wild[] = { INT32_MIN, -100001, -1, 0, 1, 19, 101, 32768, 100001, INT32_MAX };
            for (int w = 0; w < (int)CLARUS_COUNT(wild); w++) {
                for (int p = 1; p < CLARUS_FRAME_N; p++)
                    f[p] = wild[(w + p) % (int)CLARUS_COUNT(wild)];
                f[CLARUS_P_UI] = 5;
                CHECK_EQ(clarus_synth_frame(s, f, out, MAXN), 55);
            }
            f[CLARUS_P_UI] = -4;
            CHECK_EQ(clarus_synth_frame(s, f, out, MAXN), 0);
            f[CLARUS_P_UI] = INT32_MAX;                            /* the sample count does not fit */
            CHECK_EQ(clarus_synth_frame(s, f, out, MAXN), CLARUS_E_ARG);
            clarus_synth_destroy(s);
        }
    }

    return clarus_test_end();
}
