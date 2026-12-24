/*
 * Conformance vectors for the frame generator: V1, V2, and V3 check piecewise-linear interpolation
 * (truncation toward zero, step semantics at duplicate timestamps, 1 ms steps, shortened trailing
 * frames, setup-change flushes) and event ordering passed to the synthesiser sink.
 *
 * Also checks multi-request scheduling (`hello`), frame counts, trailing periods, sample counts at
 * 11,025 and 8,000 Hz, default period 0, empty flushes, sink cancellation, and cases V4/V5
 * (pre-hold points after a flush, and undriven values during a flush).
 *
 * The vectors use two tracks, A and B. The generator's horizon is the least last-point time over
 * all 28 driven tracks, so the other 26 are given two points each, at 0 and far beyond the end,
 * and never limit anything.
 */
#include "seam/framegen.h"
#include "seam/track.h"
#include "seam/track_int.h"
#include "test.h"

enum { A = CLARUS_T_F1, B = CLARUS_T_F2 };

typedef struct row { clarus_ms t; int32_t ui, a, b; } row;

static row      got[64];
static int      ngot;
static int64_t  nsamples_11k, nsamples_8k;     /* what the frames so far yield at the two rates */
static int32_t  last_ui;                       /* the period field of the last frame            */
static clarus_ms   last_t;                        /* and its time                                  */
static int32_t  got_k[64];                     /* an undriven value of each frame: B3F          */
static int      stray;                         /* frames with a value at a track given only 0s  */
static int      stop_after;                   /* the sink refuses the frame after this many    */
static int      nopen, nsetup, nfinished, nhold, nrequest;
static char     order[128];     /* one letter per event: O open, F frame, H hold, S set-up,
                                   R request, X finished, D dropped */
static int      norder;
static int      hold_track;
static clarus_ms   hold_t;
static int32_t  hold_v;

static int sink(void *ctx, const clarus_fg_event *ev)
{
    char letter = '?';

    (void)ctx;
    switch (ev->what) {
    case CLARUS_FG_OPEN:     nopen++; letter = 'O'; break;
    case CLARUS_FG_SETUP:    nsetup++; letter = 'S'; break;
    case CLARUS_FG_REQUEST:  nrequest++; letter = 'R'; break;
    case CLARUS_FG_FINISHED: nfinished++; letter = 'X'; break;
    case CLARUS_FG_DROPPED:  letter = 'D'; break;
    case CLARUS_FG_HOLD:
        nhold++; hold_track = ev->track; hold_t = ev->t; hold_v = ev->value;
        letter = 'H';
        break;
    case CLARUS_FG_FRAME:
        letter = 'F';
        if (stop_after >= 0 && ngot >= stop_after)
            return 1;
        if (ngot < (int)CLARUS_COUNT(got)) {
            got[ngot].t  = ev->t;
            got[ngot].ui = ev->frame[CLARUS_P_UI];
            got[ngot].a  = ev->frame[clarus_track_pos[A]];
            got[ngot].b  = ev->frame[clarus_track_pos[B]];
            got_k[ngot]  = ev->frame[CLARUS_P_B3F];
        }
        /* Every other track is given points of value 0, or none (read as 0): its position must
           hold 0, so a value the generator puts at the wrong track or adds to one is seen. */
        for (int k = 0; k < CLARUS_TRACK_N; k++)
            if (k != A && k != B && k != CLARUS_T_F0 && ev->frame[clarus_track_pos[k]] != 0 && !stray++)
                CHECK_EQ(ev->frame[clarus_track_pos[k]], 0);     /* said once, at the first */
        ngot++;
        last_ui = ev->frame[CLARUS_P_UI];
        last_t = ev->t;
        nsamples_11k += clarus_frame_samples(ev->frame[CLARUS_P_UI], 11025);
        nsamples_8k += clarus_frame_samples(ev->frame[CLARUS_P_UI], 8000);
        break;
    }
    if (norder < (int)sizeof order - 1) {
        order[norder++] = letter;
        order[norder] = 0;
    }
    return 0;
}

static void reset_counts(void)
{
    ngot = nopen = nsetup = nfinished = nhold = nrequest = 0;
    norder = 0; order[0] = 0;
    hold_track = -1; hold_t = -1; hold_v = -1;
    nsamples_11k = nsamples_8k = 0;
    last_ui = -1; last_t = -1;
    stop_after = -1;
}

/* Every track but `but` is given a point at 0 and one far beyond any end; pass -1 for all. */
static void fill_tracks(clarus_tracks *t, int but)
{
    clarus_tracks_reset(t);
    for (int k = 0; k < CLARUS_TRACK_N; k++) {
        if (k == but)
            continue;
        CHECK_EQ(clarus_track_append(t, k, 0, 0), 0);
        CHECK_EQ(clarus_track_append(t, k, 1000000, 0), 0);
    }
}

/* One stretch of d ms made with a single final request of period q: frame count, final frame
   period, and output sample counts at 11,025 and 8,000 Hz. */
static void one_stretch(clarus_tracks *t, clarus_framegen *g, const clarus_setup *su, clarus_ms d, int32_t q)
{
    clarus_request r = { 0, d, true, q, su };
    reset_counts();
    fill_tracks(t, -1);
    CHECK_EQ(clarus_framegen_request(g, t, &r), 0);
    CHECK_EQ(nopen, 1);
    CHECK_EQ(nfinished, 1);
    CHECK(!clarus_framegen_is_open(g));
    CHECK_EQ(clarus_framegen_position(g), d);
}

static void expect(const char *name, const row *want, int nwant)
{
    if (ngot != nwant) {
        clarus_test_failures++;
        fprintf(stderr, "%s: %d frames, expected %d\n", name, ngot, nwant);
    }
    for (int i = 0; i < nwant && i < ngot; i++) {
        clarus_test_checks++;
        if (got[i].t != want[i].t || got[i].ui != want[i].ui || got[i].a != want[i].a || got[i].b != want[i].b) {
            clarus_test_failures++;
            fprintf(stderr, "%s frame %d: t=%d period=%d A=%d B=%d, expected t=%d period=%d A=%d B=%d\n",
                    name, i, got[i].t, got[i].ui, got[i].a, got[i].b,
                    want[i].t, want[i].ui, want[i].a, want[i].b);
        }
    }
}

/* The first six frames are the same in all three vectors. */
#define COMMON \
    {  0, 5, 100,  7 }, {  5, 5, 100,  7 }, { 10, 5, 100,  7 }, \
    { 15, 5,  89,  7 }, { 20, 5,  78,  7 }, { 25, 5,  67, 50 }

static const row v1[] = {
    COMMON,
    { 30, 5, 56, 50 }, { 35, 5, 45, 48 }, { 40, 5, 90, 43 }, { 45, 5, 90, 37 },
    { 50, 5, 90, 32 }, { 55, 5, 90, 26 },
    { 60, 5, 90, 20 }, { 65, 5, 90, 12 }, { 70, 3, 90,  4 }
};

static const row v2[] = {
    COMMON,
    { 30, 5, 56, 50 }, { 35, 3, 45, 48 },                                       /* the flush        */
    { 37, 5, 40, 46 }, { 42, 5, 90, 40 }, { 47, 5, 90, 35 }, { 52, 5, 90, 29 }, /* the new set-up   */
    { 57, 5, 90, 24 }, { 62, 5, 90, 17 }, { 67, 5, 90, 10 }, { 72, 4, 90,  2 }
};

static const row v3[] = {
    COMMON,
    { 30, 5, 56, 50 }, { 35, 3, 45, 50 },                                       /* B held at 50     */
    { 37, 5, 40, 50 }, { 42, 5, 90, 44 }, { 47, 5, 90, 37 }, { 52, 5, 90, 31 }, /* from (37, 50)    */
    { 57, 5, 90, 24 }, { 62, 5, 90, 17 }, { 67, 5, 90, 10 }, { 72, 4, 90,  2 }
};

static int append(clarus_tracks *t, int track, clarus_ms ms, int32_t v)
{
    int rc = clarus_track_append(t, track, ms, v);
    CHECK_EQ(rc, 0);
    return rc;
}

/* The common beginning: points, request 1, A's second pair of points. */
static int begin(clarus_tracks *t, clarus_framegen *g, const clarus_setup *su)
{
    clarus_request r = { 0, 37, false, 5, su };

    clarus_tracks_reset(t);
    for (int k = 0; k < CLARUS_TRACK_N; k++) {
        if (k == A || k == B)
            continue;
        append(t, k, 0, 0);
        append(t, k, 1000, 0);
    }
    append(t, A, 10, 100); append(t, A, 37, 40);
    append(t, B, 20, 7);   append(t, B, 20, 50); append(t, B, 33, 50);
    int rc = clarus_framegen_request(g, t, &r);
    if (rc != 0)
        return rc;
    CHECK(clarus_framegen_is_open(g));
    CHECK_EQ(clarus_framegen_position(g), 30);     /* defined through 33, cut to a whole period */
    CHECK_EQ(ngot, 6);
    append(t, A, 38, 90); append(t, A, 60, 90);
    return 0;
}

int main(void)
{
    clarus_tracks   *t = NULL;
    clarus_framegen *g = NULL;
    clarus_setup     s1, s2;
    int           rc;

    /* The closed form on complete point lists. */
    {
        static const clarus_tpoint a[] = { { 10, 100 }, { 37, 40 }, { 38, 90 }, { 60, 90 }, { 72, 90 } };
        static const clarus_tpoint b[] = { { 20, 7 }, { 20, 50 }, { 33, 50 }, { 60, 20 }, { 72, 0 } };
        CHECK_EQ(clarus_points_value(a, CLARUS_COUNT(a), 0), 100);    /* before the first point            */
        CHECK_EQ(clarus_points_value(a, CLARUS_COUNT(a), 15), 89);    /* 100 + trunc(5 * -60 / 27), not 88 */
        CHECK_EQ(clarus_points_value(a, CLARUS_COUNT(a), 37), 40);    /* at a point's own time             */
        CHECK_EQ(clarus_points_value(a, CLARUS_COUNT(a), 40), 90);    /* past the one-millisecond step     */
        CHECK_EQ(clarus_points_value(a, CLARUS_COUNT(a), 500), 90);   /* past the last point               */
        CHECK_EQ(clarus_points_value(b, CLARUS_COUNT(b), 20), 7);     /* the value before the step         */
        CHECK_EQ(clarus_points_value(b, CLARUS_COUNT(b), 21), 50);
        CHECK_EQ(clarus_points_value(b, CLARUS_COUNT(b), 65), 12);
        CHECK_EQ(clarus_points_value(NULL, 0, 5), 0);              /* an empty track reads 0            */
    }

    memset(&s1, 0, sizeof s1);
    s1.SR = 11025; s1.NF = 5; s1.RS = 8; s1.GV = -5; s1.GH = 6; s1.G0 = 4; s1.time_scale = 100; s1.volume = 202;
    s2 = s1;
    s2.NF = 4;                                                  /* "a different set-up" */

    rc = clarus_tracks_create(&t);
    CHECK_EQ(rc, 0);
    rc = clarus_framegen_create(&g, sink, NULL);
    CHECK_EQ(rc, 0);
    if (rc != 0 || t == NULL || g == NULL)
        return clarus_test_end();

    /* V1: no set-up change. */
    {
        clarus_request r2 = { 37, 60, false, 5, &s1 }, r3 = { 60, 72, true, 5, &s1 };
        reset_counts();
        rc = begin(t, g, &s1);
        CHECK_EQ(rc, 0);
        append(t, B, 60, 20);
        CHECK_EQ(clarus_framegen_request(g, t, &r2), 0);
        CHECK_EQ(clarus_framegen_position(g), 60);
        append(t, A, 72, 90); append(t, B, 72, 0);
        CHECK_EQ(clarus_framegen_request(g, t, &r3), 0);
        expect("V1", v1, (int)CLARUS_COUNT(v1));
        CHECK_EQ(nopen, 1); CHECK_EQ(nsetup, 0); CHECK_EQ(nhold, 0); CHECK_EQ(nfinished, 1);
        CHECK_EQ(nrequest, 3);
        CHECK_STR(order, "ORFFFFFF" "RFFFFFF" "RFFFX");
        CHECK(!clarus_framegen_is_open(g));
        /* The position outlives the stretch: a mark placed now, after the last word, must find
           G equal to the end of the final request (seam/marks.h). */
        CHECK_EQ(clarus_framegen_position(g), 72);
    }

    /* A degenerate request (t1 < t0) yields nothing and closes the stretch. */
    {
        clarus_request r2 = { 60, 37, false, 5, &s1 };             /* t1 < t0 */
        reset_counts();
        CHECK_EQ(begin(t, g, &s1), 0);
        CHECK_EQ(clarus_framegen_request(g, t, &r2), 0);
        CHECK_EQ(ngot, 6);                                      /* the six of request 1, no more */
        CHECK_EQ(nfinished, 0);
        CHECK_STR(order, "ORFFFFFF" "D");
        CHECK(!clarus_framegen_is_open(g));
        CHECK_EQ(clarus_framegen_position(g), 30);                 /* left where it was */
        clarus_framegen_abandon(g);
        CHECK_EQ(clarus_framegen_position(g), 0);
    }

    /* V2: request 2 carries a different set-up; the stretch ends at 73. */
    {
        clarus_request r2 = { 37, 60, false, 5, &s2 }, r3 = { 60, 73, true, 5, &s2 };
        reset_counts();
        CHECK_EQ(begin(t, g, &s1), 0);
        append(t, B, 60, 20);
        CHECK_EQ(clarus_framegen_request(g, t, &r2), 0);
        CHECK_EQ(clarus_framegen_position(g), 57);                 /* the grid now runs from 37 */
        append(t, A, 73, 90); append(t, B, 73, 0);
        CHECK_EQ(clarus_framegen_request(g, t, &r3), 0);
        expect("V2", v2, (int)CLARUS_COUNT(v2));
        CHECK_EQ(nopen, 1); CHECK_EQ(nsetup, 1); CHECK_EQ(nhold, 0); CHECK_EQ(nfinished, 1);
        /* The flush's two frames come before the set-up event and the request event after it:
           the synthesiser is given the new volume after the old frames, never before them. */
        CHECK_STR(order, "ORFFFFFF" "FFSRFFFF" "RFFFFX");
    }

    /* V3: as V2, but B's point (60, 20) is written only after request 2, so the flush reads B
       beyond its last point (33): the rider. Request 2 yields nothing after its flush. */
    {
        clarus_request r2 = { 37, 60, false, 5, &s2 }, r3 = { 60, 73, true, 5, &s2 };
        reset_counts();
        CHECK_EQ(begin(t, g, &s1), 0);
        CHECK_EQ(clarus_framegen_request(g, t, &r2), 0);
        CHECK_EQ(ngot, 8);                                      /* six, and the two of the flush */
        CHECK_EQ(clarus_framegen_position(g), 37);
        CHECK_EQ(nhold, 1); CHECK_EQ(hold_track, B); CHECK_EQ(hold_t, 37); CHECK_EQ(hold_v, 50);
        CHECK_EQ(clarus_track_last(t, B), 37);                     /* the hold point is in the track */
        append(t, B, 60, 20);
        append(t, A, 73, 90); append(t, B, 73, 0);
        CHECK_EQ(clarus_framegen_request(g, t, &r3), 0);
        expect("V3", v3, (int)CLARUS_COUNT(v3));
        CHECK_EQ(nopen, 1); CHECK_EQ(nsetup, 1); CHECK_EQ(nfinished, 1);
        CHECK_STR(order, "ORFFFFFF" "FFHSR" "RFFFFFFFFX");
    }

    /* V4: a point appended earlier than a hold point. As V3 up to the flush, which holds B
       at (37, 50). The front half then writes B (35, 80), which is not earlier than the last
       point it wrote, (33, 50), and so is accepted even though the hold point is at 37; then
       (60, 20) and (73, 0). The list is (20, 7) (20, 50) (33, 50) (37, 50) (35, 80) (60, 20)
       (73, 0): at 37 the first entry not before it is the hold point, 50; from 42 on it is
       (60, 20), and the preceding entry is (35, 80), so 80 + trunc(7 * -60 / 25) = 64 at 42
       (seam/track.h). */
    {
        static const row v4[] = {
            COMMON,
            { 30, 5, 56, 50 }, { 35, 3, 45, 50 },
            { 37, 5, 40, 50 }, { 42, 5, 90, 64 }, { 47, 5, 90, 52 }, { 52, 5, 90, 40 },
            { 57, 5, 90, 28 }, { 62, 5, 90, 17 }, { 67, 5, 90, 10 }, { 72, 4, 90,  2 }
        };
        static const clarus_tpoint whole[] = {
            { 20, 7 }, { 20, 50 }, { 33, 50 }, { 37, 50 }, { 35, 80 }, { 60, 20 }, { 73, 0 }
        };
        clarus_request r2 = { 37, 60, false, 5, &s2 }, r3 = { 60, 73, true, 5, &s2 };
        size_t n;

        reset_counts();
        CHECK_EQ(begin(t, g, &s1), 0);
        CHECK_EQ(clarus_framegen_request(g, t, &r2), 0);
        CHECK_EQ(nhold, 1); CHECK_EQ(hold_t, 37); CHECK_EQ(hold_v, 50);
        /* A point earlier than the last one the front half wrote is refused, hold point or no,
           and the track is as it was. */
        CHECK_EQ(clarus_track_append(t, B, 32, 9), CLARUS_E_STATE);
        (void)clarus_track_points(t, B, &n);
        CHECK_EQ(n, 4);
        CHECK_EQ(clarus_track_last(t, B), 37);
        CHECK_EQ(clarus_track_append(t, B, 35, 80), 0);            /* behind the hold point: taken */
        (void)clarus_track_points(t, B, &n);
        CHECK_EQ(n, 5);
        CHECK_EQ(clarus_track_last(t, B), 35);                     /* the last entry's time */
        CHECK_EQ(clarus_track_append(t, B, 34, 1), CLARUS_E_STATE);   /* earlier than (35, 80) now */
        append(t, B, 60, 20);
        append(t, A, 73, 90); append(t, B, 73, 0);
        CHECK_EQ(clarus_framegen_request(g, t, &r3), 0);
        expect("V4", v4, (int)CLARUS_COUNT(v4));
        CHECK_STR(order, "ORFFFFFF" "FFHSR" "RFFFFFFFFX");
        /* The same list evaluated whole. */
        CHECK_EQ(clarus_points_value(whole, CLARUS_COUNT(whole), 35), 50);    /* inside the flush      */
        CHECK_EQ(clarus_points_value(whole, CLARUS_COUNT(whole), 37), 50);
        CHECK_EQ(clarus_points_value(whole, CLARUS_COUNT(whole), 38), 73);    /* 80 + trunc(3*-60/25)  */
        CHECK_EQ(clarus_points_value(whole, CLARUS_COUNT(whole), 42), 64);
        CHECK_EQ(clarus_points_value(whole, CLARUS_COUNT(whole), 60), 20);
        CHECK_EQ(clarus_points_value(whole, CLARUS_COUNT(whole), 100), 0);
    }

    /* A second flush on an out-of-order point list: "read beyond its last point" means that no
       entry is at or after the frame's time, so the value held is the last entry's. As V4 up to
       B (35, 80); request 3 (60 to 73, not final) then changes the set-up back. Its flush owes
       the frames from 37 to 59, B has nothing at or after 57, so B reads 80 in every one of
       them and is held at (60, 80). */
    {
        clarus_request r2 = { 37, 60, false, 5, &s2 }, r3 = { 60, 73, false, 5, &s1 };
        reset_counts();
        CHECK_EQ(begin(t, g, &s1), 0);
        CHECK_EQ(clarus_framegen_request(g, t, &r2), 0);
        CHECK_EQ(clarus_track_append(t, B, 35, 80), 0);
        hold_track = -1;
        CHECK_EQ(clarus_framegen_request(g, t, &r3), 0);
        CHECK_EQ(ngot, 13);                                     /* 8, and 37 42 47 52 57 */
        CHECK_EQ(got[8].t, 37);  CHECK_EQ(got[8].b, 50);        /* the hold point itself */
        CHECK_EQ(got[9].t, 42);  CHECK_EQ(got[9].b, 80);
        CHECK_EQ(got[12].t, 57); CHECK_EQ(got[12].b, 80); CHECK_EQ(got[12].ui, 2);
        CHECK_EQ(nhold, 2); CHECK_EQ(hold_track, B); CHECK_EQ(hold_t, 60); CHECK_EQ(hold_v, 80);
        CHECK_EQ(clarus_framegen_position(g), 60);
        clarus_framegen_abandon(g);

        /* The same, but the second flush comes at 40 and owes the one frame at 37. The hold
           point (37, 50) is at that time, so B is not read beyond its points there although
           its last entry, (35, 80), is earlier: it reads 50 and gets no second hold point. The
           line to (60, 20) then starts from (35, 80): 80 + trunc(5 * -60 / 25) = 68 at 40. */
        clarus_request r4 = { 40, 60, false, 5, &s1 }, r5 = { 60, 73, true, 5, &s1 };
        reset_counts();
        CHECK_EQ(begin(t, g, &s1), 0);
        CHECK_EQ(clarus_framegen_request(g, t, &r2), 0);
        CHECK_EQ(clarus_track_append(t, B, 35, 80), 0);
        CHECK_EQ(clarus_framegen_request(g, t, &r4), 0);
        CHECK_EQ(nhold, 1);                                     /* the first flush's, no other */
        CHECK_EQ(ngot, 9);
        CHECK_EQ(got[8].t, 37); CHECK_EQ(got[8].ui, 2); CHECK_EQ(got[8].b, 50);
        CHECK_EQ(clarus_track_last(t, B), 35);
        append(t, B, 60, 20);
        append(t, A, 73, 90); append(t, B, 73, 0);
        CHECK_EQ(clarus_framegen_request(g, t, &r5), 0);
        CHECK_EQ(got[9].t, 40); CHECK_EQ(got[9].b, 68);
        CHECK_EQ(got[10].t, 45); CHECK_EQ(got[10].b, 56);
        CHECK_STR(order, "ORFFFFFF" "FFHSR" "FSR" "RFFFFFFFX");
    }

    /* V5, ours: the frames of a flush carry the changing request's undriven values. As V2, with
       the new set-up differing in a per-request frame value as well (B3F 350, then 1000). The
       two frames of the flush, at 30 and 35, are handed over before the set-up event, for the
       synthesiser as it is still configured, and already hold 1000 (seam/framegen.h, step 2). */
    {
        clarus_setup s3 = s2;
        clarus_request r2 = { 37, 60, false, 5, &s3 }, r3 = { 60, 73, true, 5, &s3 };
        s1.konst[CLARUS_P_B3F] = 350;
        s3.konst[CLARUS_P_B3F] = 1000;
        reset_counts();
        CHECK_EQ(begin(t, g, &s1), 0);
        append(t, B, 60, 20);
        CHECK_EQ(clarus_framegen_request(g, t, &r2), 0);
        append(t, A, 73, 90); append(t, B, 73, 0);
        CHECK_EQ(clarus_framegen_request(g, t, &r3), 0);
        expect("V5", v2, (int)CLARUS_COUNT(v2));
        CHECK_STR(order, "ORFFFFFF" "FFSRFFFF" "RFFFFX");
        for (int i = 0; i < 6; i++)
            CHECK_EQ(got_k[i], 350);                            /* request 1's own */
        for (int i = 6; i < 16; i++)
            CHECK_EQ(got_k[i], 1000);                           /* the flush's two, and the rest */
        s1.konst[CLARUS_P_B3F] = 0;

        /* A change in a per-request constant triggers a setup-change flush too, as does volume. */
        clarus_setup s4 = s1;
        clarus_request r4 = { 37, 60, false, 5, &s4 };
        s4.konst[CLARUS_P_F6] = 4990;
        reset_counts();
        CHECK_EQ(begin(t, g, &s1), 0);
        CHECK_EQ(clarus_framegen_request(g, t, &r4), 0);
        CHECK_EQ(nsetup, 1);
        clarus_framegen_abandon(g);
        s4 = s1; s4.volume = 270;
        reset_counts();
        CHECK_EQ(begin(t, g, &s1), 0);
        CHECK_EQ(clarus_framegen_request(g, t, &r4), 0);
        CHECK_EQ(nsetup, 1);
        clarus_framegen_abandon(g);
    }

    /* A flush that owes nothing: the generator stands exactly at the changing request's start.
       No frame, no hold point; the grid goes on from there. */
    {
        clarus_request r1 = { 0, 40, false, 5, &s1 }, r2 = { 40, 60, true, 5, &s2 };
        reset_counts();
        fill_tracks(t, -1);
        CHECK_EQ(clarus_framegen_request(g, t, &r1), 0);
        CHECK_EQ(clarus_framegen_position(g), 40);
        CHECK_EQ(clarus_framegen_request(g, t, &r2), 0);
        CHECK_STR(order, "ORFFFFFFFF" "SRFFFFX");
        CHECK_EQ(nhold, 0);
        CHECK_EQ(last_ui, 5);
    }

    /* A flush with an empty track: when the flush produces frames, the empty track reads 0 and is
       held at (t0, 0). When it produces none, every track is left unchanged. */
    {
        clarus_request r1 = { 0, 40, false, 5, &s1 }, r2 = { 40, 60, false, 5, &s2 },
                    r3 = { 0, 60, false, 5, &s2 };
        size_t n = 9;
        reset_counts();
        fill_tracks(t, B);
        CHECK_EQ(clarus_framegen_request(g, t, &r1), 0);           /* B is empty: nothing yet */
        CHECK_EQ(ngot, 0);
        CHECK_EQ(clarus_framegen_request(g, t, &r2), 0);           /* the flush owes 0 to 35 */
        CHECK_EQ(ngot, 8);
        CHECK_EQ(got[7].t, 35); CHECK_EQ(got[7].b, 0);
        CHECK_EQ(nhold, 1); CHECK_EQ(hold_track, B); CHECK_EQ(hold_t, 40); CHECK_EQ(hold_v, 0);
        CHECK_STR(order, "OR" "FFFFFFFFHSR");
        clarus_framegen_abandon(g);

        reset_counts();
        fill_tracks(t, B);
        CHECK_EQ(clarus_framegen_request(g, t, &r1), 0);
        CHECK_EQ(clarus_framegen_request(g, t, &r3), 0);           /* a new set-up at 0, where p is */
        CHECK_STR(order, "OR" "SR");
        CHECK_EQ(nhold, 0);
        (void)clarus_track_points(t, B, &n);
        CHECK_EQ(n, 0);
        clarus_framegen_abandon(g);
    }

    /* Schedule of `hello`: four requests to 123, 203, 443, and final 506 ms. Request 1 yields
       nothing while F0 has no point yet; requests 2..4 produce 0..195, 200..435, and 440..505
       ending in a shortened 4 ms frame (102 frames total). */
    {
        clarus_request r1 = { 0, 123, false, 5, &s1 }, r2 = { 123, 203, false, 5, &s1 },
                    r3 = { 203, 443, false, 5, &s1 }, r4 = { 443, 506, true, 5, &s1 };
        reset_counts();
        fill_tracks(t, CLARUS_T_F0);
        CHECK_EQ(clarus_tracks_defined_through(t), 0);             /* one track is empty */
        CHECK_EQ(clarus_framegen_request(g, t, &r1), 0);
        CHECK_EQ(ngot, 0);
        CHECK_EQ(clarus_framegen_position(g), 0);
        append(t, CLARUS_T_F0, 78, 1044); append(t, CLARUS_T_F0, 313, 1293);
        CHECK_EQ(clarus_tracks_defined_through(t), 313);
        CHECK_EQ(clarus_framegen_request(g, t, &r2), 0);
        CHECK_EQ(ngot, 40); CHECK_EQ(last_t, 195);              /* cut to the request's end, 203 */
        CHECK_EQ(clarus_framegen_position(g), 200);
        append(t, CLARUS_T_F0, 441, 900);
        CHECK_EQ(clarus_framegen_request(g, t, &r3), 0);
        CHECK_EQ(ngot, 88); CHECK_EQ(last_t, 435);              /* cut to the track's end, 441 */
        CHECK_EQ(clarus_framegen_position(g), 440);
        CHECK_EQ(clarus_framegen_request(g, t, &r4), 0);           /* final: beyond every point */
        CHECK_EQ(ngot, 102); CHECK_EQ(last_t, 505); CHECK_EQ(last_ui, 4);
        CHECK_STR(order, "OR" "RFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF"
                         "RFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF" "RFFFFFFFFFFFFFFX");
        CHECK_EQ(clarus_framegen_position(g), 506);
    }

    /* Frame counts, last frames, and samples. */
    {
        /* Samples per frame: 55 for 5 ms at 11,025 Hz, 40 at 8,000; 44, 33 and 22 for last frames
           of 4, 3 and 2 ms; 11 for 1 ms frames. */
        CHECK_EQ(clarus_frame_samples(5, 11025), 55);
        CHECK_EQ(clarus_frame_samples(5, 8000), 40);
        CHECK_EQ(clarus_frame_samples(4, 11025), 44);
        CHECK_EQ(clarus_frame_samples(3, 11025), 33);
        CHECK_EQ(clarus_frame_samples(2, 11025), 22);
        CHECK_EQ(clarus_frame_samples(1, 11025), 11);
        CHECK_EQ(clarus_frame_samples(1, 8000), 8);
        CHECK_EQ(clarus_frame_samples(0, 11025), 0);

        /* A stretch of D ms has ceil(D / q) frames; if r = D mod q is not 0 the last frame's
           period field is q - r, not r. Stretches of 506, 1,151, 1,062 and 903 ms ended with
           frames of 4, 4, 3 and 2 ms; of 1,454, 1,685 and 740 ms with frames of 1, 5 and 5. */
        static const struct { clarus_ms d; int frames; int32_t last; } len[] = {
            { 506, 102, 4 }, { 1151, 231, 4 }, { 1062, 213, 3 }, { 903, 181, 2 },
            { 1454, 291, 1 }, { 1685, 337, 5 }, { 740, 148, 5 }, { 3, 1, 2 }, { 5, 1, 5 }, { 1, 1, 4 }
        };
        for (size_t i = 0; i < CLARUS_COUNT(len); i++) {
            one_stretch(t, g, &s1, len[i].d, 5);
            CHECK_EQ(ngot, len[i].frames);
            CHECK_EQ(last_ui, len[i].last);
        }

        /* `hello.`: 903 ms, 9,922 samples at 11,025 Hz and 7,216 at 8,000 Hz. */
        one_stretch(t, g, &s1, 903, 5);
        CHECK_EQ(nsamples_11k, 9922);
        CHECK_EQ(nsamples_8k, 7216);

        /* `Hello there. How are you?`: two stretches of 1,151 and 1,062 ms, 231 + 213 = 444
           frames, 230 * 55 + 44 + 212 * 55 + 33 = 24,387 samples; 17,736 at 8,000 Hz. */
        one_stretch(t, g, &s1, 1151, 5);
        int64_t first_11k = nsamples_11k, first_8k = nsamples_8k;
        int     first_frames = ngot;
        CHECK_EQ(first_11k, 12694);
        one_stretch(t, g, &s1, 1062, 5);
        CHECK_EQ(first_frames + ngot, 444);
        CHECK_EQ(first_11k + nsamples_11k, 24387);
        CHECK_EQ(first_8k + nsamples_8k, 17736);

        /* 1 ms period: 2,609 frames and 28,699 samples. A period of 1 never shortens a frame. */
        one_stretch(t, g, &s1, 2609, 1);
        CHECK_EQ(ngot, 2609);
        CHECK_EQ(last_ui, 1);
        CHECK_EQ(nsamples_11k, 28699);

        /* A request that gives period 0 defaults to 5 ms. */
        one_stretch(t, g, &s1, 506, 0);
        CHECK_EQ(ngot, 102);
        CHECK_EQ(last_ui, 4);

        /* A segment from x to y simply holds the grid times in [x, y): ceil(y/q) - ceil(x/q)
           frames, none for a segment shorter than a period that lies between two grid times. */
        clarus_request ra = { 0, 123, false, 5, &s1 }, rb = { 123, 127, false, 5, &s1 },
                    rd = { 127, 203, true, 5, &s1 };
        reset_counts();
        fill_tracks(t, -1);
        CHECK_EQ(clarus_framegen_request(g, t, &ra), 0);
        CHECK_EQ(ngot, 24);                                     /* ceil(123/5) = 25, cut to 120 */
        CHECK_EQ(clarus_framegen_request(g, t, &rb), 0);
        CHECK_EQ(ngot, 25);                                     /* the frame at 120 */
        CHECK_EQ(clarus_framegen_position(g), 125);
        CHECK_EQ(clarus_framegen_request(g, t, &rd), 0);
        CHECK_EQ(ngot, 41);                                     /* ceil(203/5) */
        CHECK_EQ(last_ui, 2);
    }

    /* What is refused, and a sink that stops the stretch. */
    {
        clarus_request r1 = { 0, 100, false, 5, &s1 }, bad = { -1, 5, false, 5, &s1 },
                    nosetup = { 0, 5, false, 5, NULL }, same = { 100, 100, true, 5, &s1 };
        CHECK_EQ(clarus_framegen_request(g, t, NULL), CLARUS_E_ARG);
        CHECK_EQ(clarus_framegen_request(g, t, &bad), CLARUS_E_ARG);
        CHECK_EQ(clarus_framegen_request(g, t, &nosetup), CLARUS_E_ARG);
        CHECK_EQ(clarus_framegen_request(g, NULL, &r1), CLARUS_E_ARG);
        bad.t0 = 0; bad.period_ms = -5;
        CHECK_EQ(clarus_framegen_request(g, t, &bad), CLARUS_E_ARG);
        CHECK(!clarus_framegen_is_open(g));

        reset_counts();
        fill_tracks(t, -1);
        stop_after = 3;
        CHECK_EQ(clarus_framegen_request(g, t, &r1), CLARUS_E_CANCELLED);
        CHECK_EQ(ngot, 3);
        CHECK(!clarus_framegen_is_open(g));
        CHECK_STR(order, "ORFFF");                              /* the fourth frame was refused */
        clarus_framegen_abandon(g);

        /* A final zero-length request is also degenerate and closes the stretch. */
        reset_counts();
        fill_tracks(t, -1);
        CHECK_EQ(clarus_framegen_request(g, t, &r1), 0);
        CHECK_EQ(clarus_framegen_request(g, t, &same), 0);
        CHECK_STR(order, "ORFFFFFFFFFFFFFFFFFFFF" "D");
        CHECK(!clarus_framegen_is_open(g));
        clarus_framegen_abandon(g);
    }

    /* The track store by itself. */
    {
        size_t n = 7;
        clarus_tracks_reset(t);
        CHECK_EQ(clarus_track_value(t, A, 10), 0);                 /* an empty track reads 0 */
        CHECK_EQ(clarus_track_last(t, A), 0);
        CHECK(clarus_track_points(t, A, &n) == NULL || n == 0);
        CHECK_EQ(n, 0);
        CHECK(!clarus_track_covers(t, A, 0));
        CHECK_EQ(clarus_track_append(t, CLARUS_TRACK_N, 0, 0), CLARUS_E_ARG);
        CHECK_EQ(clarus_track_append(t, -1, 0, 0), CLARUS_E_ARG);
        CHECK_EQ(clarus_track_append(t, A, -1, 0), CLARUS_E_ARG);
        CHECK_EQ(clarus_track_append(t, A, 0, CLARUS_TRACK_VMAX + 1), CLARUS_E_ARG);
        CHECK_EQ(clarus_track_append(t, A, 0, CLARUS_TRACK_VMIN - 1), CLARUS_E_ARG);
        CHECK_EQ(clarus_track_append(t, A, 5, CLARUS_TRACK_VMIN), 0);
        CHECK_EQ(clarus_track_append(t, A, 5, CLARUS_TRACK_VMAX), 0);     /* a step: the same time */
        CHECK_EQ(clarus_track_append(t, A, 4, 0), CLARUS_E_STATE);        /* earlier: refused      */
        CHECK_EQ(clarus_track_value(t, A, 5), CLARUS_TRACK_VMIN);         /* the value before it   */
        CHECK_EQ(clarus_track_value(t, A, 6), CLARUS_TRACK_VMAX);
        CHECK(clarus_track_covers(t, A, 5));
        CHECK(!clarus_track_covers(t, A, 6));
        /* Enough points to make a list grow more than once, read back whole. */
        for (int i = 0; i < 1000; i++)
            CHECK_EQ(clarus_track_append(t, B, 10 * i, i), 0);
        const clarus_tpoint *pts = clarus_track_points(t, B, &n);
        CHECK_EQ(n, 1000);
        CHECK(pts != NULL && pts[999].t == 9990 && pts[999].v == 999);
        CHECK_EQ(clarus_track_value(t, B, 4995), 499);             /* 499 + trunc(5 * 1 / 10) */
        CHECK_EQ(clarus_track_value(t, B, 4990), 499);
        CHECK_EQ(clarus_track_value(t, B, 0), 0);
        CHECK_EQ(clarus_track_value(t, B, 99999), 999);
        CHECK_EQ(clarus_track_last(t, B), 9990);
        CHECK_EQ(clarus_tracks_defined_through(t), 0);             /* 26 tracks are still empty */
        /* The store and the exported rule agree on every time, in order and out of it. */
        CHECK_EQ(clarus_track_hold(t, B, 12000, 999), 0);
        CHECK_EQ(clarus_track_append(t, B, 11000, 5), 0);
        CHECK_EQ(clarus_track_append(t, B, 13000, 105), 0);
        pts = clarus_track_points(t, B, &n);
        CHECK_EQ(n, 1003);
        int32_t frame[CLARUS_FRAME_N] = { 0 };
        int same = 1;
        for (clarus_ms ms = 0; ms <= 13100; ms += 7) {
            clarus_tracks_frame(t, ms, frame);
            int32_t want = clarus_points_value(pts, n, ms);
            if (clarus_track_value(t, B, ms) != want || frame[clarus_track_pos[B]] != want)
                same = 0;
        }
        CHECK(same);
        CHECK_EQ(clarus_track_value(t, B, 12000), 999);            /* the hold point's own time     */
        CHECK_EQ(clarus_track_value(t, B, 12001), 55);             /* 5 + trunc(1001 * 100 / 2000)  */
        /* Rewind into two equal timestamps and a hold. The next frame
           at the same time must still take the first point. */
        clarus_tracks_frame(t, 5, frame);
        CHECK_EQ(frame[clarus_track_pos[A]], CLARUS_TRACK_VMIN);
        clarus_tracks_frame(t, 5, frame);
        CHECK_EQ(frame[clarus_track_pos[A]], CLARUS_TRACK_VMIN);
        clarus_tracks_frame(t, 12000, frame);
        CHECK_EQ(frame[clarus_track_pos[B]], 999);
        clarus_tracks_frame(t, 12001, frame);
        CHECK_EQ(frame[clarus_track_pos[B]], 55);

        /* Append after exhausting the list. The old end becomes the
           first candidate, so the new point can change the slope. */
        clarus_tracks_frame(t, 14000, frame);
        CHECK_EQ(frame[clarus_track_pos[B]], 105);
        CHECK_EQ(clarus_track_append(t, B, 15000, 205), 0);
        clarus_tracks_frame(t, 14000, frame);
        CHECK_EQ(frame[clarus_track_pos[B]], 155);
        clarus_tracks_reset(t);
        CHECK_EQ(clarus_track_append(t, B, 3, 1), 0);              /* a reset forgets the order kept */
        CHECK_EQ(clarus_track_value(t, B, 99), 1);
        clarus_tracks_frame(t, 15000, frame);
        CHECK_EQ(frame[clarus_track_pos[A]], 0);
        CHECK_EQ(frame[clarus_track_pos[B]], 1);
    }

    clarus_framegen_destroy(g);
    clarus_tracks_destroy(t);
    clarus_tracks_destroy(NULL);
    clarus_framegen_destroy(NULL);
    return clarus_test_end();
}
