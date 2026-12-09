/*
 * model/vstate.h -- the voice state: active eight voice numbers, working parameters, and preset
 * / unit annotation resolution.
 *
 * Tracks instance defaults, relative and unit annotation conversions (`vb%, `vbhz, `vbst, `vfhz,
 * `vfst, `vswpm, etc.), speed-to-percentage conversion, and language-change state preservation.
 *
 * This state is internal to the engine: inline annotations update it without mutating caller-
 * visible API parameter getters. One clarus_voice_state applies per word (utt/utt.h); the engine
 * driver resolves all voice settings in stream order with clarus_vstate_apply before realising the
 * first word of a unit, voiding head-size pauses when a setting made no net change.
 *
 * Working numbers (`clarus_voice_state.work`) hold the derived parameters consumed by downstream
 * stages: `v_gender`, `v_head`, `v_range`, `v_breath`; `v_rough = floor(0.4 * roughness)`;
 * `v_speed = P`; volume split into `v_gain` and `v_volume` (<= 80: mult 100, gain
 * floor(1.25 * vol); > 80: gain 100, mult floor(100 + 8.5 * (vol - 80)); volume 0: gain 100, mult
 * 0 where silent); and `v_pitch` in tenths of a hertz scaled by CLARUS_VW_FRAC, derived from
 *     h(b) = 34.623492 + 4.891021 * e^(0.04371 * b),   v_pitch = round(10 * h(b) + 5)
 * (tabulated at build time alongside units/units.h). Later-lineage languages (`CLARUS_LF_LATER_LINEAGE`)
 * use their own higher-precision pitch table and fractional representation.
 *
 * Layer 4. Pure functions of their arguments.
 */
#ifndef CLARUS_VSTATE_H
#define CLARUS_VSTATE_H

#include "base/base.h"
#include "lang/langdata.h"
#include "utt/ctl.h"
#include "utt/utt.h"

/* Can the voice state be kept for the language? 0, or CLARUS_E_DATA if the pack lacks presets. */
int clarus_vstate_ready(const clarus_langdata *L);

/*
 * Initialises the "fresh" starting voice at rate_hz (8000 or 11025) before any settings are
 * delivered (pack/schema.h, clarus_pk_presets): preset 1, base set to in-text preset 1, and derived
 * working numbers filled. For `CLARUS_LF_LATER_LINEAGE` languages, `fresh` is set so the engine starts
 * from its fresh starting pitch until pitch or preset is explicitly applied (vstate.c).
 * Returns 0 or CLARUS_E_DATA.
 */
int clarus_vstate_init(const clarus_langdata *L, int32_t rate_hz, clarus_voice_state *out);

/*
 * Applies one voice setting: CLARUS_C_VOICE_PRESET, CLARUS_C_SPEED, CLARUS_C_PITCH, CLARUS_C_FLUCT,
 * CLARUS_C_VOLUME, CLARUS_C_GENDER, CLARUS_C_HEAD, CLARUS_C_ROUGH, CLARUS_C_BREATH, or CLARUS_C_RATE, in any form
 * (absolute, named, percent, hertz, semitone, words per minute, real-world). Recomputes working
 * numbers. Pitch or preset settings clear `fresh`; other settings preserve it.
 *
 * Returns 1 if any of the eight numbers or the rate changed, 0 if unchanged (closing settings
 * still close the stretch; unchanged head size produces no pause), or CLARUS_E_ARG for non-voice
 * control items.
 */
int clarus_vstate_apply(const clarus_langdata *L, clarus_voice_state *v, const clarus_ctl *c);

/*
 * Switches active language to L: preserves the eight voice settings and sample rate, reloads
 * `base` from L's corresponding in-text preset, recomputes working numbers under L, and clears
 * `fresh`. Returns 0 or CLARUS_E_DATA.
 */
int clarus_vstate_relang(const clarus_langdata *L, clarus_voice_state *v);

#endif /* CLARUS_VSTATE_H */
