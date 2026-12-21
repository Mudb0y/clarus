/*
 * gen_wide -- writes the wideband synthesiser's 22,050 Hz tables as one C source file on standard
 * output (declared in resample/wide_tab.h):
 *
 *   clarus_wide_pow2_20        round(2^14 * 2^(i/20)), i = 0..19
 *   clarus_wide_decay          round(2^15 * exp(-pi * bw / 22050)), bw = 10..8000
 *   clarus_wide_cos            round(2^15 * cos(2 pi f / 22050)), f = 10..10000
 *   clarus_wide_tilt           the tilt filter's rows (A, B, C) for tl = 1..35, the design found by
 *                              bisection on the filter's 300/3000 Hz response; row 0 unused
 *   clarus_wide_flutter_sine   floor(6.5536 * sin(pi i / 100)), i = 0..49; [50] = 0
 *   clarus_wide_flutter_rate   round(2 pi f 2^15 / 1000), f = 12.7, 7.1, 4.7
 *   clarus_wide_lowpass        the two 8 kHz Butterworth sections (b0, b1, b2, a1, a2), unity DC gain
 *
 * These were computed when a wideband synthesiser was created. They depend on nothing but
 * constants, so they are computed here once instead, with the same double-precision series (no
 * libm) and the same operations in the same order, and give the same integers; a build of the
 * engine then needs no floating point for them. Every rounded entry is checked to lie clear of a
 * rounding boundary, and anchor values are checked before printing. tests/unit/t_wide_tables.c
 * checks the compiled tables.
 *
 * C library only.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "ramp.h"

/* resample/wide_tab.h holds the same values; the compiled file's definitions are checked against
   its declarations. */
#define WIDE_PI 3.14159265358979323846

enum {
    WIDE_SR        = 22050,
    WIDE_DECAY_MIN = 10,
    WIDE_DECAY_MAX = 8000,
    WIDE_DECAY_N   = WIDE_DECAY_MAX - WIDE_DECAY_MIN + 1,
    WIDE_COS_MIN   = 10,
    WIDE_COS_MAX   = 10000,
    WIDE_COS_N     = WIDE_COS_MAX - WIDE_COS_MIN + 1,
    WIDE_TILT_MAX  = 35
};

static int failures;

/* ---- the double-precision series, as resample/wide.c had them ---------------------------------- */

static double wdfloor(double x)
{
    int64_t i = (int64_t)x;
    double d = (double)i;
    return d > x ? d - 1.0 : d;
}

static double wdsin(double x)
{
    double y = x - 2.0 * WIDE_PI * wdfloor(x / (2.0 * WIDE_PI) + 0.5);
    if (y > 0.5 * WIDE_PI)
        y = WIDE_PI - y;
    else if (y < -0.5 * WIDE_PI)
        y = -WIDE_PI - y;
    double y2 = y * y, term = y, sum = y;
    for (int k = 1; k <= 12; k++) {
        term = term * (-y2) / (double)((2 * k) * (2 * k + 1));
        sum = sum + term;
    }
    return sum;
}

static double wdcos(double x) { return wdsin(0.5 * WIDE_PI - x); }

static double wdexp(double x)
{
    double s = x * 0.125, term = 1.0, sum = 1.0;
    for (int k = 1; k <= 24; k++) {
        term = term * s / (double)k;
        sum = sum + term;
    }
    sum = sum * sum;
    sum = sum * sum;
    sum = sum * sum;
    return sum;
}

static double wdsqrt(double s)
{
    if (s <= 0.0)
        return 0.0;
    double g = s > 1.0 ? s : 1.0;
    for (int k = 0; k < 64; k++)
        g = 0.5 * (g + s / g);
    return g;
}

static double wdln(double x)
{
    int k = 0;
    while (x > 1.41421356237309504880) { x *= 0.5; k++; }
    while (x < 0.70710678118654752440) { x *= 2.0; k--; }
    double u = (x - 1.0) / (x + 1.0), u2 = u * u, p = u, sum = u;
    for (int i = 1; i <= 20; i++) {
        p *= u2;
        sum += p / (double)(2 * i + 1);
    }
    return 2.0 * sum + (double)k * 0.69314718055994530942;
}

static double wdlog10(double x) { return wdln(x) / 2.30258509299404568402; }

static double wdtan(double x) { return wdsin(x) / wdcos(x); }

static inline int32_t asr(int32_t x, int n)
{
    return x >= 0 ? x >> n : ~((~x) >> n);
}

/* ---- rounding, checked ------------------------------------------------------------------------- */

/* x lies within 1e-9 of where its rounding changes: a host whose doubles differ in the last place
   could round it the other way. */
static void clear_of(const char *what, int i, double x, double boundary)
{
    double f = x - wdfloor(x);
    double d = f - boundary;

    if (x == 0.0)           /* exact: sin 0, nothing to round */
        return;

    if (d < 0)
        d = -d;
    if (d < 1e-9 || (boundary == 0.0 && 1.0 - f < 1e-9)) {
        fprintf(stderr, "gen_wide: %s[%d] = %.12f lies on a rounding boundary\n", what, i, x);
        failures++;
    }
}

static int32_t nearest(const char *what, int i, double x)
{
    clear_of(what, i, x, 0.5);
    return (int32_t)wdfloor(x + 0.5);
}

static int32_t floored(const char *what, int i, double x)
{
    clear_of(what, i, x, 0.0);
    return (int32_t)wdfloor(x);
}

static void expect(const char *what, long got, long want)
{
    if (got != want) {
        fprintf(stderr, "gen_wide: %s is %ld, expected %ld\n", what, got, want);
        failures++;
    }
}

/* ---- the tilt filter --------------------------------------------------------------------------- */

static double tilt_D(double p1, double p2, double f)
{
    double phi = 2.0 * WIDE_PI * f / (double)WIDE_SR;
    double re = 1.0 - p1 * wdcos(phi) - p2 * wdcos(2.0 * phi);
    double im = p1 * wdsin(phi) + p2 * wdsin(2.0 * phi);
    return wdsqrt(re * re + im * im);
}

static void tilt_design_22k(int tl, double w, int16_t abc[3])
{
    double r = wdexp(-WIDE_PI * w / (double)WIDE_SR);
    double theta = 2.0 * WIDE_PI * (3.0 * w / 8.0) / (double)WIDE_SR;
    double p1 = 2.0 * r * wdcos(theta);
    double p2 = -r * r;
    double d300 = tilt_D(p1, p2, 300.0);
    int32_t a = floored("tilt a", tl, d300 * 32768.0);
    int bs = p1 >= 1.0 ? 1 : 0;
    int32_t b = floored("tilt b", tl, p1 * 32768.0 / (bs ? 2.0 : 1.0));
    int32_t c = floored("tilt c", tl, p2 * 32768.0);

    abc[0] = (int16_t)(a >> 2);
    abc[1] = (int16_t)(2 * ((b << bs) >> 2));
    abc[2] = (int16_t)(4 * asr(c, 2));
}

static double tilt_T_22k(double w)
{
    double r = wdexp(-WIDE_PI * w / (double)WIDE_SR);
    double theta = 2.0 * WIDE_PI * (3.0 * w / 8.0) / (double)WIDE_SR;
    double p1 = 2.0 * r * wdcos(theta);
    double p2 = -r * r;
    return 20.0 * wdlog10(tilt_D(p1, p2, 300.0) / tilt_D(p1, p2, 3000.0));
}

/* ---- printing ---------------------------------------------------------------------------------- */

static void list16(const int16_t *a, int n)
{
    for (int i = 0; i < n; i++) {
        if (i % 12 == 0)
            printf("    ");
        printf("%d%s", a[i], i == n - 1 ? "\n" : (i % 12 == 11 ? ",\n" : ", "));
    }
}

int main(void)
{
    static const double fl_hz[3] = { 12.7, 7.1, 4.7 };
    static const double alpha[2] = { 0.7653668647301796, 1.8477590650225735 };
    static int16_t pow2_20[20], decay[WIDE_DECAY_N], cos_t[WIDE_COS_N];
    static int16_t tilt[WIDE_TILT_MAX + 1][3], flutter_sine[51], flutter_rate[3];
    static int32_t lowpass[2][5];

    for (int i = 0; i < 20; i++)
        pow2_20[i] = (int16_t)nearest("pow2_20", i,
                                      16384.0 * wdexp((double)i / 20.0 * 0.69314718055994530942));
    for (int bw = WIDE_DECAY_MIN; bw <= WIDE_DECAY_MAX; bw++)
        decay[bw - WIDE_DECAY_MIN] = (int16_t)nearest("decay", bw,
                                                      32768.0 * wdexp(-WIDE_PI * (double)bw / (double)WIDE_SR));
    for (int f = WIDE_COS_MIN; f <= WIDE_COS_MAX; f++) {
        int32_t x = nearest("cos", f, 32768.0 * wdcos(2.0 * WIDE_PI * (double)f / (double)WIDE_SR));
        if (f < 20)
            expect("first cosine entries", x, 32768);
        cos_t[f - WIDE_COS_MIN] = x == 32768 ? INT16_MIN : (int16_t)x;
    }
    for (int i = 0; i < 50; i++)
        flutter_sine[i] = (int16_t)floored("flutter_sine", i, 6.5536 * wdsin(WIDE_PI * (double)i / 100.0));
    flutter_sine[50] = 0;
    for (int i = 0; i < 3; i++)
        flutter_rate[i] = (int16_t)nearest("flutter_rate", i, 2.0 * WIDE_PI * fl_hz[i] * 32768.0 / 1000.0);

    for (int tl = 1; tl <= WIDE_TILT_MAX; tl++) {
        double lo = 300.0, hi = 14000.0, best = 3000.0;
        for (int step = 0; step < 40; step++) {
            double mid = 0.5 * (lo + hi);
            double e = tilt_T_22k(mid) + (double)tl;
            best = mid;
            if (e > -0.01 && e < 0.01)
                break;
            if (e > 0.0)
                hi = mid;
            else
                lo = mid;
        }
        tilt_design_22k(tl, best, tilt[tl]);
    }

    /* Two cascaded 2nd-order Butterworth sections at fc = 8,000 Hz, fs = 22,050 Hz, unity DC gain. */
    {
        double K = wdtan(WIDE_PI * 8000.0 / (double)WIDE_SR);
        double K2 = K * K;
        for (int s = 0; s < 2; s++) {
            double norm = 1.0 / (1.0 + alpha[s] * K + K2);
            int32_t b0 = nearest("lowpass b0", s, K2 * norm * 32768.0);
            int32_t a1 = nearest("lowpass a1", s, 2.0 * (K2 - 1.0) * norm * 32768.0);
            int32_t a2 = nearest("lowpass a2", s, (1.0 - alpha[s] * K + K2) * norm * 32768.0);
            int32_t b1 = 2 * b0;
            int32_t b2 = (32768 + a1 + a2) - b0 - b1;  /* adjust b2 by <= 1 LSB for exact unity DC gain */

            lowpass[s][0] = b0;
            lowpass[s][1] = b1;
            lowpass[s][2] = b2;
            lowpass[s][3] = a1;
            lowpass[s][4] = a2;
        }
    }

    /* Anchors: the tables' defining points, which any correct evaluation gives. */
    expect("pow2_20[0]", pow2_20[0], 16384);
    expect("pow2_20[10]", pow2_20[10], 23170);        /* 2^14 sqrt 2 */
    expect("cos at 5512.5 Hz rounds from 0", cos_t[5512 - WIDE_COS_MIN] >= 0
           && cos_t[5513 - WIDE_COS_MIN] <= 0, 1);
    expect("flutter_sine[0]", flutter_sine[0], 0);
    expect("flutter_sine[49]", flutter_sine[49], 6);
    expect("unity DC gain, section 0",
           lowpass[0][0] + lowpass[0][1] + lowpass[0][2] - lowpass[0][3] - lowpass[0][4], 32768);
    expect("unity DC gain, section 1",
           lowpass[1][0] + lowpass[1][1] + lowpass[1][2] - lowpass[1][3] - lowpass[1][4], 32768);
    if (failures)
        return EXIT_FAILURE;

    puts("/* generated by tools/gen/gen_wide.c; do not edit */");
    puts("#include \"resample/wide_tab.h\"");
    puts("");
    printf("const int16_t clarus_wide_pow2_20[20] = {\n");
    list16(pow2_20, 20);
    puts("};\n");
    print_ramps("clarus_decay_22k", decay, WIDE_DECAY_N, 32);
    print_ramps("clarus_cos_22k", cos_t + (20 - WIDE_COS_MIN), WIDE_COS_MAX - 20 + 1, 32);
    printf("const int16_t clarus_wide_tilt[%d][3] = {\n", WIDE_TILT_MAX + 1);
    for (int tl = 0; tl <= WIDE_TILT_MAX; tl++)
        printf("    { %d, %d, %d }%s\n", tilt[tl][0], tilt[tl][1], tilt[tl][2],
               tl == WIDE_TILT_MAX ? "" : ",");
    puts("};\n");
    puts("const int16_t clarus_wide_flutter_sine[51] = {");
    list16(flutter_sine, 51);
    puts("};\n");
    puts("const int16_t clarus_wide_flutter_rate[3] = {");
    list16(flutter_rate, 3);
    puts("};\n");
    puts("const int32_t clarus_wide_lowpass[2][5] = {");
    for (int s = 0; s < 2; s++)
        printf("    { %d, %d, %d, %d, %d }%s\n", lowpass[s][0], lowpass[s][1], lowpass[s][2],
               lowpass[s][3], lowpass[s][4], s == 1 ? "" : ",");
    puts("};");
    return ferror(stdout) ? EXIT_FAILURE : EXIT_SUCCESS;
}
