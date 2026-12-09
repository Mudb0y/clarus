/*
 * The rate converter held to its sample-count, delay, and invariance contracts (resample/resample.h):
 * how many samples come out and when, the tail of an utterance, the delay, unity gain on a
 * constant, clipping, and independence from input chunk boundaries.
 *
 * Skips (status 77) while resample/resample.c is a stub, after running the count checks that
 * need no converter instance.
 */
#include <stdlib.h>

#include "resample/resample.h"
#include "test.h"

enum { NIN = 3000 };

static int32_t in[NIN];
static int16_t a[NIN * 5 + 2048], b[NIN * 5 + 2048];

/* Pushes in[0..n) in pieces of `piece` samples, then flushes; returns the total written or -1. */
static int convert(clarus_resample *r, int n, int piece, int16_t *out, int cap)
{
    int got = 0;
    for (int at = 0; at < n; at += piece) {
        int m = n - at < piece ? n - at : piece;
        int w = clarus_resample_push(r, in + at, (size_t)m, NULL, out + got, (size_t)(cap - got));
        if (w < 0)
            return -1;
        got += w;
        if (got != (int)clarus_resample_map(r, at + m))        /* item 5, at every push boundary */
            return -2;
    }
    int w = clarus_resample_flush(r, out + got, (size_t)(cap - got));
    return w < 0 ? -1 : got + w;
}

int main(void)
{
    static const int32_t rates[] = { 11026, 12000, 16000, 22050, 32000, 44100, 48000 };
    clarus_resample *r = NULL;
    int rc;

    /* ---- output sample counts across target sample rates ----------------------------------- */
    CHECK_EQ(clarus_resample_count(28468 + CLARUS_RESAMPLE_TAPS, 22050), 57320);
    CHECK_EQ(clarus_resample_count(28468 + CLARUS_RESAMPLE_TAPS, 16000), 41593);
    CHECK_EQ(clarus_resample_count(28468 + CLARUS_RESAMPLE_TAPS, 48000), 124779);
    CHECK_EQ(clarus_resample_count(12694 + CLARUS_RESAMPLE_TAPS, 16000), 18701);
    CHECK_EQ(clarus_resample_count(12694 + CLARUS_RESAMPLE_TAPS, 22050), 25772);
    CHECK_EQ(clarus_resample_count(12694 + CLARUS_RESAMPLE_TAPS, 32000), 37402);
    CHECK_EQ(clarus_resample_count(12694 + CLARUS_RESAMPLE_TAPS, 44100), 51544);
    CHECK_EQ(clarus_resample_count(12694 + CLARUS_RESAMPLE_TAPS, 48000), 56103);
    CHECK_EQ(clarus_resample_count(0, 48000), 0);
    CHECK_EQ(clarus_resample_count(1, 11026), 2);              /* a part of a sample is a sample */
    CHECK_EQ(clarus_resample_count(11025, 11026), 11026);

    /* ---- mark sample scaling arithmetic ----------------------------------------------------- */
    CHECK_EQ(clarus_resample_count(3927, 22050), 2 * 3927);    /* 2n and 4n at the multiples         */
    CHECK_EQ(clarus_resample_count(3927, 44100), 4 * 3927);
    CHECK_EQ(clarus_resample_count(441, 16000), 640);          /* 16000 / 11025 is 640 / 441         */
    CHECK_EQ(clarus_resample_count(442, 16000), 642);          /* ... and the ceiling matters        */
    /* With the wideband voice a mark is counted in the 22,050 Hz stream: n2 itself at 22,050 Hz,
       ceil(n2 * R / 22050) elsewhere. */
    CHECK_EQ(clarus_resample_count_wide(7855, 22050), 7855);
    CHECK_EQ(clarus_resample_count_wide(441, 16000), 320);
    CHECK_EQ(clarus_resample_count_wide(442, 16000), 321);
    CHECK_EQ(clarus_resample_count_wide(441, 48000), 960);
    /* The wideband tail below 22,050 Hz, 2 * ceil(96 * 22050 / R): 266 at 16,000 as printed. */
    CHECK_EQ(2 * ((96 * 22050 + 16000 - 1) / 16000), 266);

    rc = clarus_resample_create(&r, 22050, false);
    SKIP_IF_NOSYS(rc, "resample/resample.c");
    CHECK_EQ(rc, 0);
    clarus_resample_destroy(r);
    clarus_resample_destroy(NULL);
    r = NULL;
    CHECK_EQ(clarus_resample_create(&r, 11025, false), CLARUS_E_ARG);    /* the native rates are not converted */
    CHECK_EQ(clarus_resample_create(&r, 8000, false), CLARUS_E_ARG);
    CHECK_EQ(clarus_resample_create(&r, 48001, false), CLARUS_E_ARG);

    for (int k = 0; k < (int)CLARUS_COUNT(rates); k++) {
        int32_t R = rates[k];
        int cap = (int)CLARUS_COUNT(a), na, nb;

        /* A deterministic noise-like input, within sixteen bits. */
        uint32_t x = 8;
        for (int i = 0; i < NIN; i++) {
            x = x * 1664525u + 1013904223u;
            in[i] = (int32_t)(int16_t)(x >> 8) / 2;
        }

        CHECK_EQ(clarus_resample_create(&r, R, false), 0);
        if (r == NULL)
            continue;
        CHECK(clarus_resample_bound(r, 55) >= (size_t)clarus_resample_count(55, R));
        CHECK(clarus_resample_flush_bound(r) >= (size_t)clarus_resample_count(CLARUS_RESAMPLE_TAPS, R));
        CHECK_EQ(clarus_resample_push(r, in, 55, NULL, a, 1), CLARUS_E_LIMIT);    /* nothing consumed */
        CHECK_EQ(clarus_resample_push(r, in, 55, in, a, (size_t)cap), CLARUS_E_ARG);  /* no wideband here */

        /* Items 5 and 6: counts at every push boundary, and the utterance's total. */
        na = convert(r, NIN, 55, a, cap);
        CHECK_EQ(na, (int)clarus_resample_count(NIN + CLARUS_RESAMPLE_TAPS, R));

        /* Item 4: the same input cut otherwise gives the same output; the flush cleared the state,
           so a second utterance on the same converter is the first again. */
        nb = convert(r, NIN, 1, b, cap);
        CHECK_EQ(nb, na);
        CHECK(na > 0 && nb == na && memcmp(a, b, (size_t)na * sizeof a[0]) == 0);
        nb = convert(r, NIN, 997, b, cap);
        CHECK(na > 0 && nb == na && memcmp(a, b, (size_t)na * sizeof a[0]) == 0);

        /* reset forgets a part-spoken utterance and writes nothing. */
        CHECK(clarus_resample_push(r, in, 500, NULL, b, (size_t)cap) > 0);
        clarus_resample_reset(r);
        nb = convert(r, NIN, 200, b, cap);
        CHECK(na > 0 && nb == na && memcmp(a, b, (size_t)na * sizeof a[0]) == 0);

        /* Item 3: a constant comes out at the same level, exactly, once the kernel is full ... */
        for (int i = 0; i < NIN; i++)
            in[i] = 12345;
        na = convert(r, NIN, 55, a, cap);
        {
            int from = (int)clarus_resample_count(CLARUS_RESAMPLE_TAPS, R) + 1;
            int to = (int)clarus_resample_count(NIN, R);
            int wrong = 0;
            for (int i = from; i < to; i++)
                wrong += a[i] != 12345;
            CHECK_EQ(wrong, 0);
            CHECK_EQ(a[na - 1], 0);                         /* ... and the tail runs down to nought */
        }

        /* Items 1 and 2: 32-bit input, and the output clips where the native rates would wrap. */
        for (int i = 0; i < NIN; i++)
            in[i] = i < NIN / 2 ? 100000 : -100000;
        na = convert(r, NIN, 55, a, cap);
        CHECK_EQ(a[clarus_resample_count(NIN / 2 - 300, R)], 32767);
        CHECK_EQ(a[clarus_resample_count(NIN - 300, R)], -32768);

        /* Item 4: an impulse at input sample k comes out centred CLARUS_RESAMPLE_DELAY input samples
           later. */
        memset(in, 0, sizeof in);
        in[1000] = 20000;
        na = convert(r, NIN, 55, a, cap);
        {
            int peak = 0;
            for (int i = 1; i < na; i++)
                if (abs(a[i]) > abs(a[peak]))
                    peak = i;
            int64_t centre = ((int64_t)(1000 + CLARUS_RESAMPLE_DELAY) * R) / CLARUS_RESAMPLE_IN_RATE;
            CHECK(peak >= centre - 1 && peak <= centre + 2);
        }
        clarus_resample_destroy(r);
        r = NULL;
    }
    return clarus_test_end();
}
