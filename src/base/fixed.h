/*
 * base/fixed.h -- exact wide integers, exact rounding of fractions, and fixed-point transcendental
 * functions: what lets the engine compute what it once computed in floating point with integers
 * alone, on every target, the same everywhere.
 *
 *   clarus_u128          unsigned 128-bit integers, also used two's complement for signed values;
 *                        the compiler's own where it has one (64-bit targets), two 64-bit halves
 *                        elsewhere (32-bit x86).
 *   clarus_div_*,        floor(n / d) and floor(n / d + 1/2) of integers and of products, exactly.
 *   clarus_muldiv_*
 *   clarus_fx_ln         ln(num / den) in Q58, error below 2^-57.
 *   clarus_fx_exp        e^x for x in Q58, a 63-bit mantissa with a relative error below 2^-59.
 *   clarus_fx_sinpi      sin(pi num / den) in Q62, error below 2^-59.
 *
 * Q58 (Q62) means a value times 2^58 (2^62), held in an int64_t. The functions' errors are so far
 * below what the engine rounds their results to (ten-thousandths, or 2^-24) that a result lands on
 * the wrong side of a rounding boundary only if the exact value lies within about 1e-17 of it.
 *
 * Layer 0. Includes base/base.h only.
 */
#ifndef CLARUS_FIXED_H
#define CLARUS_FIXED_H

#include "base/base.h"

/* ---- 128-bit integers -------------------------------------------------------------------------- */

typedef struct clarus_u128 {
    uint64_t lo, hi;
} clarus_u128;

static inline clarus_u128 clarus_u128_of(uint64_t v)
{
    clarus_u128 r = { v, 0 };
    return r;
}

/* Two's complement: the 128-bit pattern of a signed 64-bit value. */
static inline clarus_u128 clarus_s128_of(int64_t v)
{
    clarus_u128 r = { (uint64_t)v, v < 0 ? UINT64_MAX : 0 };
    return r;
}

static inline bool clarus_s128_neg(clarus_u128 a) { return (a.hi >> 63) != 0; }

clarus_u128 clarus_u128_add(clarus_u128 a, clarus_u128 b);
clarus_u128 clarus_u128_sub(clarus_u128 a, clarus_u128 b);       /* modulo 2^128 */
clarus_u128 clarus_u128_negate(clarus_u128 a);                   /* modulo 2^128 */
clarus_u128 clarus_u128_mul64(uint64_t a, uint64_t b);           /* the whole product */
clarus_u128 clarus_u128_mul(clarus_u128 a, uint64_t b);          /* modulo 2^128 */
clarus_u128 clarus_u128_shl(clarus_u128 a, unsigned n);          /* n < 128 */
clarus_u128 clarus_u128_shr(clarus_u128 a, unsigned n);          /* logical; n < 128 */
clarus_u128 clarus_s128_sar(clarus_u128 a, unsigned n);          /* arithmetic; n < 128 */
int         clarus_u128_cmp(clarus_u128 a, clarus_u128 b);       /* -1, 0, 1, unsigned */
/* n / d and n % d, unsigned; d != 0. */
clarus_u128 clarus_u128_divmod(clarus_u128 n, clarus_u128 d, clarus_u128 *rem);
/* floor(n / d) of a signed 128-bit n by d > 0. */
clarus_u128 clarus_s128_div_floor(clarus_u128 n, uint64_t d);
/* floor(sqrt(n)). */
uint64_t    clarus_u128_isqrt(clarus_u128 n);
/* Signed products, exact while the result fits in 128 bits. */
clarus_u128 clarus_s128_mul(int64_t a, int64_t b);
clarus_u128 clarus_s128_mul_s64(clarus_u128 a, int64_t b);
/* floor(n / d + 1/2) of a signed 128-bit n by d > 0; the result must fit in 64 bits. */
int64_t     clarus_s128_div_round(clarus_u128 n, clarus_u128 d);

/* ---- exact rounding ---------------------------------------------------------------------------- */

/* floor(n / d) and floor(n / d + 1/2) (halves rounded up), d > 0. */
int64_t clarus_div_floor(int64_t n, int64_t d);
int64_t clarus_div_round(int64_t n, int64_t d);
/* The same of the exact product a b, which may exceed 64 bits; the result must fit. */
int64_t clarus_muldiv_floor(int64_t a, int64_t b, int64_t d);
int64_t clarus_muldiv_round(int64_t a, int64_t b, int64_t d);

/* ---- fixed point ------------------------------------------------------------------------------- */

enum {
    CLARUS_FX_LN_FRAC = 58,     /* clarus_fx_ln's result, clarus_fx_exp's argument: Q58          */
    CLARUS_FX_FRAC    = 62      /* the rest: Q62                                                 */
};

/* ln(num / den), num and den >= 1, in Q58. The ratio must lie within e^(+-31). */
int64_t clarus_fx_ln(uint64_t num, uint64_t den);

/* A positive value m 2^(e - 62), its mantissa m in [2^62, 2^63). */
typedef struct clarus_fx_val {
    uint64_t m;
    int32_t  e;
} clarus_fx_val;

/* e^x, x in Q58 with |x| < 31 * 2^58. */
clarus_fx_val clarus_fx_exp(int64_t x);

/* floor(v scale + 1/2): v scaled, rounded to the nearest integer with halves up. The result must
   fit in 63 bits. */
int64_t clarus_fx_scale_round(clarus_fx_val v, uint64_t scale);

/* sin(pi num / den), 0 < den < 2^62 and any num (reduced modulo 2 den exactly), in Q62. */
int64_t clarus_fx_sinpi(int64_t num, int64_t den);

#endif
