/*
 * seam/marks.h -- integer mark scheduling along the sample stream.
 *
 * Pure integer state machine with no knowledge of mark semantics. Marks are placed between
 * synthesiser requests and delivered once their scheduled sample is reached.
 *
 * Quantities tracked:
 *   G  frame generator position (clarus_framegen_position);
 *   E  end t1 of the last request made (0 before the first request or after cancel);
 *   K  timestamp of the last placed mark (0 at first request of each stretch);
 *   N  samples produced so far in the utterance at the mark-counting sample rate (8000 or 11025 Hz,
 *      or 22050 Hz when wideband is enabled — the driver supplies the effective rate).
 * For each placed mark, T = max(E, K, G) and B = max(K, G), d = floor((T - B) * rate / 1000).
 * If T == G, the mark is due immediately at sample N; otherwise it is queued d samples after
 * the previous waiting mark (or after N if the queue is empty), and K updates to T.
 *
 * Between stretches: marks after the last word of a finished stretch and before the first word of
 * the next are placed while E and G still hold the finished stretch's end time t1 and K <= E, so
 * T == G and the mark fires immediately at the end of the finished stretch (including closing
 * pause). clarus_marks_stretch resets K = 0 right before the next stretch's first request.
 *
 * Layer 1.
 */
#ifndef CLARUS_MARKS_H
#define CLARUS_MARKS_H

#include "base/base.h"

typedef enum clarus_mark_kind {
    CLARUS_MK_INDEX,       /* eciInsertIndex: value is the caller's number             */
    CLARUS_MK_PHONEME,     /* a phoneme index reply: value is the segment's sound id   */
    CLARUS_MK_STRING,      /* a named mark: ref identifies the name                    */
    CLARUS_MK_AUDIO        /* an audio marker: ref identifies the name                 */
} clarus_mark_kind;

typedef struct clarus_mark {
    uint8_t  kind;      /* clarus_mark_kind */
    uint8_t  silent;    /* 1: placed, advances K, and cuts audio, without emitting an ECI
                           callback (intra-stretch pause and second closing-pause mark) */
    int32_t  value;
    uint32_t ref;       /* opaque to this module; the driver's handle on a name or a record */
} clarus_mark;

typedef struct clarus_marks clarus_marks;

int  clarus_marks_create(clarus_marks **out);     /* 0 or CLARUS_E_NOMEM */
void clarus_marks_destroy(clarus_marks *m);       /* NULL allowed */

/* A new utterance, or after a cancel: N = 0, K = 0, nothing queued. */
void clarus_marks_reset(clarus_marks *m);

/* The first request of a stretch is about to be made: K = 0. Queued marks stay queued. Called
   after every mark that stands before the stretch's first word has been placed, and immediately
   before clarus_framegen_request. */
void clarus_marks_stretch(clarus_marks *m);

/* Places a mark by the rule above, with the driver's E and G and the rate of the stream marks
   are counted in (the synthesiser's, or 22050 with the wideband voice in effect).
   0 or CLARUS_E_NOMEM. */
int  clarus_marks_place(clarus_marks *m, const clarus_mark *mk, clarus_ms E, clarus_ms G, int32_t rate_hz);

/* How many more samples may be produced before the next queued mark is due; UINT32_MAX when none
   is queued, 0 when one is due now. */
uint32_t clarus_marks_room(const clarus_marks *m);

/* n samples have been produced: N += n. n must not exceed clarus_marks_room. */
void clarus_marks_advance(clarus_marks *m, uint32_t n);

/* If a mark is due at the current N, removes it into *out and returns true. Marks due at the same
   sample come out in the order placed. */
bool clarus_marks_due(clarus_marks *m, clarus_mark *out);

/* Flush queued marks at end of utterance regardless of remaining samples; false when empty. */
bool clarus_marks_drain(clarus_marks *m, clarus_mark *out);

/* N: samples produced so far in the utterance. */
int64_t clarus_marks_samples(const clarus_marks *m);

#endif /* CLARUS_MARKS_H */
