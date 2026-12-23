/*
 * model/dur.h -- stage D: segment timing and durations.
 *
 * Assigns every segment its four piece durations in whole milliseconds (utt/utt.h clarus_seg): the
 * lead transition in one or two pieces (`fold` is the first piece when split), the phone's own
 * interior span, and `tail` (such as stop release). A pause has a closing lead and a silence span.
 * Segment duration is the sum of its pieces without frame rounding.
 *
 * Output classes:
 *   leads (lengths, splitting), tails, pause pieces   local context trees + speed percentage
 *   boundary pause nominal length (`pause_ms`)        `pause.nominal` tree over pause features
 *   segment interior span                             local base tree + prosodic modifier tree
 *   floors                                            speed-scaling minimum bounds per class
 *
 * Evaluation order matters because stage E anchors pitch targets to piece boundaries ahead and
 * syllable nucleus timing depends on the leads and coda spans within that syllable: syllables are
 * timed strictly in order, settling all syllable leads (plus the lookahead transition into the
 * following segment), then consonant interiors, then vowel nuclei.
 *
 * A split lead (`fold` > 0) represents a two-part transition (distinct from a folded /h/ onset);
 * when present, stage D divides the scaled lead into two parts. Separately, a word-initial sound
 * with an /h/ or double-h onset (CLARUS_ONSET_H / CLARUS_ONSET_HH) receives an initial lead alongside
 * the preceding syllable, and receives its full lengthened transition (marked CLARUS_SEG_LEAD_FINAL)
 * only once its own word/syllable is timed. Inside a word, folded /h/ leads are final immediately.
 *
 * Beyond the current stretch, durations depend only on word carry fields (`clarus_word` duration
 * carry in model/feat.h), with no cross-stretch hidden state retained here.
 *
 * Layer 4.
 */
#ifndef CLARUS_DUR_H
#define CLARUS_DUR_H

#include "base/base.h"
#include "lang/langdata.h"
#include "model/feat.h"
#include "utt/utt.h"

/* Has segment g an /h/ folded into its lead? Single /h/ (CLARUS_ONSET_H) and Finnish geminate /hh/
   (CLARUS_ONSET_HH) have no separate segment and sit in the following sound's lead; the lead stands
   outside the vowel nucleus, and a word-initial one is finalised when its own syllable is timed. */
static inline bool clarus_dur_h_folded(const clarus_seg *g)
{
    return g->onset == CLARUS_ONSET_H || g->onset == CLARUS_ONSET_HH;
}

/* A word-initial sound with an /h/ folded in: its lead, given with the syllable before, is not
   final until its own syllable is timed (utt.h CLARUS_SEG_LEAD_FINAL). */
static inline bool clarus_dur_lead_waits(const clarus_seg *g)
{
    return clarus_dur_h_folded(g) && (g->word_pos == CLARUS_POS_FIRST || g->word_pos == CLARUS_POS_ONLY);
}

/* Running state within one stretch. TIMING owns the members. */
typedef struct clarus_dur_state {
    clarus_ms   clock;             /* where the next segment starts                                   */
    uint32_t next_seg;          /* the first segment whose own span is not yet settled             */
    int32_t  spare[8];
} clarus_dur_state;

/* A stretch opens: clock 0. */
void clarus_dur_begin(clarus_dur_state *st);

/* Bind the output names once for the engine. Unbound callers and
   replacements of the timing model still work by name. */
void clarus_dur_bind(clarus_langdata *L);

/* Can this stage run for the language? 0; CLARUS_E_NOSYS while the module is a stub; CLARUS_E_DATA if
   the language's pack has no timing model. Asked once, when an engine is made. */
int clarus_dur_ready(const clarus_langdata *L);

/*
 * A forced run: where the lengths come from in place of the model (engine/trace.h,
 * clarus_force.timing, through the driver). With `given` the stage does everything below EXCEPT
 * evaluate its model: at each step, in the same order, it computes the step's feature vector
 * from the stretch as it then stands, hands it to the watch, takes the step's lengths from
 * `given` and writes them into the stretch, so that the next step's features see exactly the
 * pieces a free run would have had and no others. The state advances as in a free run.
 */
enum { CLARUS_DUR_LEAD = 1, CLARUS_DUR_ALL = 2 };     /* which lengths of a segment are wanted */

typedef struct clarus_dur_given {
    void *ctx;
    int (*lengths)(void *ctx, const clarus_stretch *s, uint32_t seg, int want,
                   clarus_ms *lead, clarus_ms *fold, clarus_ms *dur, clarus_ms *tail);
    /* May be NULL. Nominal length of boundary pause `seg` whose break holds CLARUS_MS_MODEL, queried
       at the point where a free run determines it (with the pause's lead). A forced run that
       matches free-run feature context leaves boundary pause nominal lengths at CLARUS_MS_MODEL until
       queried here, so earlier steps do not see the final pause length. When NULL with the break
       at CLARUS_MS_MODEL, the model supplies it as in a free run. */
    int (*nominal)(void *ctx, const clarus_stretch *s, uint32_t seg, int32_t *ms);
} clarus_dur_given;

/*
 * Settles syllable `syl`. Syllables are timed strictly in order, each when it is about to be
 * spoken:
 *   1. the leads. If the syllable's first segment has a lead that is set and not final (a
 *      word-initial sound with an /h/ folded in: above), it is lengthened and made final. Every
 *      other segment of the syllable that has no lead yet receives one (the first segment of a
 *      stretch has none; a segment inside the syllable gets it here): its length, and `fold`
 *      where the lead has two pieces. Then the lead of the first segment after the syllable, if
 *      the stretch has one: final, unless that segment begins a word and has an /h/ folded in,
 *      in which case it is the transition piece alone and stays provisional until this step of
 *      its own syllable. If that segment is a boundary pause whose length is still the model's
 *      to give (clarus_break.ms == CLARUS_MS_MODEL), its nominal length is given here, with its lead,
 *      so that the next two steps may read it as they may read the lead;
 *   2. the own spans of the syllable's consonants, each with its tail, in order;
 *   3. the own span of its nucleus, with its tail if it has one.
 * Then starts are counted from the running clock and CLARUS_SEG_DUR_SET is set on each segment.
 * The engine driver guarantees that the segment after the syllable has been realised: words are
 * realised two ahead of the one being spoken, and the pauses and the closing pause after the
 * last word with the last word (model/realise.h).
 *
 * What it may read is what exists by that order (model/feat.h, the horizon and tier 4): the
 * pieces of earlier syllables; at step 2 the leads of step 1; at step 3 those and the spans of
 * step 2; the symbolic context of later segments as far as they are realised; each word's carry
 * and the voice's working numbers. Never the durations of later syllables. Speed scaling and
 * floors are applied here.
 * given and watch may each be NULL (model/feat.h, clarus_feat_watch).
 * 0, CLARUS_E_STATE (out of order, or the segment after the syllable is not realised), CLARUS_E_DATA.
 */
int clarus_dur_syllable(const clarus_langdata *L, clarus_stretch *s, uint32_t syl, clarus_dur_state *st,
                     const clarus_dur_given *given, const clarus_feat_watch *watch);

/*
 * Settles pause segment `seg`, which must be the next segment not yet timed. Its lead is the
 * closing piece of the sound before it and has been settled with that sound's syllable (step 1
 * above); a pause that begins a stretch or follows another pause gets it here (pauses that meet
 * are separate segments: `One, `p300 two.` has a second pause with a lead of 1 ms). Its own
 * span is the silence. A boundary pause's nominal length is the model's output `pause.nominal`
 * over the pause feature set (what made the pause, the mark standing there, the fields of the
 * phrase it closes), written to the break: it is the `pause_ms` column, and a length is this
 * stage's to give (utt.h clarus_break.ms). It was given with the pause's lead if a syllable stands
 * before the pause; for a pause that begins a stretch or follows another it is given here. The silence is then the nominal length scaled by the speed percentage
 * of the voice of the last sound before the pause, with the floor an annotation pause has; a
 * `voice` pause has its own length. Then, as in step 1 above, the lead of the first segment
 * after the pause.
 * 0, CLARUS_E_STATE, CLARUS_E_DATA.
 */
int clarus_dur_pause(const clarus_langdata *L, clarus_stretch *s, uint32_t seg, clarus_dur_state *st,
                  const clarus_dur_given *given, const clarus_feat_watch *watch);

#endif /* CLARUS_DUR_H */
