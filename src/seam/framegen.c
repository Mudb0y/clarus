/*
 * seam/framegen.c -- request-to-frame generator (contract in seam/framegen.h).
 *
 * Times are held in 32 bits and stepped in 64 to prevent signed overflow. Only flush hold points
 * allocate after clarus_framegen_create (stored in the track store).
 *
 * CLARUS_SEAM_PLANT: compile-time fault-injection switch (-DCLARUS_SEAM_PLANT=N) to verify seam tests:
 *   3  omit hold points on flush;
 *   4  set shortened last-frame period to remainder r rather than q - r;
 *   7  use old setup constants instead of new request constants on flush frames.
 */
#include <stdlib.h>

#include "seam/framegen.h"
#include "seam/track_int.h"

#ifndef CLARUS_SEAM_PLANT
#define CLARUS_SEAM_PLANT 0
#endif

enum { CLARUS_FG_DEFAULT_PERIOD = 5 };     /* fallback frame period when request gives 0 ms */

struct clarus_framegen {
    clarus_fg_sink sink;
    void       *ctx;
    bool        open;                   /* a stretch is open                                    */
    clarus_ms      p;                      /* the time of the next frame owed                      */
    clarus_setup   setup;                  /* the set-up of the request before, while open         */
};

int clarus_framegen_create(clarus_framegen **out, clarus_fg_sink sink, void *ctx)
{
    if (out == NULL)
        return CLARUS_E_ARG;
    *out = calloc(1, sizeof **out);
    if (*out == NULL)
        return CLARUS_E_NOMEM;
    (*out)->sink = sink;
    (*out)->ctx = ctx;
    return 0;
}

void clarus_framegen_destroy(clarus_framegen *g)
{
    free(g);
}

void clarus_framegen_abandon(clarus_framegen *g)
{
    if (g == NULL)
        return;
    g->open = false;
    g->p = 0;
}

bool clarus_framegen_is_open(const clarus_framegen *g)
{
    return g != NULL && g->open;
}

clarus_ms clarus_framegen_position(const clarus_framegen *g)
{
    return g != NULL ? g->p : 0;
}

/* Hands one event to the sink. A sink that answers non-zero abandons the stretch. */
static int emit(clarus_framegen *g, const clarus_setup *su, clarus_fg_what what, clarus_ms t,
                const int32_t *frame, int track, int32_t value)
{
    clarus_fg_event ev;

    ev.what = what;
    ev.t = t;
    ev.frame = frame;
    ev.setup = su;
    ev.track = track;
    ev.value = value;
    if (g->sink != NULL && g->sink(g->ctx, &ev) != 0) {
        g->open = false;
        return CLARUS_E_CANCELLED;
    }
    return 0;
}

/*
 * Emits the frames at p, p + q, ... that lie before h, reading the tracks as they stand and
 * taking the undriven positions from konst[]. The event names the generator's active setup,
 * which is what the synthesiser is configured for. A frame that would run past h has its period
 * field set to t + q - h. p is unchanged. *last receives the last emitted frame time, or -1.
 */
static int frames_until(clarus_framegen *g, const clarus_tracks *tr, clarus_ms h, int32_t q,
                        const int32_t *konst, clarus_ms *last)
{
    int32_t frame[CLARUS_FRAME_N];

    *last = -1;
    for (int64_t t = g->p; t < h; t += q) {
        for (int pos = 0; pos < CLARUS_FRAME_N; pos++)
            frame[pos] = konst[pos];
        for (int k = 0; k < CLARUS_TRACK_N; k++)
            frame[clarus_track_pos[k]] = clarus_track_value(tr, k, (clarus_ms)t);
#if CLARUS_SEAM_PLANT == 4
        frame[CLARUS_P_UI] = t + q > h ? (int32_t)(h - t) : q;
#else
        frame[CLARUS_P_UI] = t + q > h ? (int32_t)(t + q - h) : q;
#endif
        int rc = emit(g, &g->setup, CLARUS_FG_FRAME, (clarus_ms)t, frame, -1, 0);
        if (rc != 0)
            return rc;
        *last = (clarus_ms)t;
    }
    return 0;
}

/*
 * Hold-point rule on flush after last emitted frame at `last`: any track with no point at or
 * after `last` held at its final value and now records a synthetic hold point (t0, held_value)
 * (empty tracks hold at 0).
 */
static int hold_tracks(clarus_framegen *g, clarus_tracks *tr, clarus_ms last, clarus_ms t0)
{
#if CLARUS_SEAM_PLANT == 3
    (void)g; (void)tr; (void)last; (void)t0;
    return 0;
#else
    for (int k = 0; k < CLARUS_TRACK_N; k++) {
        if (clarus_track_covers(tr, k, last))
            continue;
        size_t n;
        const clarus_tpoint *p = clarus_track_points(tr, k, &n);
        int32_t v = n != 0 ? p[n - 1].v : 0;
        int rc = clarus_track_hold(tr, k, t0, v);
        if (rc != 0) {
            g->open = false;
            return rc;
        }
        rc = emit(g, &g->setup, CLARUS_FG_HOLD, t0, NULL, k, v);
        if (rc != 0)
            return rc;
    }
    return 0;
#endif
}

int clarus_framegen_request(clarus_framegen *g, clarus_tracks *tr, const clarus_request *r)
{
    if (g == NULL || tr == NULL || r == NULL || r->setup == NULL ||
        r->t0 < 0 || r->t1 < 0 || r->period_ms < 0)
        return CLARUS_E_ARG;

    int32_t q = r->period_ms != 0 ? r->period_ms : CLARUS_FG_DEFAULT_PERIOD;
    clarus_ms  last;
    int     rc;

    /* Degenerate request: yield nothing and mark stretch closed. */
    if (r->t1 < r->t0 || (r->final && r->t1 == r->t0)) {
        g->open = false;
        return emit(g, r->setup, CLARUS_FG_DROPPED, g->p, NULL, -1, 0);
    }

    if (!g->open) {
        /* 1. Opening. */
        g->open = true;
        g->p = r->t0;
        g->setup = *r->setup;
        rc = emit(g, &g->setup, CLARUS_FG_OPEN, g->p, NULL, -1, 0);
        if (rc != 0)
            return rc;
    } else if (!clarus_setup_equal(r->setup, &g->setup)) {
        /* 2. Flush: emit frames due before t0 under the old setup (with undriven konst from the
           new request), record hold points, then switch to the new setup. */
#if CLARUS_SEAM_PLANT == 7
        rc = frames_until(g, tr, r->t0, q, g->setup.konst, &last);
#else
        rc = frames_until(g, tr, r->t0, q, r->setup->konst, &last);
#endif
        if (rc != 0)
            return rc;
        if (last >= 0) {
            rc = hold_tracks(g, tr, last, r->t0);
            if (rc != 0)
                return rc;
        }
        g->p = r->t0;
        g->setup = *r->setup;
        rc = emit(g, &g->setup, CLARUS_FG_SETUP, g->p, NULL, -1, 0);
        if (rc != 0)
            return rc;
    }

    /* 3. The request proper, and its horizon: the request's end if it is final; otherwise as far
       as the request and every track allow, cut back to a whole number of periods from p. */
    rc = emit(g, &g->setup, CLARUS_FG_REQUEST, g->p, NULL, -1, 0);
    if (rc != 0)
        return rc;

    clarus_ms h;
    if (r->final) {
        h = r->t1;
    } else {
        clarus_ms  through = clarus_tracks_defined_through(tr);
        int64_t span = (int64_t)(r->t1 < through ? r->t1 : through) - g->p;
        h = span > 0 ? (clarus_ms)(g->p + q * clarus_sdiv64(span, q)) : g->p;
    }

    /* 4. The frames. */
    rc = frames_until(g, tr, h, q, g->setup.konst, &last);
    if (rc != 0)
        return rc;
    g->p = h;

    /* 5. Closing. The position stays where the stretch ended (seam/marks.h reads it there). */
    if (r->final) {
        g->open = false;
        return emit(g, &g->setup, CLARUS_FG_FINISHED, g->p, NULL, -1, 0);
    }
    return 0;
}
