/*
 * resample/wide.h -- companion 22,050 Hz synthesiser for wideband mode.
 *
 * When published parameter 32 (wideband) is active and the output rate exceeds 11,025 Hz, two
 * synthesisers process the same frames: the primary synthesiser (synth/synth.h) at 11,025 Hz, and
 * this companion at 22,050 Hz (invoked immediately before the primary with matching lifecycle and
 * call sequence). The mixer in resample/resample.h injects only the companion's high-frequency
 * band above roughly 5.4 kHz.
 *
 * Companion behaviour relative to a standard 22,050 Hz synthesiser:
 * frame lengths, pitch periods, and flutter phase are computed at 11,025 Hz and doubled so both
 * synthesisers share frame boundaries and glottal pulses; 8 formants are used (F6..F8 up to
 * 10,000 Hz, B6..B8 doubled); cascade output (voicing + aspiration, not frication) is boosted by
 * 6 dB; both noise sources pass through a 4th-order 8 kHz low-pass filter with unity gain;
 * resonators accumulate all three products before rounding once to nearest; and 4 extra bits are
 * retained below the output sample. The tilt filter is designed directly for 22,050 Hz (unity at
 * 300 Hz, TL dB down at 3 kHz).
 *
 * Layer 1.
 */
#ifndef CLARUS_WIDE_H
#define CLARUS_WIDE_H

#include "base/base.h"
#include "seam/frame.h"
#include "synth/synth.h"

typedef struct clarus_wide clarus_wide;

int  clarus_wide_create(clarus_wide **out);           /* 0 or CLARUS_E_NOMEM */
void clarus_wide_destroy(clarus_wide *w);             /* NULL allowed */

/* The settings are the first synthesiser's own (SR is 11025; the companion derives its own rate
   and its eight formants from them). 0 or CLARUS_E_ARG. */
int  clarus_wide_configure(clarus_wide *w, const clarus_synth_cfg *cfg);
void clarus_wide_set_volume(clarus_wide *w, int32_t percent);
int  clarus_wide_open(clarus_wide *w);                /* 0 or CLARUS_E_STATE */

/* One frame, the same 62 numbers the first synthesiser is about to be given. Writes 2 * N values
   at 22,050 Hz, N being clarus_synth_frame_len for the frame, in the units the mixer expects (one
   sixteenth of an output count). Returns 2 * N, or CLARUS_E_STATE, CLARUS_E_ARG, CLARUS_E_LIMIT exactly as
   clarus_synth_frame does. */
int  clarus_wide_frame(clarus_wide *w, const int32_t par[CLARUS_FRAME_N], int32_t *out, size_t cap);

int  clarus_wide_close(clarus_wide *w);               /* 0 or CLARUS_E_STATE */

#endif /* CLARUS_WIDE_H */
