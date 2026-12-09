/*
 * engine/trace.h -- stage taps and forced-input hooks for developer tools and tests.
 *
 * The engine exposes eight pipeline observation points (taps) and allows any upstream stage to be
 * replaced by forced inputs read from level files (forces), isolating individual stages during
 * testing without duplicating the driver schedule.
 *
 * Both structs hold plain function pointers (NULL in normal library usage; an inactive hook adds
 * one predictable branch per call site). For tools and tests only; never included by src/eci.
 *
 * Layer 6.
 */
#ifndef CLARUS_TRACE_H
#define CLARUS_TRACE_H

#include "base/base.h"
#include "lang/langdata.h"
#include "model/dur.h"
#include "seam/frame.h"
#include "seam/marks.h"
#include "utt/utt.h"

/* Synthesiser operations, as the frame file names them. */
typedef enum clarus_synth_op {
    CLARUS_OP_CREATE = 0, CLARUS_OP_CONFIGURE, CLARUS_OP_VOLUME, CLARUS_OP_OPEN, CLARUS_OP_FRAME, CLARUS_OP_CLOSE
} clarus_synth_op;

/* Called by the engine as each level's rows come into being. Any member may be NULL. */
typedef struct clarus_tap {
    void *ctx;

    /* L1: the items stage A made of one piece of text or one control item. */
    void (*items)(void *ctx, const clarus_item *item, size_t n, const uint8_t *text);

    /* L2 and L3 (symbolic): a unit as its language handed it over and the driver completed it
       (voices resolved, head-size breaks settled, the carry set), before anything is realised. */
    void (*unit)(void *ctx, const clarus_langdata *L, const clarus_stretch *s);

    /* L2: the report text of a unit, when phoneme output is wanted. */
    void (*report)(void *ctx, const uint8_t *text, size_t n);

    /* L3 + L4: a segment, immediately before its request. Everything about it and to its left is
       final. first_frame and nframes are filled in by a second call after the request with `after`
       true (0 initially). The second calls occur in segment order once the stretch completes,
       because frames lag requests; frames are counted within [start, start + dur) over the run. */
    void (*segment)(void *ctx, const clarus_langdata *L, const clarus_stretch *s, uint32_t seg,
                    bool after, uint32_t first_frame, uint32_t nframes);

    /* L5: a point appended to a track (p->kind says point, hold or refused). */
    void (*point)(void *ctx, const clarus_stretch *s, const clarus_point *p);

    /* The request itself and whether it flushed. */
    void (*request)(void *ctx, const clarus_stretch *s, uint32_t seg, clarus_ms t0, clarus_ms t1,
                    bool final, bool flushed);

    /* L6: every call made to the synthesiser, in order. setup is the set-up in force (CONFIGURE,
       VOLUME); frame the 62 numbers and t its time on the stretch's clock (FRAME); delivered the
       number of samples the synthesiser delivered for it. */
    void (*synth)(void *ctx, clarus_synth_op op, const clarus_setup *setup, const int32_t *frame,
                  clarus_ms t, uint32_t delivered);

    /* L7: the synthesiser's 32-bit output, before the reduction to sixteen bits and before any
       rate conversion. */
    void (*raw)(void *ctx, const int32_t *samples, size_t n);

    /* A mark as it is placed (with the rule's E and G) and as it falls due (at sample N). */
    void (*mark)(void *ctx, const clarus_mark *m, bool due, clarus_ms E, clarus_ms G, int64_t N);

    /* A feature vector at the exact moment and horizon a stage computes it: `set` is the schema
       set (model/feat_schema.h), `item` is the phone/segment/syllable index, vec[0..n) are the
       values. Forced stages invoke their observe hooks before accepting forced data so forced and
       free runs emit identical vectors (verified by tests/unit/t_engine_featreplay.c). */
    void (*features)(void *ctx, const clarus_stretch *s, int set, uint32_t item,
                     const int32_t *vec, int n);
} clarus_tap;

/*
 * Each member returns 1 if it supplied the stage's output, 0 to let the stage run, or a negative
 * error. Any member may be NULL. A forced run does not change the driver: only the body of the
 * forced stage is replaced. A stage that is forced is not asked whether it is ready when the
 * engine is made (engine/engine.h), so a forced run needs nothing of that stage: not its code,
 * not its model, not a language.
 *
 * WHAT A FORCE MUST PRESERVE is stage horizon: a stretch loaded from a trace file is already
 * complete, whereas a free run only knows words k..k+2, current syllable pieces, and the lead
 * immediately after. Forced runs must not leak future knowledge into feature extraction or
 * time-anchor checks, so:
 *   - with a forced plan the driver counts words as realised by the free-run rule (two ahead of
 *     the word being spoken; the closing pause with the last word), whatever the stretch holds,
 *     and the extractor treats a segment of a word beyond that count as not yet there
 *     (model/feat.h);
 *   - forced timing is asked for when the stage would have settled it, a syllable and the lead
 *     after it at a time, and a forced lead is final by the free run's rule (utt.h
 *     CLARUS_SEG_LEAD_FINAL): never "all final". With a forced plan and no `timing` hook the
 *     plan's own lengths are the given ones, entered by the same schedule;
 *   - forced points are appended where the stage would have appended them, and a stage with
 *     state is shown them, so that its state is what its own output would have left it
 *     (clarus_pitch_observe and its like: the fit is teacher-forced, and says so).
 *
 * SESSIONS OF SEVERAL UTTERANCES. `unit` and `plan` are asked for the stretches of one utterance
 * at a time: utterance `utt` counts the commits made on the engine, from 1, and is the `utt`
 * column of the files. Each clarus_engine_commit takes up the stretches of the next utterance and
 * the tool makes the settings changes that stood between two utterances of the session with
 * clarus_engine_put_ctl between two commits, as a caller would.
 */
typedef struct clarus_force {
    void *ctx;

    /* Replaces text analysis (stage B) only: supplies the next stretch of utterance `utt` as
       CLARUS_CHK_TEXT (phrases, words, syllables, phones, breaks), e.g. via levels/unit.h
       clarus_lv_unit_next, after which native realisation runs. Returns 0 at end of utterance.
       Overridden if `plan` is also set. */
    int (*unit)(void *ctx, uint32_t utt, clarus_arena *a, clarus_stretch **out);

    /* Replaces text analysis and realisation (stages B and C): supplies the next stretch of
       utterance `utt` with its phrases, words, syllables and segments (CLARUS_CHK_PLAN), as read
       from a segment file. Returns 0 when the utterance has no further stretch. The engine then
       speaks it as if a language had produced it; put_text is called with empty text and each
       commit ends one utterance. */
    int (*plan)(void *ctx, uint32_t utt, clarus_arena *a, clarus_stretch **out);

    /* Replaces stage C for word `word` (or trailing pauses when `word == s->nword`) on a stretch
       produced by text analysis, appending segments from a segment file. Requires matching pause
       counts before the word (stopping with CLARUS_E_DATA otherwise). */
    int (*realise)(void *ctx, clarus_stretch *s, uint32_t word);

    /* With `unit` or `plan`: the voice state in force for word `word` of the stretch, in place of
       resolving it from control items, which a stretch read from a file does not have. The
       working numbers come from the segment file's voice columns. Without this hook a forced
       stretch is spoken in the voice the engine is in. */
    int (*voice)(void *ctx, const clarus_stretch *s, uint32_t word, clarus_voice_state *out);

    /* With `unit` or `plan`: marks to place before segment `seg` (`seg == s->nseg` after the
       last request), in order; *n may be 0. Uses session character counts vs segment `chars`
       (and cross-checks against event files when supplied, stopping on mismatch). */
    int (*marks)(void *ctx, const clarus_stretch *s, uint32_t seg, clarus_ctl *out, int cap, int *n);
    /* (With s NULL and seg 0: the marks of the utterance in hand that stand after everything it
       requested, asked once when its last stretch has been spoken, or when it had none. They
       fall where the last stretch ended; in an utterance with no stretch, at sample 0.) */

    /* With `unit` or `plan`, and phoneme indices on (CLARUS_C_WANT_PHONEMES): whether the phoneme
       mark placed before segment `seg` emits a 24-byte ECI phoneme callback record `rec[0..24)`
       (1 = audible reply, 0 = silent cut, <0 = error). Defaults to language inventory CLARUS_SNF_REPLY
       (closing pause emits 0xA4) when unset. */
    int (*reply)(void *ctx, const clarus_stretch *s, uint32_t seg, uint8_t rec[24]);

    /* With `plan`: synthesiser frame period in ms (0 selects language default: 1 ms later-lineage,
       5 ms standard). */
    int32_t period_ms;

    /* Replaces stage D for one segment: the four lengths of utt.h clarus_seg, as the segment file's
       `pieces` column gives them. The driver asks when the stage would have settled the piece
       concerned and decides finality itself (above); the hook only supplies numbers. `want` says
       which: CLARUS_DUR_LEAD (lead and fold only: the segment after the syllable in hand) or
       CLARUS_DUR_ALL (model/dur.h, whose clarus_dur_given this hook is wrapped in when the stage is
       written and somebody watches its features). */
    int (*timing)(void *ctx, const clarus_stretch *s, uint32_t seg, int want,
                  clarus_ms *lead, clarus_ms *fold, clarus_ms *dur, clarus_ms *tail);

    /* Replaces stage E: the F0 points to append before segment `seg` is requested (those whose
       `seg` column names it), in order. Returns 1 and the count in *n (which may be 0). */
    int (*f0)(void *ctx, const clarus_stretch *s, uint32_t seg, clarus_point *out, int cap, int *n);

    /* Replaces stage F: the points of the other 27 tracks to append before segment `seg` is
       requested. */
    int (*targets)(void *ctx, const clarus_stretch *s, uint32_t seg, clarus_point *out, int cap, int *n);

    /* Optional per-segment setup override (configure/volume/konst). Leaving this NULL uses the
       engine's native voice setup and `flush` boundaries even when upstream stages are forced. */
    int (*setup)(void *ctx, const clarus_stretch *s, uint32_t seg, clarus_setup *out);

    /* With `plan`: bitmap of CLARUS_FREE_* stages to execute natively despite forced plan inputs
       (e.g. CLARUS_FREE_TIMING clears plan lengths/boundary pauses and runs stage D natively). */
    unsigned free;
} clarus_force;

enum { CLARUS_FREE_TIMING = 1u << 0 };

#endif /* CLARUS_TRACE_H */

