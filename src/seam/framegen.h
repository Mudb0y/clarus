/*
 * seam/framegen.h -- language-independent request-to-frame generator.
 *
 * Verified directly by tests/unit/t_seam_vectors.c. State kept between requests: open flag,
 * next-frame timestamp p, and previous setup. Position p outlives a finished stretch (kept at t1
 * until the next stretch opens) so trailing mark timing in seam/marks.h sees the finished end.
 *
 * Layer 1.
 */
#ifndef CLARUS_FRAMEGEN_H
#define CLARUS_FRAMEGEN_H

#include "base/base.h"
#include "seam/frame.h"
#include "seam/track.h"

/* One request: a span of the stretch, whether it is the stretch's last, the frame period and the
   set-up. The set-up is copied by the generator; the pointer need not outlive the call. */
typedef struct clarus_request {
    clarus_ms           t0, t1;        /* [t0, t1) on the stretch's clock, whole ms                 */
    bool             final;         /* the last request of its stretch                           */
    int32_t          period_ms;     /* q: 5 for standard languages, 1 for later-lineage; 0 -> 5  */
    const clarus_setup *setup;
} clarus_request;

typedef enum clarus_fg_what {
    CLARUS_FG_OPEN,        /* a request arrived with no stretch open: one is opened under ev->setup;
                           p = t0. Emitted before any frame of the stretch.                      */
    CLARUS_FG_FRAME,       /* ev->frame holds 62 numbers for time ev->t; ev->setup is the set-up
                           the synthesiser is configured under when it is handed over, which
                           for a frame of a flush is the old one (its undriven values are the
                           new request's all the same: step 2 below). frame[CLARUS_P_UI] is q, or
                           t + q - h for the shortened last frame of a final request or flush.   */
    CLARUS_FG_HOLD,        /* hold-point event: a flush read track ev->track past its last point,
                           appending (ev->t, ev->value). Emitted after flush frames, before
                           CLARUS_FG_SETUP.                                                         */
    CLARUS_FG_SETUP,       /* the set-up changed inside the open stretch. The frames owed under the
                           old one have been emitted; ev->setup is the new one, ev->t the
                           changing request's t0, from which the frame grid now runs.            */
    CLARUS_FG_REQUEST,     /* the request proper begins under ev->setup: emitted once per request,
                           after OPEN or flush/HOLD/SETUP and before its own frames (even if it
                           yields none). ev->t is p. Engine volume updates happen here once per
                           request, never ahead of flush frames (docs/DESIGN.md).                */
    CLARUS_FG_FINISHED,    /* the frames of a final request have been emitted; no stretch is open   */
    CLARUS_FG_DROPPED      /* a degenerate request (below) arrived: nothing was produced and the
                           stretch is closed without finishing; no synthesiser call is issued    */
} clarus_fg_what;

typedef struct clarus_fg_event {
    clarus_fg_what      what;
    clarus_ms           t;
    const int32_t   *frame;         /* CLARUS_FG_FRAME: CLARUS_FRAME_N numbers, valid during the call  */
    const clarus_setup *setup;         /* the set-up in force for this event                        */
    int              track;         /* CLARUS_FG_HOLD                                               */
    int32_t          value;         /* CLARUS_FG_HOLD                                               */
} clarus_fg_event;

/* The sink receives every event in order. A non-zero return abandons the stretch: no further
   event is emitted, no stretch is open afterwards, and clarus_framegen_request returns
   CLARUS_E_CANCELLED (enabling per-frame cancellation checks). */
typedef int (*clarus_fg_sink)(void *ctx, const clarus_fg_event *ev);

typedef struct clarus_framegen clarus_framegen;

int  clarus_framegen_create(clarus_framegen **out, clarus_fg_sink sink, void *ctx);   /* 0 or CLARUS_E_NOMEM */
void clarus_framegen_destroy(clarus_framegen *g);                                  /* NULL allowed */

/*
 * Advance the frame generator for one request against `t`:
 *
 *  1. If no stretch is open, open one: p = r->t0, emit CLARUS_FG_OPEN.
 *  2. Else if r->setup differs from the previous setup (clarus_setup_equal), flush: emit frames
 *     at p, p+q, ... below r->t0 (last frame UI = t + q - t0 if t + q > t0); if any frame was
 *     emitted, append hold points (t0, held_value) for uncovered tracks and emit CLARUS_FG_HOLD;
 *     set p = t0; emit CLARUS_FG_SETUP. Flush frames execute under the old synthesiser setup while
 *     sourcing their 33 undriven konst[] slots from the incoming r->setup->konst[].
 *  3. Emit CLARUS_FG_REQUEST. Fix horizon h: r->t1 if final, else
 *     p + q * floor(max(0, min(t1, L_min) - p) / q).
 *  4. Emit frames at t = p + k*q < h, sourcing driven tracks from clarus_track_value and undriven
 *     slots from r->setup->konst[], with UI = q (or t + q - h if t + q > h). Set p = h.
 *  5. If r->final, emit CLARUS_FG_FINISHED; close stretch and keep p = t1.
 *
 * Normal event sequence: [OPEN] or [FRAME... HOLD... SETUP], REQUEST, FRAME..., [FINISHED].
 * Degenerate requests (t1 < t0, or final with t1 == t0) immediately emit CLARUS_FG_DROPPED, close
 * the stretch, and leave p unchanged; engine-driven segments are always >= 1 ms.
 *
 * Track lists are queried live on each request, so points appended behind hold points
 * (seam/track.h) take effect immediately.
 *
 * Returns 0, CLARUS_E_ARG, CLARUS_E_NOMEM, or CLARUS_E_CANCELLED.
 */
int clarus_framegen_request(clarus_framegen *g, clarus_tracks *t, const clarus_request *r);

/* Drops the open stretch, if any, without emitting anything, and sets p to 0. After a cancel. */
void clarus_framegen_abandon(clarus_framegen *g);

bool   clarus_framegen_is_open(const clarus_framegen *g);

/* p: generated frame end time on the clock of the open stretch, or the finished stretch's t1
   until the next CLARUS_FG_OPEN resets it to the new stretch's t0. 0 initially or after abandon. */
clarus_ms clarus_framegen_position(const clarus_framegen *g);

/* Samples emitted for a frame of period ui ms at rate_hz: floor(ui * rate_hz / 1000). */
static inline int32_t clarus_frame_samples(int32_t ui, int32_t rate_hz)
{
    return (int32_t)(((int64_t)ui * (int64_t)rate_hz) / 1000);
}

#endif /* CLARUS_FRAMEGEN_H */
