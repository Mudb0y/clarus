/*
 * model/voice.h -- voice parameter mapping: from the eight voice settings and sample rate to
 * synthesiser setup, target adjustments, and pitch frame parameters.
 *
 * Shared arithmetic laws govern formant count, voice class, gains, dynamic setup constants,
 * volume scaling, head size scaling, 8 kHz frequency caps, bandwidth floors, source idle values,
 * whisper AV zeroing, reference pitch, and pitch frame computation. Language-specific voice data
 * (constant frame parameters, gender/whisper idle bandwidths & F4/F5, female formant remapping
 * bands, and whether volume 0 mutes) is read from the pack's compiled "voice" CLM section via
 * pack/clm.h closed forms.
 *
 * The outputs clarus_voice_ready checks for (all forms):
 *   konst             1 input: frame index of one of the 28 constant frame parameters -> value
 *   idle              2 inputs: (class 0..3, column 1..7) -> idle value. Classes: 0 male,
 *                     1 female, 2 small female, 3 female whisper. Columns 1..5 are idle
 *                     bandwidths B1..B5 (class 2 before B4's 1.6x scaling); columns 6..7 are
 *                     idle F4 and F5 for the class's gender
 *   remap1 .. remap5  1 input: female formant remap for F1..F5, applied after head size scaling
 *   vol0              0 inputs: volume multiplier at volume 0 (0 if silent at zero, else 100)
 *
 * Language-specific voice effects outside these shared laws (idle bandwidth tracking, female
 * source offsets, aspiration/frication compensation, female AV lowering, reduced-formant retargets,
 * and whisper AV point drops) are captured by the targets model (model/targets.h), which includes
 * voice working numbers in its features and optional per-point `<track>.voice` code trees.
 *
 * Lineage difference: languages flagged `CLARUS_LF_LATER_LINEAGE` evaluate volume > 80, G0
 * truncation, head-size percentage, male open quotient, and reference pitch using floating-point
 * formulas rather than fixed-point integer truncation; deliberate 16-bit fixed-point overflows in
 * legacy pitch/formant arithmetic are also avoided.
 *
 * Layer 4.
 */
#ifndef CLARUS_VOICE_H
#define CLARUS_VOICE_H

#include "base/base.h"
#include "lang/langdata.h"
#include "seam/frame.h"
#include "utt/utt.h"

/* Optional. Resolve repeated voice operations before publishing a
   language. Other layouts keep the general form interpreter. */
void clarus_voice_bind(clarus_langdata *L);

/* Can this module run for the language at all? 0, or CLARUS_E_DATA if the language's pack has no
   model "voice" or one that lacks an output named above. Asked when an engine is made. */
int clarus_voice_ready(const clarus_langdata *L);

/*
 * Computes the synthesiser setup for voice `v` and rate (`v->v`, `v->rate_hz`): the configure
 * settings, volume multiplier, and per-request constant frame positions. `prev`, if not NULL, is
 * the previous setup handed to the synthesiser: `B5F` remembers its previous value in 3-formant
 * and small-female configurations (starting at 0 when `prev` is NULL). Returns 0, CLARUS_E_ARG, or
 * CLARUS_E_DATA.
 */
int clarus_voice_setup_from(const clarus_langdata *L, const clarus_voice_state *v, const clarus_setup *prev,
                         clarus_setup *out);

/* clarus_voice_setup_from for a new instance (prev NULL). */
int clarus_voice_setup(const clarus_langdata *L, const clarus_voice_state *v, clarus_setup *out);

/*
 * Maps `n` default-voice points in `pts` to the target voice in place, returning the point count
 * (<= `cap`). Default voice is male, head size 50, roughness and breathiness 0, 11,025 Hz:
 *   F1..F5      head size scaling, female formant remapping (idle F4/F5 promoted to female idle),
 *               and 8 kHz frequency caps
 *   B1..B5      idle bandwidth substitution + bandwidth adjustment rules
 *   OQ TL AH DI idle source values substituted for the default idle values
 *   AV          zeroed at breathiness 100
 * CLARUS_T_F0 is not handled here (handled by stage E via pitch frame below).
 * Returns point count, CLARUS_E_ARG, CLARUS_E_DATA, or CLARUS_E_LIMIT (n > cap).
 */
int clarus_voice_adjust(const clarus_langdata *L, const clarus_voice_state *v, clarus_point *pts, int n, int cap);

/*
 * Voice codes: per-point language-specific voice adjustments from the targets model
 * (`<track>.voice` outputs in model/targets.h). Encoded as (form | flags << 4), `k`, and `c` over
 * default-voice value `d`:
 *   CLARUS_VC_KEEP   d                                    (no idle value substitution)
 *   CLARUS_VC_ABS    k, replacing d
 *   CLARUS_VC_LIN    max(0, B + k + tdiv(c * T, 40)), where B is d, or with CLARUS_VC_IDLE_BASE the
 *                 voice's idle value of the track (8.1, 8.2, 8.4 for OQ, TL, AH and DI, a small
 *                 female voice's 18 on TL and a female voice's 8,000 Hz factor included; 7.1 for
 *                 B1..B5; the gender's idle F4 and F5, 6.2), and T is the gender's idle tilt
 *                 without offsets (tdiv(35 y, 100) male, tdiv(36 y, 100) female, the latter times
 *                 0.8 at 8,000 Hz as 8.2 says). c from -60 to 60: a negative c is the compensation
 *                 of 8.2, an own aspiration or frication level falling as the tilt rises.
 *                 Flags: CLARUS_VC_IDLE_11K, the idle value without the 8,000 Hz factor;
 *                 CLARUS_VC_IDLE_ZERO, 0 wherever the idle value is 0 (a female offset rides on the
 *                 idle value and is not there without it: 8.2's "floor"); CLARUS_VC_TILT_11K, T
 *                 without the 8,000 Hz factor; CLARUS_VC_IDLE_LOW, 0 wherever the idle value is
 *                 below 10 (a female offset on the aspiration is not there while the idle level is
 *                 small: at breathiness 10 at either rate, and at 20 at 8,000 Hz, where the idle
 *                 level is 8).
 *                 CLARUS_VC_IDLE_OWN, with CLARUS_VC_IDLE_BASE: c wherever the idle value is 0, and
 *                 max(0, B + k) elsewhere, with no tilt term (a target of the sound's own that
 *                 holds only while the idle value is nought: 8.2's last kind of row);
 *                 CLARUS_VC_FLOOR, with CLARUS_VC_IDLE_BASE: max(c, B + k), and c wherever the idle
 *                 value is 0, with no tilt term (a female aspiration offset with a floor, 8.2: the
 *                 floor stands where the idle level is 0 whatever the offset).
 *                 For F4 and F5 the base is the gender's idle value; with CLARUS_VC_UNMAPPED a
 *                 formant point takes head size and the caps but not the female remap, and F4 and
 *                 F5 no more than the gender's idle value (the pair of upper formants the 8,000 Hz
 *                 rate gives the alveolar obstruents: a female voice of head size 45 writes 4600
 *                 there, of 56 4462, of 70 4140).
 *   CLARUS_VC_THIRD  a third of the voice's idle value (8.1: a glottalised onset's OQ)
 *   CLARUS_VC_BREATH d while the gender's idle tilt at 11,025 Hz is 0, and d + k + tdiv(I + c, 10)
 *                 above it, I the voice's idle value of the track (as CLARUS_VC_LIN's base, with
 *                 CLARUS_VC_IDLE_11K): an own level that follows a tenth of the voice's level of
 *                 the track (the breath before a pause, 35 in the default voice, under any
 *                 breathiness above 2, either gender and either rate).
 * and then, on whatever value that gave: for F1..F5 head size, the remap and the caps (6.1 to
 * 6.3), for B1..B5 the rows of 7.2; other tracks as they are.
 *
 * The forms govern voice-specific target adjustments: an own aspiration
 * level falling as d - tdiv(24 T, 40) with the same c for both genders (and in quarters of that
 * step at 8,000 Hz and in a small female voice), a female tilt or aspiration as max(0, idle + k), a
 * voiced fricative's tilt at 8,000 Hz as idle + tdiv(8 T, 40) with T the tilt of 11,025.
 */
enum { CLARUS_VC_KEEP = 0, CLARUS_VC_ABS, CLARUS_VC_LIN, CLARUS_VC_THIRD, CLARUS_VC_BREATH, CLARUS_VC_N };
enum { CLARUS_VC_IDLE_BASE = 1, CLARUS_VC_IDLE_11K = 2, CLARUS_VC_IDLE_ZERO = 4, CLARUS_VC_TILT_11K = 8,
       CLARUS_VC_IDLE_LOW = 16, CLARUS_VC_UNMAPPED = 32, CLARUS_VC_IDLE_OWN = 64, CLARUS_VC_FLOOR = 128 };

/* Does the voice ask for codes at all: a female voice, or roughness or breathiness above 0? Every
   other voice differs from the default one only by the shared laws. */
bool clarus_voice_coded(const clarus_voice_state *v);

/* The value under voice v of a default-voice point of `track` (an clarus_track_id) of value d, by
   the code (form, k, c). 0 and *out; CLARUS_E_ARG (an unknown form, a voice out of range, an idle
   value asked of a track that has none) or CLARUS_E_DATA. */
int clarus_voice_code(const clarus_langdata *L, const clarus_voice_state *v, int track, int form,
                   int32_t k, int32_t c, int32_t d, int32_t *out);

/* ---- pitch ----------------------------------------------------------------------------------- */

/* Computes reference pitch R(b) in tenths of a hertz for baseline b (0..100):
   round(351.1128 + 48.8990 * 2^(0.063064 * b)) normally, or floor(351.1024 + 48.8976 * 2^(0.0631 * b))
   for CLARUS_LF_LATER_LINEAGE. Returns CLARUS_E_ARG outside 0..100. */
int clarus_voice_ref_pitch(const clarus_langdata *L, int b);

/* Phrase pitch window and floor parameters for baseline b and fluctuation f (0..100). */
typedef struct clarus_voice_pitch {
    int32_t R;          /* reference pitch                                          */
    int32_t W;          /* window: tdiv(f * R, 100)                                  */
    int32_t B0;         /* floor at the start of a phrase: R - tdiv(9 * W, 10)       */
    int32_t Fmin;       /* lower limit: tdiv(R, 2)                                   */
} clarus_voice_pitch;

/* 0 or CLARUS_E_ARG. The standard-lineage whole-number frame; a later-lineage language gets the same
   values with its own R (its real-number frame, 4.4, is the pitch stage's to build on R). */
int clarus_voice_pitch_frame(const clarus_langdata *L, int b, int f, clarus_voice_pitch *out);

/*
 * The value of a pitch target of height h (a whole percentage, may be negative or above 100) that
 * belongs to syllable x (from 0) of an intonational phrase of n syllables (n >= 1), 4.2 and 4.3:
 * max(Fmin, B(x) + tdiv(h * W, 100)), where B(x) is the floor after the declination of the phrase.
 * Standard-lineage languages only. CLARUS_E_ARG for an x or n out of range.
 */
int clarus_voice_pitch_target(const clarus_voice_pitch *p, int h, int x, int n);

#endif /* CLARUS_VOICE_H */
