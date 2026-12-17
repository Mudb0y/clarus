/*
 * resample/wide_tab.h -- the wideband synthesiser's 22,050 Hz tables, generated at build time by
 * tools/gen/gen_wide.c (which says how each is computed). Read by resample/wide.c only.
 *
 * Layer 1.
 */
#ifndef CLARUS_WIDE_TAB_H
#define CLARUS_WIDE_TAB_H

#include <stdint.h>

/* The tables' extents; tools/gen/gen_wide.c holds the same values, and the generated definitions
   are checked against these declarations when they are compiled. */
enum {
    CLARUS_WIDE_DECAY_MIN = 10,
    CLARUS_WIDE_DECAY_MAX = 8000,
    CLARUS_WIDE_DECAY_N   = CLARUS_WIDE_DECAY_MAX - CLARUS_WIDE_DECAY_MIN + 1,
    CLARUS_WIDE_COS_MIN   = 10,
    CLARUS_WIDE_COS_MAX   = 10000,
    CLARUS_WIDE_COS_N     = CLARUS_WIDE_COS_MAX - CLARUS_WIDE_COS_MIN + 1,
    CLARUS_WIDE_TILT_MAX  = 35
};

extern const int16_t clarus_wide_pow2_20[20];
extern const int16_t clarus_wide_decay[CLARUS_WIDE_DECAY_N];
extern const int16_t clarus_wide_cos[CLARUS_WIDE_COS_N];
extern const int16_t clarus_wide_tilt[CLARUS_WIDE_TILT_MAX + 1][3];
extern const int16_t clarus_wide_flutter_sine[51];
extern const int16_t clarus_wide_flutter_rate[3];
/* The two 8 kHz low-pass sections: b0, b1, b2, a1, a2. */
extern const int32_t clarus_wide_lowpass[2][5];

#endif
