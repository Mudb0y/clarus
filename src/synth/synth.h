/*
 * synth/synth.h -- integer cascade/parallel formant synthesiser: frames in, 32-bit samples out.
 *
 * Pure function of the sequence of operations invoked on an instance: create; configure;
 * set_volume; open; frame...; close.
 *
 * OPERATIONS AND STATE
 *
 *   create      all state zeroed: unconfigured, closed, volume 0 (delivering silence until set).
 *   configure   stores the nine settings and selects rate tables; seeds both noise generators to
 *               RS (sign-extended 16-bit) and resets pitch phase error to 0. Closes an open
 *               synthesiser; leaves other state untouched.
 *   set_volume  stores the output percentage multiplier; applies to all subsequent samples.
 *               Allowed in any state.
 *   open        begins a frame run. Clears per-run state: all 21 filter sections (alive = 0, ramp
 *               count = 0, both memories = 0, previous frequency pf = 0), both activity timers,
 *               pending glottal-period remainder, delivered sample count since open, and
 *               diplophonia alternation state.
 *   frame       synthesises one 62-number frame and writes N 32-bit samples (below).
 *   close       marks the synthesiser closed without altering state (next open resets per-run state).
 *
 * STATE PERSISTING ACROSS close AND open (until next configure):
 *   - both noise generator PRNG states (aspiration and frication): since the engine configures only
 *     when settings change, noise carries cleanly across utterances;
 *   - pitch phase error (also cleared by unvoiced stretches);
 *   - pulse amplitudes, bypass gain, and tilt filter coefficients (recomputed before use; tilt
 *     stays off after open until first voiced source update);
 *   - configured settings and volume.
 * No global mutable state exists between instances; lookup tables are generated at build time by
 * tools/gen/gen_synth.c as shared const arrays.
 *
 * DOMAIN
 *
 *   settings    SR 8000 or 11025; NF 1..8; RS -32768..32767; time_scale 0..100000; GV, GH, GF
 *               and G0 within +-100000; OS any value (0 normal, non-zero outputs voicing source
 *               after tilt filter only).
 *   frame       UI >= 0 with UI * time_scale * SR <= 2^31 - 1; F0 = 0 or 20..10000; OQ 0..100;
 *               DI 0..100; TL >= 0; FL 0..32767, forced to 0 after > 821,217 samples since open;
 *               AV, AH, AF, AB and A1F..A8F within +-100000; any int32 frequency/bandwidth (clamped
 *               internally) and ignored slots.
 *
 * Invalid arguments are handled safely without undefined behaviour:
 *   - configure rejects out-of-domain settings with CLARUS_E_ARG and leaves state unchanged;
 *   - frame clamps out-of-domain parameters cleanly (UI < 0 -> 0; F0 < 0 -> 0, 1..19 -> 20,
 *     > 10000 -> 10000; OQ and DI to 0..100; TL < 0 -> 0; FL to 0..32767, or 0 past 821,217
 *     samples since open; amplitudes to +-100000). Callers needing strict validation can check
 *     with clarus_synth_frame_check.
 *
 * Layer 1. Knows only frames and settings. Internal primitives (Q, QDIV, LIN, RES, period
 * arithmetic, and generated tables) live in synth/synth_int.h for src/synth and unit tests.
 */
#ifndef CLARUS_SYNTH_H
#define CLARUS_SYNTH_H

#include "base/base.h"
#include "seam/frame.h"

/* The nine settings accepted by configure (in frame-file header order). */
typedef struct clarus_synth_cfg {
    int32_t SR;             /* sample rate, Hz: 8000 or 11025                                  */
    int32_t NF;             /* number of formants, 1..8: C1..C_NF and P1..P_NF exist           */
    int32_t RS;             /* noise seed, -32768..32767; 8 by default                         */
    int32_t GV, GH, GF;     /* gains of voicing, aspiration and frication, dB                  */
    int32_t G0;             /* overall gain, dB, added to all three                            */
    int32_t OS;             /* output selector; 0 normal, non-zero voicing only                */
    int32_t time_scale;     /* frame length multiplier, per cent; 100 nominal                  */
} clarus_synth_cfg;

/* The nine settings of a set-up, as configure takes them. */
static inline clarus_synth_cfg clarus_synth_cfg_of(const clarus_setup *su)
{
    clarus_synth_cfg c = { su->SR, su->NF, su->RS, su->GV, su->GH, su->GF, su->G0, su->OS, su->time_scale };
    return c;
}

/* True if all nine settings are equal. */
static inline bool clarus_synth_cfg_equal(const clarus_synth_cfg *a, const clarus_synth_cfg *b)
{
    return a->SR == b->SR && a->NF == b->NF && a->RS == b->RS && a->GV == b->GV && a->GH == b->GH &&
           a->GF == b->GF && a->G0 == b->G0 && a->OS == b->OS && a->time_scale == b->time_scale;
}

/* Maximum sub-block length within a frame. Activity timers and tilt update counters track
   block boundaries internally, while the API delivers the complete frame's samples at once. */
enum { CLARUS_SYNTH_BLOCK = 200 };

/* Instance lifetime. No global mutable state: two synthesisers never influence each other. */
typedef struct clarus_synth clarus_synth;

/* create. 0 or CLARUS_E_NOMEM. Allocates everything the synthesiser will ever need: no other
   operation allocates. */
int  clarus_synth_create(clarus_synth **out);
void clarus_synth_destroy(clarus_synth *s);       /* NULL allowed */

/* 0 if cfg lies in the domain above, else CLARUS_E_ARG. */
int  clarus_synth_cfg_check(const clarus_synth_cfg *cfg);

/* configure. 0, or CLARUS_E_ARG for settings outside the domain (nothing changes, an open
   synthesiser stays open). */
int  clarus_synth_configure(clarus_synth *s, const clarus_synth_cfg *cfg);

/* set_volume. Any int32 value is accepted (typical range -150 to 300). */
void clarus_synth_set_volume(clarus_synth *s, int32_t percent);

/* open. 0, or CLARUS_E_STATE if not configured or already open (no state changes on refusal). */
int  clarus_synth_open(clarus_synth *s);

/* True between a successful open and the next close or configure. */
bool clarus_synth_is_open(const clarus_synth *s);

/* Sample count produced by a frame of period ui ms under cfg:
   trunc(ui * time_scale * SR / 100000); 0 for ui < 0. Product must fit signed 31 bits. */
static inline int32_t clarus_synth_frame_len(const clarus_synth_cfg *cfg, int32_t ui)
{
    if (ui < 0)
        return 0;
    return (int32_t)clarus_sdiv64((int64_t)ui * (int64_t)cfg->time_scale * (int64_t)cfg->SR, 100000);
}

/*
 * 0 if the frame lies in the domain above under cfg, with `delivered` samples delivered since
 * open (it matters to FL alone; pass 0 where that is not known); else CLARUS_E_ARG, and *pos, if
 * not NULL, receives the first position that does not.
 */
int  clarus_synth_frame_check(const clarus_synth_cfg *cfg, const int32_t par[CLARUS_FRAME_N],
                           int64_t delivered, int *pos);

/*
 * frame. Synthesises one frame and writes N = clarus_synth_frame_len(cfg, par[CLARUS_P_UI]) signed
 * 32-bit post-volume samples (before 16-bit reduction) to out[0..N). Even with N = 0, per-frame
 * setup still runs. Returns N, or:
 *   CLARUS_E_STATE  the synthesiser is not open (state unchanged).
 *   CLARUS_E_ARG    UI * time_scale * SR overflows 31 bits (state unchanged).
 *   CLARUS_E_LIMIT  cap < N (state unchanged).
 * Clamped out-of-domain parameters do not return an error; see DOMAIN above.
 *
 * Reduction to 16 bits is performed by the caller: native rates take clarus_wrap16 (low 16 bits
 * wrapped, not clipped), while resampled rates consume the full 32-bit stream directly.
 */
int  clarus_synth_frame(clarus_synth *s, const int32_t par[CLARUS_FRAME_N], int32_t *out, size_t cap);

/* close. 0, or CLARUS_E_STATE if the synthesiser is not open. */
int  clarus_synth_close(clarus_synth *s);

#endif /* CLARUS_SYNTH_H */
