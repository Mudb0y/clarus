/*
 * base/fixed.c -- exact wide integers and fixed-point transcendental functions (contract in
 * base/fixed.h).
 *
 * The 128-bit arithmetic is the compiler's own where it has a 128-bit type and two 64-bit halves
 * otherwise; both give the same results. Products of fixed-point values round to nearest; the
 * series run until their terms vanish, so their error is a few units in the last place.
 *
 * Layer 0.
 */
#include "base/fixed.h"

/* The kernel's library has no 128-bit division helpers (__udivti3), so a kernel build uses the
   portable code, as CLARUS_FIXED_PORTABLE asks for anywhere. */
#if defined(__SIZEOF_INT128__) && !defined(CLARUS_FIXED_PORTABLE) && !defined(__KERNEL__)
#define CLARUS_NATIVE_128 1
typedef unsigned __int128 native128;

static inline native128 to_native(clarus_u128 a) { return ((native128)a.hi << 64) | a.lo; }

static inline clarus_u128 from_native(native128 v)
{
    clarus_u128 r = { (uint64_t)v, (uint64_t)(v >> 64) };
    return r;
}
#endif

/* ---- 128-bit integers -------------------------------------------------------------------------- */

clarus_u128 clarus_u128_add(clarus_u128 a, clarus_u128 b)
{
    clarus_u128 r;

    r.lo = a.lo + b.lo;
    r.hi = a.hi + b.hi + (r.lo < a.lo);
    return r;
}

clarus_u128 clarus_u128_sub(clarus_u128 a, clarus_u128 b)
{
    clarus_u128 r;

    r.lo = a.lo - b.lo;
    r.hi = a.hi - b.hi - (a.lo < b.lo);
    return r;
}

clarus_u128 clarus_u128_negate(clarus_u128 a)
{
    return clarus_u128_sub(clarus_u128_of(0), a);
}

clarus_u128 clarus_u128_mul64(uint64_t a, uint64_t b)
{
#ifdef CLARUS_NATIVE_128
    return from_native((native128)a * b);
#else
    uint64_t a0 = a & 0xFFFFFFFFu, a1 = a >> 32, b0 = b & 0xFFFFFFFFu, b1 = b >> 32;
    uint64_t p00 = a0 * b0, p01 = a0 * b1, p10 = a1 * b0, p11 = a1 * b1;
    uint64_t mid = (p00 >> 32) + (p01 & 0xFFFFFFFFu) + (p10 & 0xFFFFFFFFu);
    clarus_u128 r;

    r.lo = (mid << 32) | (p00 & 0xFFFFFFFFu);
    r.hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
    return r;
#endif
}

clarus_u128 clarus_u128_mul(clarus_u128 a, uint64_t b)
{
    clarus_u128 r = clarus_u128_mul64(a.lo, b);

    r.hi += a.hi * b;
    return r;
}

clarus_u128 clarus_u128_shl(clarus_u128 a, unsigned n)
{
    clarus_u128 r;

    if (n == 0)
        return a;
    if (n >= 64) {
        r.hi = a.lo << (n - 64);
        r.lo = 0;
    } else {
        r.hi = (a.hi << n) | (a.lo >> (64 - n));
        r.lo = a.lo << n;
    }
    return r;
}

clarus_u128 clarus_u128_shr(clarus_u128 a, unsigned n)
{
    clarus_u128 r;

    if (n == 0)
        return a;
    if (n >= 64) {
        r.lo = a.hi >> (n - 64);
        r.hi = 0;
    } else {
        r.lo = (a.lo >> n) | (a.hi << (64 - n));
        r.hi = a.hi >> n;
    }
    return r;
}

clarus_u128 clarus_s128_sar(clarus_u128 a, unsigned n)
{
    if (!clarus_s128_neg(a))
        return clarus_u128_shr(a, n);
    /* For negative a: ~((~a) >> n), which rounds toward minus infinity. */
    clarus_u128 inv = { ~a.lo, ~a.hi }, s = clarus_u128_shr(inv, n), r = { ~s.lo, ~s.hi };
    return r;
}

int clarus_u128_cmp(clarus_u128 a, clarus_u128 b)
{
    if (a.hi != b.hi)
        return a.hi < b.hi ? -1 : 1;
    if (a.lo != b.lo)
        return a.lo < b.lo ? -1 : 1;
    return 0;
}

#ifndef CLARUS_NATIVE_128
static unsigned bitlen128(clarus_u128 a)
{
    unsigned n = 0;

    if (a.hi) {
        n = 64;
        a.lo = a.hi;
    }
    while (a.lo) {
        n++;
        a.lo >>= 1;
    }
    return n;
}
#endif

clarus_u128 clarus_u128_divmod(clarus_u128 n, clarus_u128 d, clarus_u128 *rem)
{
#ifdef CLARUS_NATIVE_128
    native128 nn = to_native(n), dd = to_native(d);

    if (rem)
        *rem = from_native(nn % dd);
    return from_native(nn / dd);
#else
    clarus_u128 q = clarus_u128_of(0), r = clarus_u128_of(0);

    for (int i = (int)bitlen128(n) - 1; i >= 0; i--) {
        r = clarus_u128_shl(r, 1);
        r.lo |= (i >= 64 ? n.hi >> (i - 64) : n.lo >> i) & 1;
        if (clarus_u128_cmp(r, d) >= 0) {
            r = clarus_u128_sub(r, d);
            if (i >= 64)
                q.hi |= (uint64_t)1 << (i - 64);
            else
                q.lo |= (uint64_t)1 << i;
        }
    }
    if (rem)
        *rem = r;
    return q;
#endif
}

clarus_u128 clarus_s128_div_floor(clarus_u128 n, uint64_t d)
{
    clarus_u128 dd = clarus_u128_of(d), rem;

    if (!clarus_s128_neg(n))
        return clarus_u128_divmod(n, dd, NULL);
    /* floor(-m / d) = -ceil(m / d) */
    clarus_u128 q = clarus_u128_divmod(clarus_u128_negate(n), dd, &rem);
    if (rem.lo || rem.hi)
        q = clarus_u128_add(q, clarus_u128_of(1));
    return clarus_u128_negate(q);
}

uint64_t clarus_u128_isqrt(clarus_u128 n)
{
    /* Digit by digit, two bits at a time. */
    clarus_u128 rem = clarus_u128_of(0), root = clarus_u128_of(0);

    for (int i = 63; i >= 0; i--) {
        unsigned top = (unsigned)(2 * i);
        uint64_t pair = (top >= 64 ? n.hi >> (top - 64) : n.lo >> top) & 3;
        clarus_u128 trial;

        rem = clarus_u128_add(clarus_u128_shl(rem, 2), clarus_u128_of(pair));
        root = clarus_u128_shl(root, 1);
        trial = clarus_u128_add(clarus_u128_shl(root, 1), clarus_u128_of(1));
        if (clarus_u128_cmp(rem, trial) >= 0) {
            rem = clarus_u128_sub(rem, trial);
            root = clarus_u128_add(root, clarus_u128_of(1));
        }
    }
    return root.lo;
}

/* ---- exact rounding ---------------------------------------------------------------------------- */

int64_t clarus_div_floor(int64_t n, int64_t d)
{
    int64_t q = clarus_sdiv64(n, d);

    if (q * d != n && n < 0)
        q--;
    return q;
}

int64_t clarus_div_round(int64_t n, int64_t d)
{
    int64_t q = clarus_div_floor(n, d), r = n - q * d;

    return r >= d - r ? q + 1 : q;      /* r / d >= 1/2 */
}

clarus_u128 clarus_s128_mul(int64_t a, int64_t b)
{
    bool neg = (a < 0) != (b < 0);
    uint64_t ma = a < 0 ? 0 - (uint64_t)a : (uint64_t)a, mb = b < 0 ? 0 - (uint64_t)b : (uint64_t)b;
    clarus_u128 p = clarus_u128_mul64(ma, mb);

    return neg ? clarus_u128_negate(p) : p;
}

clarus_u128 clarus_s128_mul_s64(clarus_u128 a, int64_t b)
{
    /* Modulo 2^128 the product of the two's complement patterns is the signed product. */
    if (b < 0)
        return clarus_u128_negate(clarus_u128_mul(a, 0 - (uint64_t)b));
    return clarus_u128_mul(a, (uint64_t)b);
}

int64_t clarus_s128_div_round(clarus_u128 n, clarus_u128 d)
{
    /* floor((2 n + d) / (2 d)), the floor taken toward minus infinity for a negative numerator. */
    clarus_u128 num = clarus_u128_add(clarus_u128_shl(n, 1), d), den = clarus_u128_shl(d, 1), rem, q;

    if (!clarus_s128_neg(num))
        return (int64_t)clarus_u128_divmod(num, den, NULL).lo;
    q = clarus_u128_divmod(clarus_u128_negate(num), den, &rem);
    if (rem.lo || rem.hi)
        q = clarus_u128_add(q, clarus_u128_of(1));
    return -(int64_t)q.lo;
}

int64_t clarus_muldiv_floor(int64_t a, int64_t b, int64_t d)
{
    return (int64_t)clarus_s128_div_floor(clarus_s128_mul(a, b), (uint64_t)d).lo;
}

int64_t clarus_muldiv_round(int64_t a, int64_t b, int64_t d)
{
    /* floor((2 a b + d) / (2 d)) */
    clarus_u128 n = clarus_u128_add(clarus_u128_shl(clarus_s128_mul(a, b), 1), clarus_u128_of((uint64_t)d));

    return (int64_t)clarus_s128_div_floor(n, 2 * (uint64_t)d).lo;
}

/* ---- fixed point ------------------------------------------------------------------------------- */

#define ONE        ((uint64_t)1 << 62)
/* ln 2, sqrt 2, pi / 2 and 1 / pi, rounded to nearest in the last place shown. */
#define LN2_Q62    UINT64_C(3196577161300663915)
#define SQRT2_Q62  UINT64_C(6521908912666391106)
#define PI_Q61     UINT64_C(7244019458077122842)

/* a b in Q62, rounded to nearest. */
static uint64_t mul_q62(uint64_t a, uint64_t b)
{
    clarus_u128 p = clarus_u128_add(clarus_u128_mul64(a, b), clarus_u128_of((uint64_t)1 << 61));

    return clarus_u128_shr(p, 62).lo;
}

static unsigned bitlen64(uint64_t v)
{
    unsigned n = 0;

    while (v) {
        n++;
        v >>= 1;
    }
    return n;
}

/* num / (den 2^k) in Q62, rounded down; the value must be below 4. */
static uint64_t scaled_ratio(uint64_t num, uint64_t den, int k)
{
    int shift = 62 - k;
    clarus_u128 n = clarus_u128_of(num), d = clarus_u128_of(den);

    if (shift >= 0)
        n = clarus_u128_shl(n, (unsigned)shift);
    else
        d = clarus_u128_shl(d, (unsigned)-shift);
    return clarus_u128_divmod(n, d, NULL).lo;
}

int64_t clarus_fx_ln(uint64_t num, uint64_t den)
{
    int k = (int)bitlen64(num) - (int)bitlen64(den);
    uint64_t m = scaled_ratio(num, den, k);

    /* m = num / (den 2^k) now lies in (1/2, 2); bring it into [1 / sqrt 2, sqrt 2), where the
       series below converges fastest. */
    while (m >= SQRT2_Q62) {
        k++;
        m = scaled_ratio(num, den, k);
    }
    while (m < SQRT2_Q62 / 2) {
        k--;
        m = scaled_ratio(num, den, k);
    }

    /* ln m = 2 atanh u = 2 (u + u^3 / 3 + u^5 / 5 + ...), u = (m - 1) / (m + 1), |u| < 0.172. */
    bool neg = m < ONE;
    uint64_t diff = neg ? ONE - m : m - ONE;
    uint64_t u = clarus_u128_divmod(clarus_u128_shl(clarus_u128_of(diff), 62),
                                    clarus_u128_of(m + ONE), NULL).lo;
    uint64_t u2 = mul_q62(u, u), p = u, sum = u;

    for (uint64_t i = 1; p != 0; i++) {
        p = mul_q62(p, u2);
        sum += clarus_udiv64(p + i, 2 * i + 1);     /* p / (2 i + 1), rounded to nearest */
    }

    /* ln = k ln 2 + (+-) 2 sum, in Q62 and 128 bits, then to Q58. */
    clarus_u128 kln2 = clarus_u128_mul64(k < 0 ? (uint64_t)-k : (uint64_t)k, LN2_Q62);
    clarus_u128 total = k < 0 ? clarus_u128_negate(kln2) : kln2;
    clarus_u128 lnm = clarus_u128_shl(clarus_u128_of(sum), 1);

    total = neg ? clarus_u128_sub(total, lnm) : clarus_u128_add(total, lnm);
    total = clarus_u128_add(total, clarus_u128_of(8));      /* round to nearest Q58 */
    return (int64_t)clarus_s128_sar(total, 4).lo;
}

clarus_fx_val clarus_fx_exp(int64_t x)
{
    /* x = k ln 2 + r, 0 <= r < ln 2, computed in Q62 and 128 bits so that ln 2's error is not
       multiplied by k. */
    clarus_u128 X = clarus_u128_shl(clarus_s128_of(x), 4);
    clarus_u128 kq = clarus_s128_div_floor(X, LN2_Q62);
    int64_t k = (int64_t)kq.lo;
    clarus_u128 kln2 = clarus_u128_mul64(k < 0 ? (uint64_t)-k : (uint64_t)k, LN2_Q62);
    uint64_t r = clarus_u128_sub(X, k < 0 ? clarus_u128_negate(kln2) : kln2).lo;

    /* e^r = 1 + r + r^2 / 2! + ..., which lies in [1, 2). */
    uint64_t term = ONE, sum = ONE;

    for (uint64_t j = 1; term != 0; j++) {
        term = mul_q62(term, r);
        term = clarus_udiv64(term + j / 2, j);
        sum += term;
    }
    clarus_fx_val v = { sum, (int32_t)k };
    if (v.m >= 2 * ONE) {           /* rounding brought it to 2 exactly */
        v.m >>= 1;
        v.e++;
    }
    return v;
}

int64_t clarus_fx_scale_round(clarus_fx_val v, uint64_t scale)
{
    clarus_u128 p = clarus_u128_mul64(v.m, scale);
    int shift = 62 - v.e;

    if (shift <= 0)
        return (int64_t)clarus_u128_shl(p, (unsigned)-shift).lo;
    if (shift >= 128)
        return 0;
    p = clarus_u128_add(p, clarus_u128_shl(clarus_u128_of(1), (unsigned)(shift - 1)));
    return (int64_t)clarus_u128_shr(p, (unsigned)shift).lo;
}

int64_t clarus_fx_sinpi(int64_t num, int64_t den)
{
    /* Reduce num / den to r / den with -den/2 <= r <= den/2, so that sin(pi num/den) = +-sin(pi r/den),
       exactly, in integers. */
    int64_t two = 2 * den, r = clarus_smod64(num, two);
    bool neg = false;

    if (r > den)
        r -= two;
    else if (r < -den)
        r += two;
    if (2 * r > den)
        r = den - r;
    else if (2 * r < -den)
        r = -den - r;
    if (r < 0) {
        neg = true;
        r = -r;
    }

    /* z = pi r / den in Q62, at most pi / 2. */
    uint64_t z = clarus_u128_divmod(clarus_u128_shl(clarus_u128_mul64((uint64_t)r, PI_Q61), 1),
                                    clarus_u128_of((uint64_t)den), NULL).lo;
    uint64_t z2 = mul_q62(z, z), term = z;
    int64_t sum = (int64_t)z;

    for (uint64_t k = 1; term != 0; k++) {
        term = mul_q62(term, z2);
        term = clarus_udiv64(term + k * (2 * k + 1), 2 * k * (2 * k + 1));
        sum += (k & 1) ? -(int64_t)term : (int64_t)term;
    }
    return neg ? -sum : sum;
}
