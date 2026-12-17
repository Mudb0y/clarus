/*
 * base/fxmath.h -- the C library's <math.h>, in fixed point: what model code computes with in place
 * of double, on every target (hosted, Windows, UEFI firmware, the Linux kernel) alike.
 *
 * A clarus_q is a real number times 2^32 in an int64_t (Q32.32): 32 bits of fraction, a range of
 * +-2^31. Constants are written as ratios of integers, CLARUS_Q(85, 100) for 0.85, so that no
 * floating point appears even in a constant. The arithmetic, sqrt and the rounding functions give
 * the exact result rounded to the nearest multiple of 2^-32 (halves upwards). The transcendental
 * functions are built on base/fixed.h's and are within one unit of the last place (2^-32) of the
 * exact value, with these exceptions, each tested (tests/unit/t_base_fxmath.c):
 *   exp, exp2   within one unit, or a relative 2^-57 where the result is large (above 2^24)
 *   pow         within one unit, or a relative (1 + |y|) 2^-56
 *   sin, cos    within 2.5 units (the angle in radians is first rounded to half-turns)
 * Results that would leave the range saturate.
 *
 * Nothing here is floating point, and nothing calls the C library: the same integers come out on
 * every target and with every compiler. Model code uses these, never <math.h> (CLAUDE.md).
 *
 * Layer 0. Includes base/base.h and base/fixed.h.
 */
#ifndef CLARUS_FXMATH_H
#define CLARUS_FXMATH_H

#include "base/base.h"
#include "base/fixed.h"

typedef int64_t clarus_q;

#define CLARUS_Q_FRAC 32
#define CLARUS_Q_ONE  ((clarus_q)1 << CLARUS_Q_FRAC)
#define CLARUS_Q_MAX  INT64_MAX
#define CLARUS_Q_MIN  (-INT64_MAX)

/* The ratio n / d (integers, d > 0) as a constant expression, rounded to nearest: CLARUS_Q(3, 2)
   is 1.5, CLARUS_Q(-29, 100) is -0.29. |n / d| must be below 2^31 and |n| below 2^31. */
#define CLARUS_Q(n, d) \
    ((clarus_q)((((int64_t)(n) * CLARUS_Q_ONE) + ((int64_t)(n) < 0 ? -(int64_t)(d) / 2 : (int64_t)(d) / 2)) / (int64_t)(d)))

/* pi, rounded to nearest. */
#define CLARUS_Q_PI ((clarus_q)13493037705)

/* ---- conversions and rounding ------------------------------------------------------------------ */

static inline clarus_q clarus_q_int(int64_t i) { return (clarus_q)(i * CLARUS_Q_ONE); }  /* |i| < 2^31 */
clarus_q clarus_q_ratio(int64_t n, int64_t d);      /* n / d, d != 0, rounded                       */

int64_t  clarus_q_floor_int(clarus_q x);            /* floor(x), as an integer                      */
int64_t  clarus_q_ceil_int(clarus_q x);             /* ceil(x)                                      */
int64_t  clarus_q_trunc_int(clarus_q x);            /* x towards zero                               */
int64_t  clarus_q_round_int(clarus_q x);            /* nearest, halves away from zero (C's round)   */
int64_t  clarus_q_round_even_int(clarus_q x);       /* nearest, halves to even (C's rint, nearbyint)*/
static inline clarus_q clarus_q_floor(clarus_q x) { return clarus_q_int(clarus_q_floor_int(x)); }
static inline clarus_q clarus_q_ceil(clarus_q x)  { return clarus_q_int(clarus_q_ceil_int(x)); }
static inline clarus_q clarus_q_trunc(clarus_q x) { return clarus_q_int(clarus_q_trunc_int(x)); }
static inline clarus_q clarus_q_round(clarus_q x) { return clarus_q_int(clarus_q_round_int(x)); }

/* ---- arithmetic -------------------------------------------------------------------------------- */

static inline clarus_q clarus_q_abs(clarus_q x) { return x < 0 ? -x : x; }
static inline clarus_q clarus_q_min(clarus_q a, clarus_q b) { return a < b ? a : b; }
static inline clarus_q clarus_q_max(clarus_q a, clarus_q b) { return a > b ? a : b; }
static inline clarus_q clarus_q_clamp(clarus_q x, clarus_q lo, clarus_q hi) { return x < lo ? lo : x > hi ? hi : x; }

clarus_q clarus_q_mul(clarus_q a, clarus_q b);       /* a b                                          */
clarus_q clarus_q_div(clarus_q a, clarus_q b);       /* a / b; b == 0 saturates by a's sign          */
clarus_q clarus_q_muldiv(clarus_q a, clarus_q b, clarus_q c); /* a b / c, with no rounding between  */
clarus_q clarus_q_fmod(clarus_q a, clarus_q b);      /* a - b trunc(a / b), exactly (C's fmod)       */

/* a + (b - a) x: from a to b as x goes from 0 to 1. */
static inline clarus_q clarus_q_mix(clarus_q a, clarus_q b, clarus_q x) { return a + clarus_q_mul(b - a, x); }

/* ---- powers and logarithms --------------------------------------------------------------------- */

clarus_q clarus_q_sqrt(clarus_q x);                  /* x >= 0; 0 for x < 0                          */
clarus_q clarus_q_exp(clarus_q x);                   /* e^x                                          */
clarus_q clarus_q_exp2(clarus_q x);                  /* 2^x                                          */
clarus_q clarus_q_ln(clarus_q x);                    /* ln x, x > 0; CLARUS_Q_MIN for x <= 0         */
clarus_q clarus_q_log2(clarus_q x);                  /* log2 x, likewise                             */
clarus_q clarus_q_log10(clarus_q x);                 /* log10 x, likewise                            */
clarus_q clarus_q_log2_ratio(int64_t n, int64_t d);  /* log2(n / d), n, d >= 1, without rounding n/d */
clarus_q clarus_q_pow(clarus_q x, clarus_q y);       /* x^y for x > 0; 0^y is 0 (y > 0) or 1 (y == 0);
                                                        x < 0 gives 0                                */

/* ---- trigonometric and hyperbolic -------------------------------------------------------------- */

clarus_q clarus_q_sinpi(clarus_q x);                 /* sin(pi x), x in half-turns                   */
clarus_q clarus_q_cospi(clarus_q x);                 /* cos(pi x)                                    */
clarus_q clarus_q_sin(clarus_q x);                   /* sin x, x in radians                          */
clarus_q clarus_q_cos(clarus_q x);                   /* cos x                                        */
clarus_q clarus_q_tanh(clarus_q x);                  /* tanh x                                       */

#endif
