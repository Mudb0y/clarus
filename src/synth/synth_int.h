/*
 * synth/synth_int.h -- private to src/synth: arithmetic primitives and generated tables.
 *
 * Tested directly by tests/unit/t_synth_prims.c and tests/unit/t_synth_tables.c. Only src/synth
 * and those unit tests include this header.
 *
 * Layer 1.
 */
#ifndef CLARUS_SYNTH_INT_H
#define CLARUS_SYNTH_INT_H

#include "base/base.h"

/* ---- tables (generated at build time by tools/gen/gen_synth.c) ------------------------------- */

enum {
    CLARUS_SYNTH_RATES     = 2,        /* table index 0 is 8,000 Hz, 1 is 11,025 Hz                  */
    CLARUS_SYNTH_POW2_N    = 20,
    CLARUS_SYNTH_DECAY_N   = 3991,     /* bandwidths 10..4000 Hz                                     */
    CLARUS_SYNTH_COS_N     = 4991,     /* frequencies 10..5000 Hz                                    */
    CLARUS_SYNTH_TILT_MAX  = 35,       /* TL above this acts as this                                 */
    CLARUS_SYNTH_FLUTTER_N = 51        /* indices 0..50; slot 50 holds 0 rather than the peak        */
};

/* 2^(i/20) in units of 2^-14. */
extern const int16_t clarus_synth_pow2_20[CLARUS_SYNTH_POW2_N];
/* [rate][bw - 10]: pole radius exp(-pi * bw / SR) in Q15. */
extern const int16_t clarus_synth_decay[CLARUS_SYNTH_RATES][CLARUS_SYNTH_DECAY_N];
/* [rate][f - 10]: cos(2 * pi * f / SR) in Q15. */
extern const int16_t clarus_synth_cos[CLARUS_SYNTH_RATES][CLARUS_SYNTH_COS_N];
/* [rate][tl]: effective (A, B, C) row of the tilt filter, tl = 1..35. */
extern const int16_t clarus_synth_tilt[CLARUS_SYNTH_RATES][CLARUS_SYNTH_TILT_MAX + 1][3];
/* Quarter-sine of amplitude 0.0002 in Q15, truncated. */
extern const int16_t clarus_synth_flutter_sine[CLARUS_SYNTH_FLUTTER_N];
/* Three flutter step rates (slow, medium, fast). */
extern const int16_t clarus_synth_flutter_rate[3];

/* The table index of a sample rate: 0 for 8000, 1 for 11025, -1 for anything else. */
int clarus_synth_rate_index(int32_t SR);

/* ---- fixed-point primitives ------------------------------------------------------------------ */

/* Q(c, x): staged product ~ floor(c * x / 2^15), shifting large x first; arguments are asymmetric. */
int32_t clarus_synth_q(int32_t c, int32_t x);

/* QDIV(n, d): n / d as Q15, rounded half away from zero, saturating at +-32767. */
int32_t clarus_synth_qdiv(int32_t n, int32_t d);

/* LIN(d): decibels to linear amplitude; 0 for d <= 0, 2^20 for d >= 121. */
int32_t clarus_synth_lin(int32_t d);

/* ---- LCG noise generators -------------------------------------------------------------------- */

/* Advance *state and return the low 16 bits as a signed integer. */
static inline int32_t clarus_synth_noise(uint32_t *state)
{
    *state = UINT32_C(1664525) * *state + UINT32_C(1013904223);
    return (int32_t)clarus_wrap16((int32_t)*state);
}

/* ---- resonator coefficients ------------------------------------------------------------------ */

typedef struct clarus_synth_abc {
    int32_t A, B, C;
} clarus_synth_abc;

/* RES(r, c): compute filter coefficients for Q15 pole radius r and Q15 cosine c. */
clarus_synth_abc clarus_synth_res(int32_t r, int32_t c);

/* ---- pitch period subdivision ---------------------------------------------------------------- */

typedef struct clarus_synth_period {
    int32_t T;          /* the exact period, thousandths of a sample        */
    int32_t P;          /* whole samples in this period                     */
    int32_t Lo, Lc;     /* samples of open and of closed phase              */
    int32_t phase;      /* the phase error after this period                */
} clarus_synth_period;

/* The period that begins at a boundary with working pitch f0 (tenths of a hertz, not 0), open
   quotient oq (per cent) and phase error `phase`, at sample rate SR. */
clarus_synth_period clarus_synth_period_at(int32_t SR, int32_t f0, int32_t oq, int32_t phase);

#endif /* CLARUS_SYNTH_INT_H */
