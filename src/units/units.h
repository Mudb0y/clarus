/*
 * units/units.h -- ECI parameter and voice unit conversions as exact integer functions.
 *
 * Verified against the boundary and check values in tests/unit/t_units_*.c. The exponential
 * tables (hertz map and speed percentage) are generated at build time by tools/gen/gen_units.c
 * (docs/DESIGN.md) so every target embeds identical integer tables; every entry is well clear
 * of rounding boundaries across standard libm implementations.
 *
 * Layer 1. Pure functions; no state.
 */
#ifndef CLARUS_UNITS_H
#define CLARUS_UNITS_H

#include "base/base.h"

/* Voice-parameter indices (matching the unnamed enumeration in include/eci.h). */
enum {
    CLARUS_VP_GENDER = 0, CLARUS_VP_HEAD, CLARUS_VP_PITCH, CLARUS_VP_FLUCT,
    CLARUS_VP_ROUGH, CLARUS_VP_BREATH, CLARUS_VP_SPEED, CLARUS_VP_VOLUME, CLARUS_VP_N
};

/* True if `value` is in range for voice parameter `vparam` in engine units:
   gender 0..1, speed 0..250, the others 0..100. */
bool clarus_units_engine_ok(int vparam, int32_t value);

/* True if `value` is accepted in real-world units: pitch 40..422 Hz, speed
   70..1297 words per minute, volume 1..65535, gender 0..1, the others 1..100 (0 is refused). */
bool clarus_units_real_ok(int vparam, int32_t value);

/*
 * Engine value to real-world value for the three parameters with distinct units;
 * all other parameters map to themselves.
 *   speed   wpm(v)   = floor((14 v^2 + 1406 v + 70250 + 500) / 1000), v = 0..250
 *   volume  level(0) = 1; level(v) = 655 v for 1..99; level(100) = 65535
 *   pitch   hz(v)    = floor(34.623492 + 4.891021 e^(0.04371 v) + 0.5), v = 0..100 (tabulated)
 * Check values: speed 0 -> 70, 50 -> 176, 100 -> 351, 250 -> 1297; pitch 0 -> 40, 4 -> 40,
 * 5 -> 41, 25 -> 49, 50 -> 78, 65 -> 118, 75 -> 164, 81 -> 203, 93 -> 320, 100 -> 422.
 * `value` must satisfy clarus_units_engine_ok.
 */
int32_t clarus_units_to_real(int vparam, int32_t value);

/*
 * Real-world value to engine value: the largest v with f(v) <= t; if v is not the maximum and
 * f(v+1) - t is strictly smaller than t - f(v), then v+1. Ties round down; where multiple engine
 * values share one real-world value the largest is chosen (40 Hz -> 4).
 * `value` must satisfy clarus_units_real_ok.
 */
int32_t clarus_units_to_engine(int vparam, int32_t value);

/*
 * Integer speed percentage P: speed s (0..250) is made even toward 50,
 * k = 50 + trunc((s - 50) / 2), and P = round(100 e^((50 - k) / 25)) (tabulated for
 * k = 0..150). 100 at 50, 82 at 60, 67 at 70, 37 at 100, 272 at 0, 2 at 250; 49, 50 and 51 share
 * one speed. Durations scale as floor(d * P / 100) (base.h clarus_scale_pct).
 */
int32_t clarus_units_speed_pct(int32_t speed);

/*
 * Decode ECI parameter 5 sample rate into Hz: codes 0..6 map to 8000, 11025, 22050, 16000,
 * 32000, 44100, 48000; 8000 and integers 11025..48000 map directly. Invalid values (negative,
 * 7..7999, 8001..11024, above 48000) return -1. Used for both instance and default tables.
 */
int32_t clarus_units_rate_hz(int32_t param5);

/* The synthesiser's own rate for an output rate: 8000 for 8000, 11025 for everything else. */
static inline int32_t clarus_units_synth_rate(int32_t out_hz) { return out_hz == 8000 ? 8000 : 11025; }

/*
 * Tables generated at build time by tools/gen/gen_units.c for model/vstate.h and units.c.
 */
extern const int16_t clarus_units_hz[101];             /* interface hertz map                     */
extern const int16_t clarus_units_pct_tab[151];        /* speed scaling P by k                    */
extern const int16_t clarus_vs_ref_pitch[101];         /* base pitch R(b) in tenths of a hertz    */
extern const int32_t clarus_vs_ref_pitch_later[101];   /* later-lineage R(b), scaled by 10,000    */
extern const int32_t clarus_vs_note[121];              /* round(100 F(48 + j/10)): C3..C4 octave  */

#endif /* CLARUS_UNITS_H */
