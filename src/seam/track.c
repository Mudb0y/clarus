/*
 * seam/track.c -- 28 append-only breakpoint track lists and piecewise-linear interpolation
 * (contract in seam/track.h).
 *
 * Instance-lifetime storage: lists double on growth and retain capacity across resets so normal
 * runs incur no per-frame or per-sample allocation. Frames advance a cursor in each list.
 * Random access uses bisection unless hold points left the list out of order.
 *
 * CLARUS_SEAM_PLANT: fault-injection switch (-DCLARUS_SEAM_PLANT=N) to verify seam tests catch faults:
 *   1  floor instead of trunc-toward-zero interpolation;
 *   2  pick later point instead of first when timestamps match;
 *   6  reject appends earlier than a flush hold point.
 */
#include <stdlib.h>

#include "seam/track.h"
#include "seam/track_int.h"

#ifndef CLARUS_SEAM_PLANT
#define CLARUS_SEAM_PLANT 0
#endif

enum { CLARUS_TRACK_FIRST_CAP = 64 };  /* points a list has room for after its first append */

typedef struct clarus_tlist {
    clarus_tpoint *p;
    size_t         n, cap;
    size_t         cursor;  /* first candidate for the next frame, including points yet to be appended */
    clarus_ms      wrote;   /* last explicit timestamp, or zero before the first append */
    clarus_ms      reach;   /* greatest timestamp, including hold points */
} clarus_tlist;

struct clarus_tracks {
    clarus_tlist tr[CLARUS_TRACK_N];
    clarus_ms sampled;
    uint32_t unordered;     /* bit k marks an entry earlier than its predecessor on track k */
};
_Static_assert(CLARUS_TRACK_N <= 32, "track order mask");

static bool track_ok(int track) { return track >= 0 && track < CLARUS_TRACK_N; }

int clarus_tracks_create(clarus_tracks **out)
{
    if (out == NULL)
        return CLARUS_E_ARG;
    *out = calloc(1, sizeof **out);
    return *out != NULL ? 0 : CLARUS_E_NOMEM;
}

void clarus_tracks_destroy(clarus_tracks *t)
{
    if (t == NULL)
        return;
    for (int k = 0; k < CLARUS_TRACK_N; k++)
        free(t->tr[k].p);
    free(t);
}

void clarus_tracks_reset(clarus_tracks *t)
{
    if (t == NULL)
        return;
    for (int k = 0; k < CLARUS_TRACK_N; k++) {
        clarus_tlist *l = &t->tr[k];
        l->n = 0;
        l->cursor = 0;
        l->wrote = 0;
        l->reach = 0;
    }
    t->sampled = 0;
    t->unordered = 0;
}

/* Puts (ms, value) at the end of a list, whatever stands there. */
static int put(clarus_tracks *t, int track, clarus_ms ms, int32_t value)
{
    clarus_tlist *l = &t->tr[track];
    if (l->n == l->cap) {
        size_t cap = l->cap != 0 ? l->cap * 2 : CLARUS_TRACK_FIRST_CAP;
        if (cap > SIZE_MAX / sizeof *l->p)
            return CLARUS_E_NOMEM;
        clarus_tpoint *p = realloc(l->p, cap * sizeof *p);
        if (p == NULL)
            return CLARUS_E_NOMEM;
        l->p = p;
        l->cap = cap;
    }
    if (l->n > 0 && ms < l->p[l->n - 1].t)
        t->unordered |= UINT32_C(1) << track;
    if (l->n == 0 || ms > l->reach)
        l->reach = ms;
    l->p[l->n].t = ms;
    l->p[l->n].v = value;
    l->n++;
    return 0;
}

static bool args_ok(const clarus_tracks *t, int track, clarus_ms ms, int32_t value)
{
    return t != NULL && track_ok(track) && ms >= 0 && value >= CLARUS_TRACK_VMIN && value <= CLARUS_TRACK_VMAX;
}

int clarus_track_append(clarus_tracks *t, int track, clarus_ms ms, int32_t value)
{
    if (!args_ok(t, track, ms, value))
        return CLARUS_E_ARG;

    clarus_tlist *l = &t->tr[track];
#if CLARUS_SEAM_PLANT == 6
    if (l->n > 0 && ms < l->p[l->n - 1].t)
        return CLARUS_E_STATE;
#endif
    if (ms < l->wrote)
        return CLARUS_E_STATE;                 /* refuse before last explicitly appended point;
                                               points earlier than a hold point are allowed */
    int rc = put(t, track, ms, value);
    if (rc != 0)
        return rc;
    l->wrote = ms;
    return 0;
}

int clarus_track_hold(clarus_tracks *t, int track, clarus_ms ms, int32_t value)
{
    if (!args_ok(t, track, ms, value))
        return CLARUS_E_ARG;
    return put(t, track, ms, value);
}

bool clarus_track_covers(const clarus_tracks *t, int track, clarus_ms ms)
{
    if (t == NULL || !track_ok(track))
        return false;
    const clarus_tlist *l = &t->tr[track];
    return l->n != 0 && l->reach >= ms;
}

const clarus_tpoint *clarus_track_points(const clarus_tracks *t, int track, size_t *count)
{
    if (t == NULL || !track_ok(track)) {
        if (count != NULL)
            *count = 0;
        return NULL;
    }
    if (count != NULL)
        *count = t->tr[track].n;
    return t->tr[track].p;
}

clarus_ms clarus_track_last(const clarus_tracks *t, int track)
{
    if (t == NULL || !track_ok(track) || t->tr[track].n == 0)
        return 0;
    return t->tr[track].p[t->tr[track].n - 1].t;
}

clarus_ms clarus_tracks_defined_through(const clarus_tracks *t)
{
    clarus_ms least = clarus_track_last(t, 0);
    for (int k = 1; k < CLARUS_TRACK_N; k++) {
        clarus_ms last = clarus_track_last(t, k);
        if (last < least)
            least = last;
    }
    return least;
}

/*
 * Interpolate once smallest index `i` with p[i].t >= t (or n) is found.
 */
static int32_t value_at(const clarus_tpoint *p, size_t n, size_t i, clarus_ms t)
{
    if (i == 0)
        return p[0].v;                      /* at or before the first point */
    if (i == n)
        return p[n - 1].v;                  /* past the last point */

    /* Between two entries: p[i-1].t < t <= p[i].t, whatever the order of the list, because i is
       the first index whose time is not before t; so the divisor is never 0. The product is
       formed first and the division truncates toward zero, which is clarus_muldiv_trunc's rule; the
       difference of the values is formed in 64 bits here because this is also applied to lists
       whose values nobody range-checked. The result lies between the two values. */
    const clarus_tpoint *a = &p[i - 1], *b = &p[i];
    if (a->v == b->v || t == b->t)
        return b->v;
    int64_t num = ((int64_t)t - a->t) * ((int64_t)b->v - a->v);
    int64_t den = (int64_t)b->t - a->t;
    int64_t quot = clarus_sdiv64(num, den);
#if CLARUS_SEAM_PLANT == 1
    if (num < 0 && quot * den != num)
        quot--;
#endif
    return (int32_t)(a->v + quot);
}

/* Is this entry the one a frame time t stops at? Where several entries share a time the first of
   them is the one found: a frame at exactly a step's time takes the value before the step. */
static bool stops(const clarus_tpoint *e, clarus_ms t)
{
#if CLARUS_SEAM_PLANT == 2
    return e->t > t;
#else
    return e->t >= t;
#endif
}

/* Evaluate a breakpoint list at frame time t >= 0 by linear scan from the start. */
int32_t clarus_points_value(const clarus_tpoint *p, size_t n, clarus_ms t)
{
    if (p == NULL || n == 0)
        return 0;                           /* empty track reads 0 */

    size_t i = 0;
    while (i < n && !stops(&p[i], t))
        i++;
    return value_at(p, n, i, t);
}

/* The same on one track of the store. Times never decrease along a list that is in order, so
   there the index is found by bisection. */
int32_t clarus_track_value(const clarus_tracks *t, int track, clarus_ms ms)
{
    if (t == NULL || !track_ok(track))
        return 0;
    const clarus_tlist *l = &t->tr[track];
    if (l->n == 0)
        return 0;
    if (t->unordered & (UINT32_C(1) << track))
        return clarus_points_value(l->p, l->n, ms);

    size_t lo = 0, hi = l->n;               /* the index wanted lies in [lo, hi] */
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (stops(&l->p[mid], ms))
            hi = mid;
        else
            lo = mid + 1;
    }
    return value_at(l->p, l->n, lo, ms);
}

/* Points before the cursor were strictly earlier than the previous
   frame. They stay earlier as time advances, even if a hold pushed
   the list out of order. Appends leave that prefix unchanged. */
void clarus_tracks_frame(clarus_tracks *t, clarus_ms ms, int32_t *frame)
{
    bool rewind = ms < t->sampled;
    t->sampled = ms;
    for (int k = 0; k < CLARUS_TRACK_N; k++) {
        clarus_tlist *l = &t->tr[k];
        size_t i = rewind ? 0 : l->cursor;
        while (i < l->n && !stops(l->p + i, ms))
            i++;
        l->cursor = i;
        frame[clarus_track_pos[k]] = l->n ? value_at(l->p, l->n, i, ms) : 0;
    }
}
