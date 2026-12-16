/*
 * base/fixed.h: the wide integers and exact rounding against direct computation, and the
 * fixed-point functions against the C library's long double functions, within the errors the
 * header promises.
 */
#include <math.h>

#include "base/fixed.h"
#include "test.h"

static void within(const char *what, long double got, long double want, long double tol)
{
    clarus_test_checks++;
    if (!(fabsl(got - want) <= tol)) {
        clarus_test_failures++;
        fprintf(stderr, "%s: %.21Lg, expected %.21Lg (within %.3Lg)\n", what, got, want, tol);
    }
}

static long double val(clarus_fx_val v) { return ldexpl((long double)v.m, v.e - 62); }

int main(void)
{
    /* ---- exact rounding, everywhere on a small grid --------------------------------------------- */
    for (int64_t n = -500; n <= 500; n++)
        for (int64_t d = 1; d <= 40; d++) {
            CHECK_EQ(clarus_div_floor(n, d), (int64_t)floorl((long double)n / d));
            CHECK_EQ(clarus_div_round(n, d), (int64_t)floorl((long double)n / d + 0.5L));
            CHECK_EQ(clarus_muldiv_floor(n, 7, d), (int64_t)floorl((long double)n * 7 / d));
            CHECK_EQ(clarus_muldiv_round(n, -7, d), (int64_t)floorl((long double)n * -7 / d + 0.5L));
        }
    /* a product beyond 64 bits */
    CHECK_EQ(clarus_muldiv_floor(INT64_C(3000000000000), INT64_C(4000000000000), INT64_C(1000000000000)),
             INT64_C(12000000000000));
    CHECK_EQ(clarus_muldiv_round(INT64_C(-3000000000001), INT64_C(4000000000000), INT64_C(8000000000000)),
             INT64_C(-1500000000000));                                       /* -1500000000000.5 up */

    /* ---- 128 bits ------------------------------------------------------------------------------- */
    {
        clarus_u128 p = clarus_u128_mul64(UINT64_MAX, UINT64_MAX), r;

        CHECK_EQ(p.hi, UINT64_MAX - 1);
        CHECK_EQ(p.lo, 1);
        clarus_u128 q = clarus_u128_divmod(p, clarus_u128_of(UINT64_MAX), &r);
        CHECK_EQ(q.lo, UINT64_MAX);
        CHECK_EQ(q.hi, 0);
        CHECK_EQ(r.lo, 0);
        CHECK_EQ(clarus_u128_isqrt(p), UINT64_MAX);
        CHECK_EQ(clarus_u128_isqrt(clarus_u128_of(99)), 9);
        CHECK_EQ((int64_t)clarus_s128_sar(clarus_s128_of(-17), 2).lo, -5);   /* floor(-17 / 4) */
        CHECK_EQ(clarus_s128_div_round(clarus_s128_of(-5), clarus_u128_of(2)), -2);   /* -2.5 up */
    }

    /* ---- fixed point ---------------------------------------------------------------------------- */
    CHECK_EQ(clarus_fx_ln(1, 1), 0);
    CHECK_EQ(clarus_fx_ln(10000, 10000), 0);
    for (uint64_t a = 1; a < 50000; a += 97)
        for (uint64_t b = 1; b < 50000; b += 1009)
            within("ln", ldexpl((long double)clarus_fx_ln(a, b), -58), logl((long double)a / b),
                   ldexpl(1, -56));
    {
        clarus_fx_val one = clarus_fx_exp(0);

        CHECK_EQ(one.m, (uint64_t)1 << 62);
        CHECK_EQ(one.e, 0);
        CHECK_EQ(clarus_fx_scale_round(one, 10000), 10000);
    }
    for (int64_t x = -30 * ((int64_t)1 << 58); x < 30 * ((int64_t)1 << 58); x += (int64_t)1 << 50) {
        long double want = expl(ldexpl((long double)x, -58));
        within("exp", val(clarus_fx_exp(x)) / want, 1.0L, ldexpl(1, -58));
    }
    for (int64_t n = -60000; n <= 60000; n += 13)
        within("sinpi", ldexpl((long double)clarus_fx_sinpi(n, 10007), -62),
               sinl(3.141592653589793238462643383279502884L * n / 10007), ldexpl(1, -58));
    CHECK_EQ(clarus_fx_sinpi(0, 5), 0);
    CHECK_EQ(clarus_fx_sinpi(5, 5), 0);
    CHECK_EQ(clarus_fx_sinpi(-10, 5), 0);
    return clarus_test_end();
}
