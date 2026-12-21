/* Exact Q15 resonator coefficients shared by the narrow and wide synthesisers. */
#ifndef CLARUS_SYNTH_COEFF_H
#define CLARUS_SYNTH_COEFF_H

#include <stdint.h>

/* A ramp predicts up to 32 adjacent entries. Each bit adds zero or
   one to the prediction. The generator verifies every reconstructed
   value, including the last partial block. */
typedef struct clarus_ramp {
    int16_t base, step;
    uint32_t add;
} clarus_ramp;

static inline int clarus_ramp_delta(int step, int i)
{
    /* Floor division by 256. The bias keeps the shift nonnegative
       for every int16_t step and i in 0..31. */
    return ((step * i + 1048576) >> 8) - 4096;
}

static inline int16_t clarus_ramp_at(const clarus_ramp *rows, int width, int index)
{
    const clarus_ramp *r = rows + index / width;
    int i = index % width;
    return (int16_t)(r->base + clarus_ramp_delta(r->step, i) + (int)((r->add >> i) & 1u));
}

extern const clarus_ramp clarus_decay_8k[];
extern const clarus_ramp clarus_cos_8k[];
extern const clarus_ramp clarus_decay_22k[];
extern const clarus_ramp clarus_cos_22k[];

/* The 11,025 Hz curves occur at even frequencies in the 22,050 Hz
   curves. The 8 kHz cosine needs shorter blocks near its extrema. */
static inline int16_t clarus_synth_decay(int rate, int bw)
{
    return rate == 0 ? clarus_ramp_at(clarus_decay_8k, 32, bw - 10)
                     : clarus_ramp_at(clarus_decay_22k, 32, 2 * bw - 10);
}

static inline int16_t clarus_synth_cos(int rate, int f)
{
    return rate == 0 ? clarus_ramp_at(clarus_cos_8k, 16, f - 10)
                     : clarus_ramp_at(clarus_cos_22k, 32, 2 * f - 20);
}

static inline int16_t clarus_wide_decay(int bw)
{
    return clarus_ramp_at(clarus_decay_22k, 32, bw - 10);
}

static inline int16_t clarus_wide_cos(int f)
{
    /* At 10..19 Hz the original rounded value 32768 has bit pattern
       0x8000. Preserve the signed value even at this discontinuity. */
    return f < 20 ? INT16_MIN : clarus_ramp_at(clarus_cos_22k, 32, f - 20);
}

#endif
