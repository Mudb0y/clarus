/*
 * clarus-feat -- feature extraction wrapper around clarus-stage (docs/DESIGN.md).
 *
 *     clarus-feat -L TAG --force L3=SEGMENTS --force L5=STREAMS [--force L6=FRAMES]
 *              [--force L2=REPORT] [--emit features=FILE]
 *
 * Runs the engine on forced intermediate stage files (engine/trace.h: segment plan and timing,
 * stream points, and frame setup from the frame file or voice module) and enables the feature
 * tap to print one row per feature vector in the runtime state expected by each stage
 * (model/feat.h): stage D vectors via clarus_dur_given, stage E via clarus_pitch_observe, and stage F
 * via clarus_targets_features, with segment anchors. Stage C vectors are per phone and require the
 * stretch before realisation: with --force L2 (a unit report), the run starts from levels/unit.h
 * units, runs realisation, and emits the realise feature set while later stages run free.
 *
 * Rows go to standard output (or the --emit features= file), under a schema header per set
 * (model/feat_schema.h):
 *
 *     SET  utt  stretch  item  value...
 *
 * where SET is a set name or "anchors", utt and stretch count from 1 and 0 across the run, and
 * item is the run-wide segment index for segment sets and anchors, or the phone/syllable index
 * within the stretch for realise and pitch sets. Implemented via clarus-stage.c with CLARUS_STAGE_FEATURES.
 *
 * Not installed.
 */
#define CLARUS_STAGE_FEATURES 1
#include "clarus-stage.c"
