/*
 * model/targets.h -- stage F: parameter targets for the 27 tracks other than pitch.
 *
 * Each segment's targets are determined from the phone, surrounding segments, stress, and settled
 * segment durations. For each populated track, the model yields a short ordered list of (time,
 * value) targets via shaped time forms (pack/clm.h) — typically two targets at transition end and
 * segment end, two-point millisecond steps on amplitude tracks (which may extend slightly past
 * segment end), or zero targets when a track is inactive for that sound.
 *
 * One tree per track maps the local feature vector (`CLARUS_FS_LOCAL`) to a pooled shape/value record,
 * evaluating up to tier 3 prosodic and tier 4 timing features (segments within the syllable, lead/
 * tail pieces, phrase edge/type, and word duration carry).
 *
 * Layer 4.
 */
#ifndef CLARUS_TARGETS_H
#define CLARUS_TARGETS_H

#include "base/base.h"
#include "lang/langdata.h"
#include "model/feat.h"
#include "utt/utt.h"

/* The most points one segment can append over all 27 tracks. A model that would exceed it is
   refused by clarus-datac. */
enum { CLARUS_TARGETS_MAX = 27 * 8 };

/* An interior (E - L) shorter than this collapses F1..F3 endpoints to their mean. */
enum { CLARUS_TARGETS_SHORT_INTERIOR = 16 };

/* Optional, before publishing a language to the engine. Unbound and
   noncanonical packs use ordinary name lookup. */
void clarus_targets_bind(clarus_langdata *L);

/* Can this stage run for the language? 0; CLARUS_E_NOSYS while unimplemented; CLARUS_E_DATA if the
   language's pack has no targets model. Asked once, when an engine is made. */
int clarus_targets_ready(const clarus_langdata *L);

/*
 * Computes the points segment `seg` appends, in track order (`CLARUS_T_*`). Each out[i] has track
 * (never CLARUS_T_F0), kind = CLARUS_PT_POINT, t, v and rule filled in. Within a track times are
 * non-decreasing and not earlier than that track's last point so far.
 *
 * Preconditions, which the engine driver guarantees: the segment's syllable has been timed
 * (clarus_dur_syllable), so every piece of every segment of the syllable is settled and so is the
 * lead of the first segment after it; a pause has been timed by clarus_dur_pause. An anchor beyond
 * that, or at the end of a lead that is not final, is unset and clamped to the horizon if reached
 * on an unseen feature combination.
 *
 * Values are adjusted for the segment's active voice via clarus_voice_adjust (model/voice.h). Where
 * the voice uses per-point voice codes (`clarus_voice_coded`) and the model has a "<track>.voice"
 * tree, that tree's record supplies voice codes (clarus_voice_code) instead of shared adjustment rules.
 * Voice working numbers are also included in CLARUS_FS_LOCAL tier-3 features.
 *
 * Anchors come from clarus_feat_anchors (model/feat.h). watch may be NULL.
 *
 * Returns the number of points, or CLARUS_E_STATE (segment not timed), CLARUS_E_LIMIT, CLARUS_E_DATA,
 * CLARUS_E_NOSYS.
 */
int clarus_targets_segment(const clarus_langdata *L, const clarus_stretch *s, uint32_t seg,
                        clarus_point *out, int cap, const clarus_feat_watch *watch);

/*
 * Computes unadjusted default-voice points (male, head size 50, roughness/breathiness 0, 11,025 Hz)
 * before voice adjustment; clarus_targets_segment builds on this step. Each point's rule encodes
 * (track << 24) | leaf_index. Never returns CLARUS_E_NOSYS from the voice layer.
 */
int clarus_targets_default(const clarus_langdata *L, const clarus_stretch *s, uint32_t seg,
                        clarus_point *out, int cap, const clarus_feat_watch *watch);

/* A forced run with somebody watching: hands the watch what clarus_targets_segment would have
   computed its points from, the feature vector and the anchors of segment `seg`, and computes
   no point. The driver calls it where it would have called clarus_targets_segment, before it
   appends the forced points. It evaluates no model and needs none. 0 or CLARUS_E_STATE. */
int clarus_targets_features(const clarus_langdata *L, const clarus_stretch *s, uint32_t seg,
                         const clarus_feat_watch *watch);

#endif /* CLARUS_TARGETS_H */
