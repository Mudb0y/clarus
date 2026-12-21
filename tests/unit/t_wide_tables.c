/*
 * The wideband synthesiser's generated tables (tools/gen/gen_wide.c, resample/wide_tab.h) against
 * the same tables computed as resample/wide.c used to compute them when a synthesiser was created:
 * the code below is that code, unchanged but for writing into a local structure. Every entry must
 * be the same, so moving the tables to build time changed nothing the synthesiser does.
 */
#include <stdbool.h>
#include <stdint.h>

#include "resample/wide_tab.h"
#include "test.h"

#define WIDE_PI 3.14159265358979323846

enum {
    WIDE_SR         = 22050,
    WIDE_DECAY_MIN  = CLARUS_WIDE_DECAY_MIN,
    WIDE_DECAY_MAX  = CLARUS_WIDE_DECAY_MAX,
    WIDE_DECAY_N    = CLARUS_WIDE_DECAY_N,
    WIDE_COS_MIN    = CLARUS_WIDE_COS_MIN,
    WIDE_COS_MAX    = CLARUS_WIDE_COS_MAX,
    WIDE_COS_N      = CLARUS_WIDE_COS_N,
    WIDE_TILT_MAX   = CLARUS_WIDE_TILT_MAX
};

typedef struct wide_biquad {
    int32_t b0, b1, b2, a1, a2;
    int32_t x1, x2, y1, y2;
} wide_biquad;

struct former {
    int16_t     pow2_20[20];
    int16_t     decay[WIDE_DECAY_N];
    int16_t     cos_t[WIDE_COS_N];
    int16_t     tilt_k[WIDE_TILT_MAX + 1][3];
    int16_t     flutter_sine[51];
    int16_t     flutter_rate[3];
    wide_biquad lp_h[2], lp_f[2];
};

/* ---- resample/wide.c as it was ---------------------------------------------------------------- */

static double wdfloor(double x)
{
    int64_t i = (int64_t)x;
    double d = (double)i;
    return d > x ? d - 1.0 : d;
}

static int32_t wdnearest(double x) { return (int32_t)wdfloor(x + 0.5); }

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


static double tilt_D(double p1, double p2, double f)
{
    double phi = 2.0 * WIDE_PI * f / (double)WIDE_SR;
    double re = 1.0 - p1 * wdcos(phi) - p2 * wdcos(2.0 * phi);
    double im = p1 * wdsin(phi) + p2 * wdsin(2.0 * phi);
    return wdsqrt(re * re + im * im);
}

static void tilt_design_22k(double w, int16_t abc[3])
{
    double r = wdexp(-WIDE_PI * w / (double)WIDE_SR);
    double theta = 2.0 * WIDE_PI * (3.0 * w / 8.0) / (double)WIDE_SR;
    double p1 = 2.0 * r * wdcos(theta);
    double p2 = -r * r;
    double d300 = tilt_D(p1, p2, 300.0);
    int32_t a = (int32_t)wdfloor(d300 * 32768.0);
    int bs = p1 >= 1.0 ? 1 : 0;
    int32_t b = (int32_t)wdfloor(p1 * 32768.0 / (bs ? 2.0 : 1.0));
    int32_t c = (int32_t)wdfloor(p2 * 32768.0);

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

static void build_tables(struct former *w)
{
    static const double fl_hz[3] = { 12.7, 7.1, 4.7 };

    for (int i = 0; i < 20; i++)
        w->pow2_20[i] = (int16_t)wdnearest(16384.0 * wdexp((double)i / 20.0 * 0.69314718055994530942));
    for (int bw = WIDE_DECAY_MIN; bw <= WIDE_DECAY_MAX; bw++)
        w->decay[bw - WIDE_DECAY_MIN] = (int16_t)wdnearest(32768.0 * wdexp(-WIDE_PI * (double)bw / (double)WIDE_SR));
    for (int f = WIDE_COS_MIN; f <= WIDE_COS_MAX; f++)
        w->cos_t[f - WIDE_COS_MIN] = (int16_t)wdnearest(32768.0 * wdcos(2.0 * WIDE_PI * (double)f / (double)WIDE_SR));
    for (int i = 0; i < 50; i++)
        w->flutter_sine[i] = (int16_t)wdfloor(6.5536 * wdsin(WIDE_PI * (double)i / 100.0));
    w->flutter_sine[50] = 0;
    for (int i = 0; i < 3; i++)
        w->flutter_rate[i] = (int16_t)wdnearest(2.0 * WIDE_PI * fl_hz[i] * 32768.0 / 1000.0);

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
        tilt_design_22k(best, w->tilt_k[tl]);
    }

    /* Two cascaded 2nd-order Butterworth sections at fc = 8,000 Hz, fs = 22,050 Hz, unity DC gain. */
    double K = wdtan(WIDE_PI * 8000.0 / (double)WIDE_SR);
    double K2 = K * K;
    static const double alpha[2] = { 0.7653668647301796, 1.8477590650225735 };
    for (int s = 0; s < 2; s++) {
        double norm = 1.0 / (1.0 + alpha[s] * K + K2);
        int32_t b0 = wdnearest(K2 * norm * 32768.0);
        int32_t a1 = wdnearest(2.0 * (K2 - 1.0) * norm * 32768.0);
        int32_t a2 = wdnearest((1.0 - alpha[s] * K + K2) * norm * 32768.0);
        int32_t b1 = 2 * b0;
        int32_t b2 = (32768 + a1 + a2) - b0 - b1;      /* adjust b2 by <= 1 LSB for exact unity DC gain */

        w->lp_h[s] = (wide_biquad){ .b0 = b0, .b1 = b1, .b2 = b2, .a1 = a1, .a2 = a2 };
        w->lp_f[s] = (wide_biquad){ .b0 = b0, .b1 = b1, .b2 = b2, .a1 = a1, .a2 = a2 };
    }
}

/* ---- the comparison ----------------------------------------------------------------------------- */

static void same16(const char *what, const int16_t *got, const int16_t *want, int n)
{
    for (int i = 0; i < n; i++) {
        clarus_test_checks++;
        if (got[i] != want[i]) {
            clarus_test_failures++;
            fprintf(stderr, "%s[%d]: generated %d, computed %d\n", what, i, got[i], want[i]);
        }
    }
}

int main(void)
{
    static struct former w;

    build_tables(&w);
    same16("pow2_20", clarus_wide_pow2_20, w.pow2_20, 20);
    for (int i = 0; i < WIDE_DECAY_N; i++)
        CHECK_EQ(clarus_wide_decay(WIDE_DECAY_MIN + i), w.decay[i]);
    for (int i = 0; i < WIDE_COS_N; i++)
        CHECK_EQ(clarus_wide_cos(WIDE_COS_MIN + i), w.cos_t[i]);
    for (int tl = 1; tl <= WIDE_TILT_MAX; tl++)
        same16("tilt", clarus_wide_tilt[tl], w.tilt_k[tl], 3);
    same16("flutter_sine", clarus_wide_flutter_sine, w.flutter_sine, 51);
    same16("flutter_rate", clarus_wide_flutter_rate, w.flutter_rate, 3);
    for (int s = 0; s < 2; s++) {
        CHECK_EQ(clarus_wide_lowpass[s][0], w.lp_h[s].b0);
        CHECK_EQ(clarus_wide_lowpass[s][1], w.lp_h[s].b1);
        CHECK_EQ(clarus_wide_lowpass[s][2], w.lp_h[s].b2);
        CHECK_EQ(clarus_wide_lowpass[s][3], w.lp_h[s].a1);
        CHECK_EQ(clarus_wide_lowpass[s][4], w.lp_h[s].a2);
    }
    return clarus_test_end();
}
