/*
 * base/fxmath.c -- base/fxmath.h: <math.h> in Q32.32, on base/fixed.h's exact integers and
 * fixed-point functions.
 */
#include "base/fxmath.h"

#define ONE CLARUS_Q_ONE

/* ln 2 and ln 10 in Q58, 1 / pi in Q62, each rounded to nearest. */
#define LN2_Q58    INT64_C(199786072581291495)
#define LN2_Q62    INT64_C(3196577161300663915)
#define LN10_Q58   INT64_C(663674967474997953)
#define INV_PI_Q62 INT64_C(1467945251641000613)

/* fixed.h's exponential takes |x| < 31 in Q58. */
#define EXP_LIMIT_Q58 (INT64_C(31) << 58)

/* ---- exact rounding of a quotient, saturated -------------------------------------------------- */

/* floor(n / d + 1/2) of the exact quotient of |n| / d, negated if neg, saturated to the range. */
static clarus_q round_quotient(clarus_u128 mag, uint64_t d, bool neg)
{
    clarus_u128 rem, q = clarus_u128_divmod(mag, clarus_u128_of(d), &rem);
    /* 2 rem against d: rem < d < 2^64, so 2 rem fits in 65 bits */
    clarus_u128 twice = clarus_u128_shl(rem, 1);
    int c = clarus_u128_cmp(twice, clarus_u128_of(d));

    /* positive: up when the fraction is a half or more; negative: -(q + f), floored after adding a
       half, goes down only when the fraction is more than a half */
    if (neg ? c > 0 : c >= 0)
        q = clarus_u128_add(q, clarus_u128_of(1));
    if (q.hi != 0 || q.lo > (uint64_t)INT64_MAX)
        return neg ? CLARUS_Q_MIN : CLARUS_Q_MAX;
    return neg ? -(clarus_q)q.lo : (clarus_q)q.lo;
}

static uint64_t mag64(int64_t v) { return v < 0 ? 0 - (uint64_t)v : (uint64_t)v; }

clarus_q clarus_q_ratio(int64_t n, int64_t d)
{
    if (d == 0)
        return n >= 0 ? CLARUS_Q_MAX : CLARUS_Q_MIN;
    return round_quotient(clarus_u128_shl(clarus_u128_of(mag64(n)), CLARUS_Q_FRAC), mag64(d), (n < 0) != (d < 0));
}

clarus_q clarus_q_mul(clarus_q a, clarus_q b)
{
    return round_quotient(clarus_u128_mul64(mag64(a), mag64(b)), (uint64_t)ONE, (a < 0) != (b < 0));
}

clarus_q clarus_q_div(clarus_q a, clarus_q b)
{
    return clarus_q_ratio(a, b);
}

clarus_q clarus_q_muldiv(clarus_q a, clarus_q b, clarus_q c)
{
    if (c == 0)
        return ((a < 0) != (b < 0)) ? CLARUS_Q_MIN : CLARUS_Q_MAX;
    return round_quotient(clarus_u128_mul64(mag64(a), mag64(b)), mag64(c), ((a < 0) != (b < 0)) != (c < 0));
}

clarus_q clarus_q_fmod(clarus_q a, clarus_q b)
{
    /* both in the same units: C's remainder is fmod's, exactly */
    return b == 0 ? 0 : clarus_smod64(a, b);
}

/* ---- rounding ---------------------------------------------------------------------------------- */

int64_t clarus_q_floor_int(clarus_q x) { return clarus_div_floor(x, ONE); }
int64_t clarus_q_ceil_int(clarus_q x)  { return -clarus_div_floor(-x, ONE); }
int64_t clarus_q_trunc_int(clarus_q x) { return x / ONE; }

int64_t clarus_q_round_int(clarus_q x)
{
    return x >= 0 ? clarus_div_floor(x + ONE / 2, ONE) : -clarus_div_floor(-x + ONE / 2, ONE);
}

int64_t clarus_q_round_even_int(clarus_q x)
{
    int64_t i = clarus_div_floor(x, ONE);
    clarus_q f = x - i * ONE;

    return i + (f > ONE / 2 || (f == ONE / 2 && (i & 1) != 0));
}

/* ---- powers and logarithms --------------------------------------------------------------------- */

clarus_q clarus_q_sqrt(clarus_q x)
{
    if (x <= 0)
        return 0;
    /* sqrt(x 2^32) is the result in Q32; isqrt floors it, and n > r^2 + r says the nearest is r + 1 */
    clarus_u128 n = clarus_u128_shl(clarus_u128_of((uint64_t)x), CLARUS_Q_FRAC);
    uint64_t r = clarus_u128_isqrt(n);
    clarus_u128 rest = clarus_u128_sub(n, clarus_u128_mul64(r, r));

    if (clarus_u128_cmp(rest, clarus_u128_of(r)) > 0)
        r++;
    return (clarus_q)r;
}

/* e^(x 2^-58), as a clarus_q. */
static clarus_q exp_q58(int64_t x)
{
    if (x <= -EXP_LIMIT_Q58)
        return 0;                       /* e^-31 is 2^-44.7: zero in Q32 */
    if (x >= EXP_LIMIT_Q58)
        return CLARUS_Q_MAX;
    clarus_fx_val v = clarus_fx_exp(x);
    /* v = m 2^(e - 62) with m < 2^63: in Q32 below 2^(e + 33), which fits while e <= 30 */
    if (v.e > 30)
        return CLARUS_Q_MAX;
    return clarus_fx_scale_round(v, (uint64_t)ONE);
}

/* a b / ONE of a Q32 and a Q58, giving a Q58, saturated to +-EXP_LIMIT_Q58 (beyond which e^x is 0
   or saturates anyway). */
static int64_t scale_q58(clarus_q a, int64_t q58)
{
    clarus_q r = round_quotient(clarus_u128_mul64(mag64(a), mag64(q58)), (uint64_t)ONE, (a < 0) != (q58 < 0));

    return r > EXP_LIMIT_Q58 ? EXP_LIMIT_Q58 : r < -EXP_LIMIT_Q58 ? -EXP_LIMIT_Q58 : r;
}

clarus_q clarus_q_exp(clarus_q x)
{
    if (x <= -(INT64_C(31) << CLARUS_Q_FRAC))
        return 0;
    if (x >= INT64_C(31) << CLARUS_Q_FRAC)
        return CLARUS_Q_MAX;
    return exp_q58(x * ((int64_t)1 << (58 - CLARUS_Q_FRAC)));
}

clarus_q clarus_q_exp2(clarus_q x)
{
    /* x ln 2 from ln 2 in Q62, rounded once to Q58: an error of 2^-59 in the exponent, as exp's */
    if (x <= -(INT64_C(45) << CLARUS_Q_FRAC))
        return 0;
    if (x >= INT64_C(45) << CLARUS_Q_FRAC)
        return CLARUS_Q_MAX;
    clarus_q a = round_quotient(clarus_u128_mul64(mag64(x), (uint64_t)LN2_Q62), (uint64_t)1 << (62 - 58 + CLARUS_Q_FRAC),
                                x < 0);
    return exp_q58(a);
}

/* ln(n / d) in Q58, n, d >= 1, the ratio within e^+-31 (fixed.h). */
static int64_t ln_q58(uint64_t n, uint64_t d) { return clarus_fx_ln(n, d); }

clarus_q clarus_q_ln(clarus_q x)
{
    if (x <= 0)
        return CLARUS_Q_MIN;
    /* x / ONE lies within [2^-32, 2^31), well within e^+-31 */
    return clarus_div_round(ln_q58((uint64_t)x, (uint64_t)ONE), (int64_t)1 << (58 - CLARUS_Q_FRAC));
}

clarus_q clarus_q_log2(clarus_q x)
{
    if (x <= 0)
        return CLARUS_Q_MIN;
    return clarus_muldiv_round(ln_q58((uint64_t)x, (uint64_t)ONE), ONE, LN2_Q58);
}

clarus_q clarus_q_log10(clarus_q x)
{
    if (x <= 0)
        return CLARUS_Q_MIN;
    return clarus_muldiv_round(ln_q58((uint64_t)x, (uint64_t)ONE), ONE, LN10_Q58);
}

clarus_q clarus_q_log2_ratio(int64_t n, int64_t d)
{
    if (n <= 0 || d <= 0)
        return CLARUS_Q_MIN;
    return clarus_muldiv_round(ln_q58((uint64_t)n, (uint64_t)d), ONE, LN2_Q58);
}

clarus_q clarus_q_pow(clarus_q x, clarus_q y)
{
    if (x < 0)
        return 0;
    if (x == 0)
        return y > 0 ? 0 : y == 0 ? ONE : CLARUS_Q_MAX;
    if (y == 0)
        return ONE;
    return exp_q58(scale_q58(y, ln_q58((uint64_t)x, (uint64_t)ONE)));
}

/* ---- trigonometric and hyperbolic -------------------------------------------------------------- */

/* fixed.h's sine reduces num modulo 2 den itself, exactly; den = 2^32 is the Q32 argument as it is. */
clarus_q clarus_q_sinpi(clarus_q x)
{
    return clarus_div_round(clarus_fx_sinpi(x, ONE), (int64_t)1 << (62 - CLARUS_Q_FRAC));
}

clarus_q clarus_q_cospi(clarus_q x)
{
    /* cos(pi x) = sin(pi (x + 1/2)), reduced modulo 2 first so that the sum cannot overflow */
    return clarus_q_sinpi(x % (2 * ONE) + ONE / 2);
}

/* x / pi in Q32 again, x in radians. */
static clarus_q turns(clarus_q x)
{
    return round_quotient(clarus_u128_mul64(mag64(x), (uint64_t)INV_PI_Q62), (uint64_t)1 << 62, x < 0);
}

/* sin x = sin(pi (x / pi)): x / pi is rounded to 2^-32 first, an error of at most pi 2^-33 in the
   angle, so sin and cos of radians are within 2 units of the last place, not 1. */
clarus_q clarus_q_sin(clarus_q x) { return clarus_q_sinpi(turns(x)); }
clarus_q clarus_q_cos(clarus_q x) { return clarus_q_cospi(turns(x)); }

clarus_q clarus_q_tanh(clarus_q x)
{
    clarus_q a = clarus_q_abs(x);

    /* tanh 12 = 1 - 7.6e-11, which rounds to 1 in Q32 */
    if (a >= 12 * ONE)
        return x < 0 ? -ONE : ONE;
    /* u = e^(-2|x|) in Q60, tanh |x| = (1 - u) / (1 + u) */
    uint64_t u = (uint64_t)clarus_fx_scale_round(clarus_fx_exp(-2 * a * ((int64_t)1 << (58 - CLARUS_Q_FRAC))),
                                                 (uint64_t)1 << 60);
    clarus_q t = round_quotient(clarus_u128_shl(clarus_u128_of(((uint64_t)1 << 60) - u), CLARUS_Q_FRAC),
                                ((uint64_t)1 << 60) + u, false);
    return x < 0 ? -t : t;
}
