/*
 * Synthesiser generated lookup tables (tools/gen/gen_synth.c) verified against reference anchor
 * values, structural invariants, and whole-table hashes.
 *
 * Checking whole-table hashes catches host libm rounding differences during `zig build test`, while
 * anchor checks catch subtle single-count deviations in tables such as POW2_20.
 */
#include "synth/synth_int.h"
#include "test.h"

/* FNV-1a, 64 bits, over the values as little-endian sixteen-bit numbers. */
static uint64_t hash16(const int16_t *v, size_t n)
{
    uint64_t h = UINT64_C(0xcbf29ce484222325);

    for (size_t i = 0; i < n; i++) {
        uint16_t u = (uint16_t)v[i];
        h = (h ^ (u & 0xff)) * UINT64_C(0x100000001b3);
        h = (h ^ (u >> 8)) * UINT64_C(0x100000001b3);
    }
    return h;
}

static void check_hash(const char *what, const int16_t *v, size_t n, uint64_t want)
{
    uint64_t got = hash16(v, n);

    clarus_test_checks++;
    if (got != want) {
        clarus_test_failures++;
        fprintf(stderr, "%s: the table's hash is 0x%016llx, recorded 0x%016llx\n", what,
                (unsigned long long)got, (unsigned long long)want);
    }
}

static void check_row(int rate, int tl, int32_t A, int32_t B, int32_t C)
{
    CHECK_EQ(clarus_synth_tilt[rate][tl][0], A);
    CHECK_EQ(clarus_synth_tilt[rate][tl][1], B);
    CHECK_EQ(clarus_synth_tilt[rate][tl][2], C);
}

int main(void)
{
    enum { R8K = 0, R11K = 1 };
    static int16_t decay[CLARUS_SYNTH_RATES][CLARUS_SYNTH_DECAY_N];
    static int16_t cosine[CLARUS_SYNTH_RATES][CLARUS_SYNTH_COS_N];

    /* Exercise every runtime lookup against the original whole-table hashes. */
    for (int r = 0; r < CLARUS_SYNTH_RATES; r++) {
        for (int i = 0; i < CLARUS_SYNTH_DECAY_N; i++)
            decay[r][i] = clarus_synth_decay(r, i + 10);
        for (int i = 0; i < CLARUS_SYNTH_COS_N; i++)
            cosine[r][i] = clarus_synth_cos(r, i + 10);
    }

    /* ---- POW2_20 -------------------------------------------------------------------------------- */
    CHECK_EQ(clarus_synth_pow2_20[0], 16384);
    CHECK_EQ(clarus_synth_pow2_20[10], 23170);
    CHECK_EQ(clarus_synth_pow2_20[12], 24834);                 /* the delicate one: 24833.5002 */
    CHECK_EQ(clarus_synth_pow2_20[19], 31652);
    for (int i = 1; i < CLARUS_SYNTH_POW2_N; i++)
        CHECK(clarus_synth_pow2_20[i] > clarus_synth_pow2_20[i - 1]);

    /* ---- DECAY ---------------------------------------------------------------------------------- */
    CHECK_EQ(decay[R8K][10 - 10], 32640);
    CHECK_EQ(decay[R8K][716 - 10], 24737);        /* 24736.50003 */
    CHECK_EQ(decay[R8K][4000 - 10], 6812);
    CHECK_EQ(decay[R11K][10 - 10], 32675);
    CHECK_EQ(decay[R11K][2554 - 10], 15827);      /* 15826.5000005 */
    CHECK_EQ(decay[R11K][4000 - 10], 10482);
    for (int r = 0; r < CLARUS_SYNTH_RATES; r++) {
        long out_of_order = 0;
        for (int i = 1; i < CLARUS_SYNTH_DECAY_N; i++)
            if (decay[r][i] > decay[r][i - 1] || decay[r][i] <= 0)
                out_of_order++;
        CHECK_EQ(out_of_order, 0);                          /* positive, decreasing with bandwidth */
    }

    /* ---- COS ------------------------------------------------------------------------------------ */
    CHECK_EQ(cosine[R8K][10 - 10], 32767);
    CHECK_EQ(cosine[R8K][1434 - 10], 14091);         /* 14091.49977 */
    CHECK_EQ(cosine[R8K][2000 - 10], 0);
    CHECK_EQ(cosine[R8K][4000 - 10], -32768);
    CHECK_EQ(cosine[R8K][5000 - 10], -23170);
    CHECK_EQ(cosine[R11K][10 - 10], 32767);
    CHECK_EQ(cosine[R11K][540 - 10], 31229);         /* 31228.50009 */
    CHECK_EQ(cosine[R11K][2000 - 10], 13689);
    CHECK_EQ(cosine[R11K][5000 - 10], -31380);
    /* -32768 for entries 3993 to 4007 Hz at 8,000 Hz, and -32767 at 3992 and 4008; the loop below
       confirms -32767 and -32768 produce identical shifted resonator products anyway. */
    for (int f = 3993; f <= 4007; f++)
        CHECK_EQ(cosine[R8K][f - 10], -32768);
    CHECK_EQ(cosine[R8K][3992 - 10], -32767);
    CHECK_EQ(cosine[R8K][4008 - 10], -32767);
    /* ... and that no sample can show it: floor(r * c / 2^15) is -r for either value. */
    {
        long differ = 0;
        for (int i = 0; i < CLARUS_SYNTH_DECAY_N; i++) {
            int32_t r = decay[R8K][i];
            int32_t a = -(r * 32767), b = -(r * 32768);
            int32_t fa = a >= 0 ? a >> 15 : ~((~a) >> 15), fb = b >= 0 ? b >> 15 : ~((~b) >> 15);
            if (fa != fb || fa != -r)
                differ++;
        }
        CHECK_EQ(differ, 0);
    }

    /* ---- effective rows of the tilt filter ------------------------------------------------------ */
    check_row(R8K, 1, 7750, 1342, -952);
    check_row(R8K, 33, 535, 27720, -23792);
    check_row(R8K, 34, 535, 27720, -23792);                 /* at 8,000 Hz the tilt levels off at 33 dB */
    check_row(R8K, 35, 535, 27720, -23792);
    check_row(R11K, 1, 7259, 2560, -1400);
    check_row(R11K, 35, 295, 29050, -25956);
    /* TL = 32 differs from 33 at 8,000 Hz; 33, 34, and 35 all differ at 11,025 Hz. */
    CHECK(memcmp(clarus_synth_tilt[R8K][32], clarus_synth_tilt[R8K][33], sizeof clarus_synth_tilt[0][0]) != 0);
    CHECK(memcmp(clarus_synth_tilt[R11K][33], clarus_synth_tilt[R11K][34], sizeof clarus_synth_tilt[0][0]) != 0);
    CHECK(memcmp(clarus_synth_tilt[R11K][34], clarus_synth_tilt[R11K][35], sizeof clarus_synth_tilt[0][0]) != 0);
    CHECK(memcmp(clarus_synth_tilt[R11K][33], clarus_synth_tilt[R11K][35], sizeof clarus_synth_tilt[0][0]) != 0);
    /* Every row is in the resonator's form: B even, C a multiple of four and negative, A positive
       and falling as the tilt grows (the gain at 300 Hz is held, so the input weight shrinks). */
    for (int r = 0; r < CLARUS_SYNTH_RATES; r++)
        for (int tl = 1; tl <= CLARUS_SYNTH_TILT_MAX; tl++) {
            CHECK(clarus_synth_tilt[r][tl][0] > 0);
            CHECK_EQ(clarus_synth_tilt[r][tl][1] & 1, 0);
            CHECK_EQ(clarus_synth_tilt[r][tl][2] & 3, 0);
            CHECK(clarus_synth_tilt[r][tl][2] < 0);
            if (tl > 1)
                CHECK(clarus_synth_tilt[r][tl][0] <= clarus_synth_tilt[r][tl - 1][0]);
        }

    /* ---- flutter -------------------------------------------------------------------------------- */
    CHECK_EQ(clarus_synth_flutter_sine[4], 0);
    CHECK_EQ(clarus_synth_flutter_sine[5], 1);
    CHECK_EQ(clarus_synth_flutter_sine[37], 6);
    CHECK_EQ(clarus_synth_flutter_sine[49], 6);
    CHECK_EQ(clarus_synth_flutter_sine[50], 0);                /* nought, not the peak */
    CHECK_EQ(clarus_synth_flutter_rate[0], 2615);
    CHECK_EQ(clarus_synth_flutter_rate[1], 1462);
    CHECK_EQ(clarus_synth_flutter_rate[2], 968);

    /* ---- every table whole ---------------------------------------------------------------------- */
    check_hash("POW2_20", clarus_synth_pow2_20, CLARUS_SYNTH_POW2_N, UINT64_C(0xf5bd344a53b5f6f6));
    check_hash("DECAY_8K", decay[R8K], CLARUS_SYNTH_DECAY_N, UINT64_C(0x79cc4cb501acaa15));
    check_hash("DECAY_11K", decay[R11K], CLARUS_SYNTH_DECAY_N, UINT64_C(0x097e1d3a0039869c));
    check_hash("COS_8K", cosine[R8K], CLARUS_SYNTH_COS_N, UINT64_C(0x43acbe5c50602f81));
    check_hash("COS_11K", cosine[R11K], CLARUS_SYNTH_COS_N, UINT64_C(0x1824579160a59689));
    {
        static const uint64_t recorded[CLARUS_SYNTH_RATES] = {
            UINT64_C(0x71dc704bec6f60fa), UINT64_C(0x7eec7c757990c38d)
        };
        static const char *const name[CLARUS_SYNTH_RATES] = {
            "the tilt rows at 8,000 Hz", "the tilt rows at 11,025 Hz"
        };
        for (int r = 0; r < CLARUS_SYNTH_RATES; r++) {
            int16_t flat[3 * CLARUS_SYNTH_TILT_MAX];
            for (int tl = 1; tl <= CLARUS_SYNTH_TILT_MAX; tl++)
                for (int k = 0; k < 3; k++)
                    flat[3 * (tl - 1) + k] = clarus_synth_tilt[r][tl][k];
            check_hash(name[r], flat, CLARUS_COUNT(flat), recorded[r]);
        }
    }
    check_hash("FLUTTER_SINE", clarus_synth_flutter_sine, CLARUS_SYNTH_FLUTTER_N, UINT64_C(0x995fdf445c519208));
    check_hash("FLUTTER_RATE", clarus_synth_flutter_rate, 3, UINT64_C(0x653c28d1315d58a0));

    return clarus_test_end();
}
