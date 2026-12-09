/*
 * levels/unit.h -- reconstruct pre-realisation clarus_stretch units from L2 report + L3 segment files.
 *
 * Stage C (model/realise.h) consumes a pre-realisation stretch (L2). Since L2 phoneme reports are
 * one string per utterance without stretch/pause boundaries while L3 segment files hold stretches,
 * words, phrases, voices, and pauses, this module aligns the parsed report (text/pron.h) word by
 * word with the segment file to reconstruct an CLARUS_CHK_TEXT stretch usable via clarus_force.unit
 * (engine/trace.h) without running any language module.
 *
 * Report-vs-word mismatches return CLARUS_E_DATA. Class-based exclusions (e.g. report-only symbols,
 * British centring diphthongs, trailing length marks) are filtered by stretch-level masks
 * (docs/DESIGN.md).
 *
 * Tools and tests only, like the rest of src/levels; never part of libeci.
 *
 * Layer 7 (tools).
 */
#ifndef CLARUS_LEVELS_UNIT_H
#define CLARUS_LEVELS_UNIT_H

#include <stdio.h>

#include "base/arena.h"
#include "base/base.h"
#include "lang/langdata.h"
#include "levels/levels.h"
#include "utt/utt.h"

typedef struct clarus_lv_unitsrc clarus_lv_unitsrc;

/* `sf` is a segment file being read (levels/levels.h); `report` holds the utterances' reports,
   one line for each utterance of the session, as the measurement tools join them. 0 or an error. */
int  clarus_lv_unit_open(clarus_lv_segfile *sf, FILE *report, clarus_lv_unitsrc **out);
void clarus_lv_unit_close(clarus_lv_unitsrc *us);

/* The next stretch. Returns 1 and *out (allocated in `a`), 0 at the end of the files, or a
   negative error. L must have an inventory: phonemes are looked up by their symbols. */
int  clarus_lv_unit_next(clarus_lv_unitsrc *us, const clarus_langdata *L, clarus_arena *a, clarus_stretch **out);

/* After CLARUS_E_DATA from clarus_lv_unit_next: which utterance and word, and why, as text. (A failure
   of the segment file itself is told by clarus_lv_segments_where.) */
const char *clarus_lv_unit_where(const clarus_lv_unitsrc *us);

#endif /* CLARUS_LEVELS_UNIT_H */
