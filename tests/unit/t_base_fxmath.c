/*
 * base/fxmath.h against the C library's long double functions (a test only: the library itself
 * never uses <math.h>), within the errors the header promises.
 */
#include <math.h>

#include "base/fxmath.h"
#include "test.h"

#define ONE_L 4294967296.0L

static long double q(clarus_q v) { return (long double)v / ONE_L; }
static clarus_q of(long double v) { return (clarus_q)llroundl(v * ONE_L); }

/* got within ulps units of 2^-32 of want, or within want's relative rel, whichever is wider */
static void within_rel(const char *what, long double x, clarus_q got, long double want, long double ulps,
                       long double rel)
{
    long double tol = fmaxl(ulps / ONE_L, fabsl(want) * rel);

    clarus_test_checks++;
    if (!(fabsl(q(got) - want) <= tol)) {
        clarus_test_failures++;
        fprintf(stderr, "%s(%.12Lg): %.15Lg, expected %.15Lg (%.3Lg units off)\n", what, x, q(got), want,
                (q(got) - want) * ONE_L);
    }
}

static void within(const char *what, long double x, clarus_q got, long double want, long double ulps)
{
    within_rel(what, x, got, want, ulps, 0);
}

/* the values of a sweep from lo to hi in n steps, with a few irrational offsets */
static long double point(long double lo, long double hi, int i, int n)
{
    return lo + (hi - lo) * i / n + 0.000123456789L * (i % 7);
}

int main(void)
{
    /* ---- constants and conversions ------------------------------------------------------------- */
    CHECK_EQ(CLARUS_Q(1, 1), CLARUS_Q_ONE);
    CHECK_EQ(CLARUS_Q(3, 2), CLARUS_Q_ONE + CLARUS_Q_ONE / 2);
    CHECK_EQ(CLARUS_Q(-29, 100), of(-0.29L));
    CHECK_EQ(CLARUS_Q(2025, 100), of(20.25L));
    CHECK_EQ(CLARUS_Q(947, 1000), of(0.947L));
    CHECK_EQ(CLARUS_Q_PI, of(3.14159265358979323846264338327950288L));
    for (int64_t n = -300; n <= 300; n++)
        for (int64_t d = 1; d <= 13; d++)
            CHECK_EQ(clarus_q_ratio(n, d), (clarus_q)floorl((long double)n * ONE_L / d + 0.5L));

    /* ---- rounding ----------------------------------------------------------------------------- */
    for (int i = -4000; i <= 4000; i++) {
        long double x = i / 8.0L + (i % 3) * 0.1L;
        clarus_q v = of(x);
        long double xv = q(v);
        CHECK_EQ(clarus_q_floor_int(v), (int64_t)floorl(xv));
        CHECK_EQ(clarus_q_ceil_int(v), (int64_t)ceill(xv));
        CHECK_EQ(clarus_q_trunc_int(v), (int64_t)truncl(xv));
        CHECK_EQ(clarus_q_round_int(v), (int64_t)roundl(xv));
        CHECK_EQ(clarus_q_round_even_int(v), (int64_t)nearbyintl(xv));
    }

    /* ---- arithmetic: exactly rounded ---------------------------------------------------------- */
    for (int i = 0; i < 2000; i++) {
        clarus_q a = of(point(-3000, 3000, i, 2000)), b = of(point(-7.5L, 9.25L, (i * 37) % 2000, 2000));
        long double exact = (long double)a * (long double)b / ONE_L;     /* a b exactly, in units */
        CHECK_EQ(clarus_q_mul(a, b), (clarus_q)floorl(exact + 0.5L));
        if (b != 0)
            CHECK_EQ(clarus_q_div(a, b), (clarus_q)floorl((long double)a * ONE_L / b + 0.5L));
        CHECK_EQ(clarus_q_fmod(a, b), b == 0 ? 0 : of(fmodl(q(a), q(b))));
        CHECK_EQ(clarus_q_mix(a, b, CLARUS_Q(1, 4)), a + clarus_q_mul(b - a, CLARUS_Q(1, 4)));
    }
    CHECK_EQ(clarus_q_mul(CLARUS_Q_ONE / 2 + 1, -1), -1);          /* -(1/2 + 2^-32) 2^-32: halves up */
    CHECK_EQ(clarus_q_mul(CLARUS_Q_ONE / 2, -1), 0);
    CHECK_EQ(clarus_q_mul(CLARUS_Q_ONE / 2, 1), 1);
    CHECK_EQ(clarus_q_mul(clarus_q_int(2000000000), clarus_q_int(5)), CLARUS_Q_MAX);
    CHECK_EQ(clarus_q_div(clarus_q_int(5), 0), CLARUS_Q_MAX);
    CHECK_EQ(clarus_q_div(clarus_q_int(-5), 0), CLARUS_Q_MIN);
    CHECK_EQ(clarus_q_muldiv(clarus_q_int(30000), clarus_q_int(30000), clarus_q_int(60000)), clarus_q_int(15000));

    /* ---- powers and logarithms ---------------------------------------------------------------- */
    for (int i = 0; i <= 3000; i++) {
        long double x = point(0, 40000, i, 3000) + 1e-6L;
        clarus_q v = of(x);
        long double exact = sqrtl(q(v));
        CHECK_EQ(clarus_q_sqrt(v), (clarus_q)floorl(exact * ONE_L + 0.5L));
    }
    CHECK_EQ(clarus_q_sqrt(clarus_q_int(4)), clarus_q_int(2));
    CHECK_EQ(clarus_q_sqrt(-5), 0);
    for (int i = 0; i <= 4000; i++) {
        long double x = point(-30, 21.4L, i, 4000);
        within_rel("exp", x, clarus_q_exp(of(x)), expl(q(of(x))), 1, ldexpl(1, -57));
        long double y = point(-40, 30.9L, i, 4000);
        within_rel("exp2", y, clarus_q_exp2(of(y)), exp2l(q(of(y))), 1, ldexpl(1, -57));
    }
    CHECK_EQ(clarus_q_exp(0), CLARUS_Q_ONE);
    CHECK_EQ(clarus_q_exp2(clarus_q_int(10)), clarus_q_int(1024));
    CHECK_EQ(clarus_q_exp2(clarus_q_int(-3)), CLARUS_Q(1, 8));
    CHECK_EQ(clarus_q_exp(clarus_q_int(25)), CLARUS_Q_MAX);
    CHECK_EQ(clarus_q_exp(clarus_q_int(-40)), 0);
    for (int i = 1; i <= 4000; i++) {
        long double x = i % 2 ? point(0, 1, i, 4000) + 1e-9L : point(0, 2e9L, i, 4000);
        clarus_q v = of(x);
        if (v <= 0)
            continue;
        within("ln", x, clarus_q_ln(v), logl(q(v)), 1);
        within("log2", x, clarus_q_log2(v), log2l(q(v)), 1);
        within("log10", x, clarus_q_log10(v), log10l(q(v)), 1);
    }
    CHECK_EQ(clarus_q_log2(clarus_q_int(1024)), clarus_q_int(10));
    CHECK_EQ(clarus_q_ln(CLARUS_Q_ONE), 0);
    CHECK_EQ(clarus_q_ln(0), CLARUS_Q_MIN);
    for (int64_t n = 1; n <= 400; n += 7)
        for (int64_t d = 1; d <= 400; d += 13)
            within("log2_ratio", (long double)n / d, clarus_q_log2_ratio(n, d), log2l((long double)n / d), 1);
    for (int i = 0; i <= 2000; i++) {
        long double x = point(0.001L, 50, i, 2000), y = point(-3, 3, (i * 13) % 2000, 2000);
        clarus_q vx = of(x), vy = of(y);
        long double want = powl(q(vx), q(vy));
        if (want < 2e9L)
            within_rel("pow", x, clarus_q_pow(vx, vy), want, 1, (1 + fabsl(q(vy))) * ldexpl(1, -56));
    }
    CHECK_EQ(clarus_q_pow(clarus_q_int(2), clarus_q_int(10)), clarus_q_int(1024));
    CHECK_EQ(clarus_q_pow(0, CLARUS_Q(3, 2)), 0);
    CHECK_EQ(clarus_q_pow(0, 0), CLARUS_Q_ONE);
    CHECK_EQ(clarus_q_pow(CLARUS_Q(1, 4), CLARUS_Q(1, 2)), CLARUS_Q(1, 2));

    /* ---- trigonometric and hyperbolic --------------------------------------------------------- */
    const long double pi = 3.14159265358979323846264338327950288L;
    for (int i = 0; i <= 8000; i++) {
        long double x = point(-9, 9, i, 8000);
        clarus_q v = of(x);
        within("sinpi", x, clarus_q_sinpi(v), sinl(pi * q(v)), 1);
        within("cospi", x, clarus_q_cospi(v), cosl(pi * q(v)), 1);
        within("sin", x, clarus_q_sin(v), sinl(q(v)), 2.5L);
        within("cos", x, clarus_q_cos(v), cosl(q(v)), 2.5L);
        within("tanh", x, clarus_q_tanh(v), tanhl(q(v)), 1);
    }
    CHECK_EQ(clarus_q_sinpi(CLARUS_Q(1, 2)), CLARUS_Q_ONE);
    CHECK_EQ(clarus_q_sinpi(clarus_q_int(1)), 0);
    CHECK_EQ(clarus_q_cospi(0), CLARUS_Q_ONE);
    CHECK_EQ(clarus_q_cospi(clarus_q_int(1)), -CLARUS_Q_ONE);
    CHECK_EQ(clarus_q_sinpi(clarus_q_int(1000000) + CLARUS_Q(1, 2)), CLARUS_Q_ONE);
    CHECK_EQ(clarus_q_tanh(0), 0);
    CHECK_EQ(clarus_q_tanh(clarus_q_int(30)), CLARUS_Q_ONE);
    CHECK_EQ(clarus_q_tanh(clarus_q_int(-30)), -CLARUS_Q_ONE);

    return clarus_test_end();
}
