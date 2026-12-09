/*
 * seam/track_int.h -- internal track-store helpers shared with the frame generator.
 * Private to src/seam (and to its unit tests).
 */
#ifndef CLARUS_TRACK_INT_H
#define CLARUS_TRACK_INT_H

#include "seam/track.h"

/*
 * Appends a hold point (ms, value) at the end of a track during flush; does not advance the
 * monotonicity watermark checked by clarus_track_append. Returns 0, CLARUS_E_ARG, or CLARUS_E_NOMEM.
 */
int clarus_track_hold(clarus_tracks *t, int track, clarus_ms ms, int32_t value);

/* True if some entry of the track has a timestamp >= ms (track covers ms). False if empty. */
bool clarus_track_covers(const clarus_tracks *t, int track, clarus_ms ms);

#endif /* CLARUS_TRACK_INT_H */
