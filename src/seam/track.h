/*
 * seam/track.h -- 28 append-only breakpoint track lists over one stretch.
 *
 * Breakpoints pair a whole-millisecond timestamp with an integer value and are appended in
 * non-decreasing timestamp order by the front half, then sampled by the frame generator.
 * Flush hold points (CLARUS_FG_HOLD) inserted by the frame generator sit in the list alongside
 * authored points for lookup, while monotonic-order enforcement for subsequent clarus_track_append
 * calls tracks only explicitly appended points (allowing a mid-stretch voice change or similar
 * point earlier than a hold point to follow behind it, after which lookup scans from the start).
 *
 * Layer 1.
 */
#ifndef CLARUS_TRACK_H
#define CLARUS_TRACK_H

#include "base/base.h"
#include "seam/frame.h"

typedef struct clarus_tpoint {
    clarus_ms  t;      /* ms on the stretch's clock */
    int32_t v;
} clarus_tpoint;

/* Values are bounded to signed 16-bit range [-32768, 32767] via CLARUS_E_ARG. */
#define CLARUS_TRACK_VMIN (-32768)
#define CLARUS_TRACK_VMAX 32767

typedef struct clarus_tracks clarus_tracks;       /* instance lifetime; storage reused from stretch to stretch */

int  clarus_tracks_create(clarus_tracks **out);   /* 0 or CLARUS_E_NOMEM; every track empty */
void clarus_tracks_destroy(clarus_tracks *t);     /* NULL allowed */

/* Empties every track. Called when a stretch opens: the clock restarts at 0. */
void clarus_tracks_reset(clarus_tracks *t);

/*
 * Appends (ms, value) to a track.
 *   0            appended (equal timestamps form a step; timestamps earlier than a flush hold
 *                point are allowed provided ms >= the last explicit clarus_track_append).
 *   CLARUS_E_STATE  ms is earlier than the last explicit clarus_track_append (track unchanged; engine
 *                driver logs refused points and continues).
 *   CLARUS_E_ARG    track outside 0..27, ms negative, or value outside CLARUS_TRACK_VMIN..VMAX.
 *   CLARUS_E_NOMEM
 */
int clarus_track_append(clarus_tracks *t, int track, clarus_ms ms, int32_t value);

/* The last point clarus_track_append took (hold points apart); false if the track has none. */
bool clarus_track_wrote(const clarus_tracks *t, int track, clarus_ms *ms, int32_t *value);

/* The entries of a track in list order, hold points among them where the generator put them, and
   how many there are. The pointer is valid until the next append to that track, the next request
   to the frame generator or the next reset. */
const clarus_tpoint *clarus_track_points(const clarus_tracks *t, int track, size_t *count);

/* L: timestamp of the track's last entry so far, or 0 if empty. */
clarus_ms clarus_track_last(const clarus_tracks *t, int track);

/* L_min: the least clarus_track_last over the 28 tracks, the time through which every track is
   defined. 0 while any track is empty. */
clarus_ms clarus_tracks_defined_through(const clarus_tracks *t);

/*
 * Evaluate a breakpoint list at frame time t >= 0:
 *   let i be the smallest index with T[i] >= t;
 *   i == 0                 -> V[0]
 *   no such index          -> V[n - 1]
 *   otherwise              -> V[i-1] + trunc((t - T[i-1]) * (V[i] - V[i-1]) / (T[i] - T[i-1]))
 * At exact ties, the earlier entry wins; an empty list evaluates to 0. Always scans forward from
 * index 0 so lists with out-of-order hold points produce well-defined piecewise-linear slopes.
 * In a list that is not in order of time T[i-1] < t <= T[i] still holds at the index found, so
 * the divisor is never 0. This function looks at every entry before the one it finds;
 * clarus_track_value does not, for a track that is in order.
 */
int32_t clarus_points_value(const clarus_tpoint *p, size_t n, clarus_ms t);

/* clarus_points_value on one track of the store as it stands. */
int32_t clarus_track_value(const clarus_tracks *t, int track, clarus_ms ms);

#endif /* CLARUS_TRACK_H */
