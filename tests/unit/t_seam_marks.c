/*
 * Mark placement rules (seam/marks.h), checked against exact sample offsets:
 *
 *   - `Hello`, mark, `there`, mark, `my`, mark, `friend.`, mark: boundaries at 357, 643, and
 *     838 ms, frames produced up to 355, 640, and 660 ms (3,905, 7,040, and 7,260 samples),
 *     marks at samples 3,927, 7,073, and 9,222; the fourth mark arrives at stretch end and is
 *     reported immediately;
 *   - the boundary at 357 ms placed with frames produced only up to 310 ms (62 frames of 55
 *     samples) lands on 3,928;
 *   - `Hello there. How are you?` is two stretches of 1,151 and 1,062 ms, the first 12,694
 *     samples long: a mark between the two sentences lands at sample 12,694;
 *   - a mark queued behind a waiting mark is counted from that mark, and a distance of zero
 *     behind a waiting mark lands on the same sample in FIFO order;
 *   - seven phoneme replies for segment starts 0, 123, 203, 357, 447, 611, and 706 ms at
 *     samples 0, 1,356, 2,233, 3,928, 4,917, 6,721, and 7,766 (matching the 5 ms request schedule);
 *   - with the wideband voice marks scale at 22,050 Hz (each frame has twice its samples, and
 *     each distance is floored at 22,050 Hz, so offsets need not be exact doubles of 11,025 Hz).
 */
#include "seam/marks.h"
#include "test.h"

enum { RATE = 11025 };

static clarus_mark index_mark(int32_t value)
{
    clarus_mark m;
    memset(&m, 0, sizeof m);
    m.kind = CLARUS_MK_INDEX;
    m.value = value;
    return m;
}

/* Produces samples up to N = target, stopping at nothing: the caller knows no mark is due before. */
static void run_to(clarus_marks *m, int64_t target)
{
    int64_t n = clarus_marks_samples(m);
    CHECK(target >= n);
    if (target > n) {
        CHECK(clarus_marks_room(m) >= (uint32_t)(target - n));
        clarus_marks_advance(m, (uint32_t)(target - n));
    }
    CHECK_EQ(clarus_marks_samples(m), target);
}

/* Produces samples until the next queued mark is due and takes it; returns the sample it fell on. */
static int64_t next_due(clarus_marks *m, clarus_mark *out)
{
    uint32_t room = clarus_marks_room(m);
    CHECK(room != UINT32_MAX);
    if (room == UINT32_MAX)
        return -1;
    clarus_marks_advance(m, room);
    CHECK(clarus_marks_due(m, out));
    return clarus_marks_samples(m);
}

int main(void)
{
    clarus_marks *m = NULL;
    clarus_mark   mk, got;
    int        rc;

    rc = clarus_marks_create(&m);
    CHECK_EQ(rc, 0);
    if (rc != 0 || m == NULL)
        return clarus_test_end();

    /* A mark before any text arrives at sample 0: nothing requested, nothing generated. */
    clarus_marks_reset(m);
    mk = index_mark(0);
    CHECK_EQ(clarus_marks_place(m, &mk, 0, 0, RATE), 0);
    CHECK_EQ(clarus_marks_room(m), 0);
    CHECK(clarus_marks_due(m, &got));
    CHECK_EQ(got.value, 0);
    CHECK_EQ(clarus_marks_samples(m), 0);

    /* Four-mark sequence on one stretch. */
    clarus_marks_reset(m);
    clarus_marks_stretch(m);
    run_to(m, 3905);
    mk = index_mark(1);
    CHECK_EQ(clarus_marks_place(m, &mk, 357, 355, RATE), 0);       /* 3,905 + floor(2 * 11.025)   */
    CHECK_EQ(next_due(m, &got), 3927);
    CHECK_EQ(got.value, 1);
    run_to(m, 7040);
    mk = index_mark(2);
    CHECK_EQ(clarus_marks_place(m, &mk, 643, 640, RATE), 0);       /* 7,040 + floor(3 * 11.025)   */
    CHECK_EQ(next_due(m, &got), 7073);
    run_to(m, 7260);
    mk = index_mark(3);
    CHECK_EQ(clarus_marks_place(m, &mk, 838, 660, RATE), 0);       /* 7,260 + floor(178 * 11.025) */
    CHECK_EQ(next_due(m, &got), 9222);
    CHECK_EQ(got.value, 3);
    /* The fourth mark stands after the last word. By the time it is placed the final request has
       been made and everything requested has been generated: E and G are both the stretch's end
       (its length does not matter here; 1,300 ms and 14,300 samples stand for it), so T == G and
       the mark is reported at once, at the sample the stretch ends on. */
    run_to(m, 14300);
    mk = index_mark(4);
    CHECK_EQ(clarus_marks_place(m, &mk, 1300, 1300, RATE), 0);
    CHECK_EQ(clarus_marks_room(m), 0);
    CHECK(clarus_marks_due(m, &got));
    CHECK_EQ(got.value, 4);
    CHECK_EQ(clarus_marks_samples(m), 14300);
    CHECK(!clarus_marks_due(m, &got));

    /* Same boundary, 357 ms, placed when frames had been produced only up to 310 ms (62 frames,
       3,410 samples) and the mark before it, at 203 ms, had been reached. */
    clarus_marks_reset(m);
    clarus_marks_stretch(m);
    run_to(m, 2000);
    mk = index_mark(10);
    CHECK_EQ(clarus_marks_place(m, &mk, 203, 195, RATE), 0);       /* K becomes 203 */
    (void)next_due(m, &got);
    run_to(m, 3410);
    mk = index_mark(11);
    CHECK_EQ(clarus_marks_place(m, &mk, 357, 310, RATE), 0);       /* B = max(203, 310) = 310 */
    CHECK_EQ(next_due(m, &got), 3928);                          /* 3,410 + floor(47 * 11.025) */

    /* Between two stretches of one utterance. The first stretch is 1,151 ms and 12,694 samples.
       Its closing pause had a phoneme mark placed at 706 ms (K = 706, long since reached). A mark
       that stands between the two sentences is placed after the final request of the first
       stretch and before the first request of the second, with E = G = 1,151: due at once, at
       sample 12,694. (With G taken as 0 there, it would be queued floor(445 * 11.025) = 4,906
       samples into the second stretch: the fault this case is here to catch.) */
    clarus_marks_reset(m);
    clarus_marks_stretch(m);
    run_to(m, 7700);
    mk = index_mark(20);
    mk.kind = CLARUS_MK_PHONEME;
    CHECK_EQ(clarus_marks_place(m, &mk, 706, 700, RATE), 0);       /* 7,700 + floor(6 * 11.025) = 7,766 */
    CHECK_EQ(next_due(m, &got), 7766);
    run_to(m, 12694);
    mk = index_mark(21);
    CHECK_EQ(clarus_marks_place(m, &mk, 1151, 1151, RATE), 0);
    CHECK_EQ(clarus_marks_room(m), 0);
    CHECK(clarus_marks_due(m, &got));
    CHECK_EQ(got.value, 21);
    CHECK_EQ(clarus_marks_samples(m), 12694);
    /* The second stretch begins: K goes back to 0; N runs on over the utterance. A phoneme mark
       for its first segment, placed before the first request with the stale E and G, is due at
       once as well. */
    mk = index_mark(22);
    mk.kind = CLARUS_MK_PHONEME;
    CHECK_EQ(clarus_marks_place(m, &mk, 1151, 1151, RATE), 0);
    CHECK(clarus_marks_due(m, &got));
    CHECK_EQ(clarus_marks_samples(m), 12694);
    clarus_marks_stretch(m);
    /* After the first request of the new stretch E and G are on its clock: a request to 120 ms
       of which 100 ms have been generated (20 frames, 1,100 samples). */
    run_to(m, 12694 + 1100);
    mk = index_mark(23);
    CHECK_EQ(clarus_marks_place(m, &mk, 120, 100, RATE), 0);       /* floor(20 * 11.025) = 220 */
    CHECK_EQ(next_due(m, &got), 12694 + 1100 + 220);

    /* Chains: a mark placed while another waits is counted from the waiting one, and a distance
       of nought behind a waiting mark is the same sample, in the order placed. */
    clarus_marks_reset(m);
    clarus_marks_stretch(m);
    run_to(m, 1000);
    mk = index_mark(30);
    CHECK_EQ(clarus_marks_place(m, &mk, 120, 100, RATE), 0);       /* due at 1,000 + 220            */
    mk = index_mark(31);
    CHECK_EQ(clarus_marks_place(m, &mk, 150, 100, RATE), 0);       /* B = K = 120: 330 after mark 30 */
    mk = index_mark(32);
    mk.silent = 1;
    CHECK_EQ(clarus_marks_place(m, &mk, 150, 100, RATE), 0);       /* T = K = 150: nought after 31   */
    CHECK_EQ(clarus_marks_room(m), 220);
    CHECK_EQ(next_due(m, &got), 1220);
    CHECK_EQ(got.value, 30);
    CHECK(!clarus_marks_due(m, &got));
    CHECK_EQ(next_due(m, &got), 1550);
    CHECK_EQ(got.value, 31);
    CHECK(clarus_marks_due(m, &got));                              /* the same sample */
    CHECK_EQ(got.value, 32);
    CHECK_EQ(got.silent, 1);
    CHECK_EQ(clarus_marks_samples(m), 1550);
    CHECK_EQ(clarus_marks_room(m), UINT32_MAX);

    /* Marks still queued when the engine has finished are handed over then, in order. */
    mk = index_mark(40);
    CHECK_EQ(clarus_marks_place(m, &mk, 400, 100, RATE), 0);
    mk = index_mark(41);
    CHECK_EQ(clarus_marks_place(m, &mk, 500, 100, RATE), 0);
    CHECK(clarus_marks_drain(m, &got));
    CHECK_EQ(got.value, 40);
    CHECK(clarus_marks_drain(m, &got));
    CHECK_EQ(got.value, 41);
    CHECK(!clarus_marks_drain(m, &got));

    /* Seven phoneme indices across `Hello there.`, placed just before each request. */
    {
        static const struct { clarus_ms E, G; int64_t N, at; } reply[] = {
            {   0,   0,    0,    0 },   /* nothing requested, nothing generated: at once         */
            { 123,   0,    0, 1356 },   /* the first request produced no frame: floor(123*11.025) */
            { 203, 195, 2145, 2233 },   /* 39 frames; + floor(8 * 11.025)                         */
            { 357, 310, 3410, 3928 },   /* 62 frames; + floor(47 * 11.025)                        */
            { 447, 445, 4895, 4917 },   /* 89 frames; + floor(2 * 11.025)                         */
            { 611, 610, 6710, 6721 },   /* 122 frames; + floor(1 * 11.025)                        */
            { 706, 700, 7700, 7766 }    /* 140 frames; + floor(6 * 11.025): the closing pause     */
        };
        clarus_marks_reset(m);
        for (size_t i = 0; i < CLARUS_COUNT(reply); i++) {
            run_to(m, reply[i].N);
            mk = index_mark((int32_t)i);
            mk.kind = CLARUS_MK_PHONEME;
            CHECK_EQ(clarus_marks_place(m, &mk, reply[i].E, reply[i].G, RATE), 0);
            if (i == 0) {
                CHECK(clarus_marks_due(m, &got));
                CHECK_EQ(clarus_marks_samples(m), 0);
                clarus_marks_stretch(m);                           /* the first request follows */
                continue;
            }
            if (i == CLARUS_COUNT(reply) - 1) {
                /* The closing pause gets two marks at the same instant, and the caller one
                   reply: the second is silent. */
                mk.silent = 1;
                CHECK_EQ(clarus_marks_place(m, &mk, reply[i].E, reply[i].G, RATE), 0);
            }
            CHECK_EQ(next_due(m, &got), reply[i].at);
            CHECK_EQ(got.value, (int32_t)i);
            CHECK_EQ(got.kind, CLARUS_MK_PHONEME);
            CHECK_EQ(got.silent, 0);
        }
        CHECK(clarus_marks_due(m, &got));                          /* the twin, at the same sample */
        CHECK_EQ(got.silent, 1);
        CHECK_EQ(clarus_marks_samples(m), 7766);
        CHECK(!clarus_marks_due(m, &got));
    }

    /* A pause inside a stretch gets a silent mark; the mark still takes its place in the queue,
       the stream is cut at it, and the marks after it are counted from it.
       Frames stand at 400 ms (4,400 samples); a pause is requested from 430, a word from 630. */
    clarus_marks_reset(m);
    clarus_marks_stretch(m);
    run_to(m, 4400);
    mk = index_mark(50);
    mk.kind = CLARUS_MK_PHONEME;
    mk.silent = 1;
    CHECK_EQ(clarus_marks_place(m, &mk, 430, 400, RATE), 0);       /* 4,400 + floor(30 * 11.025) = 4,730 */
    mk = index_mark(51);                                        /* an index mark before the word      */
    CHECK_EQ(clarus_marks_place(m, &mk, 630, 400, RATE), 0);       /* B = K = 430: 2,205 after the pause's */
    CHECK_EQ(clarus_marks_room(m), 330);
    CHECK_EQ(next_due(m, &got), 4730);
    CHECK_EQ(got.silent, 1);
    CHECK_EQ(next_due(m, &got), 6935);                          /* not 4,400 + floor(230 * 11.025) = 6,935
                                                                   by chance: the two floors add up here */
    /* ... and where they do not: 33 and 34 ms make 363 and 374 samples, 67 ms 738. */
    clarus_marks_reset(m);
    clarus_marks_stretch(m);
    mk = index_mark(52);
    CHECK_EQ(clarus_marks_place(m, &mk, 33, 0, RATE), 0);
    mk = index_mark(53);
    CHECK_EQ(clarus_marks_place(m, &mk, 67, 0, RATE), 0);
    CHECK_EQ(next_due(m, &got), 363);
    CHECK_EQ(next_due(m, &got), 737);                           /* 363 + 374, one before floor(67 * 11.025) */

    /* A mark behind a waiting one that has not been reached although the generator has passed
       its time: the distance is measured from the generated time (B = G, since G > K), and
       counted from the waiting mark's sample. */
    clarus_marks_reset(m);
    clarus_marks_stretch(m);
    mk = index_mark(54);
    CHECK_EQ(clarus_marks_place(m, &mk, 1000, 0, RATE), 0);        /* due at 11,025 */
    run_to(m, 11020);                                           /* 1,002 frames of 5 ms are 11,022: say 1,000 ms */
    mk = index_mark(55);
    CHECK_EQ(clarus_marks_place(m, &mk, 1010, 1005, RATE), 0);     /* K = 1,000 < G: floor(5 * 11.025) = 55 */
    CHECK_EQ(next_due(m, &got), 11025);
    CHECK_EQ(got.value, 54);
    CHECK_EQ(next_due(m, &got), 11080);
    CHECK_EQ(got.value, 55);

    /* A mark with nothing outstanding (T == G) is reported at once, at the present sample, also
       while an earlier mark still waits for a later one. */
    clarus_marks_reset(m);
    clarus_marks_stretch(m);
    mk = index_mark(56);
    CHECK_EQ(clarus_marks_place(m, &mk, 1000, 0, RATE), 0);        /* due at 11,025 */
    run_to(m, 11022);
    mk = index_mark(57);
    CHECK_EQ(clarus_marks_place(m, &mk, 1000, 1000, RATE), 0);     /* T = G = 1,000 */
    CHECK(clarus_marks_due(m, &got));
    CHECK_EQ(got.value, 57);
    CHECK_EQ(clarus_marks_samples(m), 11022);
    CHECK_EQ(next_due(m, &got), 11025);
    CHECK_EQ(got.value, 56);

    /* The wideband voice: the same rule with 22,050 Hz as the rate, every frame counting twice its
       samples. Inner marks double on aligned times; 20 ms gives floor(20 * 22.05) = 441. */
    clarus_marks_reset(m);
    clarus_marks_stretch(m);
    run_to(m, 2 * 3905);
    mk = index_mark(60);
    CHECK_EQ(clarus_marks_place(m, &mk, 357, 355, 22050), 0);
    CHECK_EQ(next_due(m, &got), 2 * 3927);
    run_to(m, 2 * 7040);
    CHECK_EQ(clarus_marks_place(m, &mk, 643, 640, 22050), 0);
    CHECK_EQ(next_due(m, &got), 2 * 7073);
    run_to(m, 2 * 7260);
    CHECK_EQ(clarus_marks_place(m, &mk, 838, 660, 22050), 0);
    CHECK_EQ(next_due(m, &got), 2 * 9222);
    clarus_marks_reset(m);
    clarus_marks_stretch(m);
    run_to(m, 2 * 1100);
    CHECK_EQ(clarus_marks_place(m, &mk, 120, 100, 22050), 0);
    CHECK_EQ(next_due(m, &got), 2 * 1100 + 441);                /* one later than twice 1,320 */
    /* At 8,000 Hz a millisecond is eight samples and nothing is rounded. */
    clarus_marks_reset(m);
    clarus_marks_stretch(m);
    run_to(m, 2840);                                            /* 71 frames of 40 */
    CHECK_EQ(clarus_marks_place(m, &mk, 357, 355, 8000), 0);
    CHECK_EQ(next_due(m, &got), 2856);

    /* A reset empties the queue and starts the count again; what is refused. */
    mk = index_mark(70);
    CHECK_EQ(clarus_marks_place(m, &mk, 900, 100, RATE), 0);
    clarus_marks_reset(m);
    CHECK_EQ(clarus_marks_samples(m), 0);
    CHECK_EQ(clarus_marks_room(m), UINT32_MAX);
    CHECK(!clarus_marks_due(m, &got));
    CHECK(!clarus_marks_drain(m, &got));
    CHECK_EQ(clarus_marks_place(m, &mk, 0, 0, 0), CLARUS_E_ARG);
    CHECK_EQ(clarus_marks_place(m, NULL, 0, 0, RATE), CLARUS_E_ARG);
    CHECK_EQ(clarus_marks_place(NULL, &mk, 0, 0, RATE), CLARUS_E_ARG);
    /* More marks than the queue first has room for, all waiting at once, come out in order.
       Each is 10 ms after the one before and is counted from it: floor(10 * 11.025) = 110
       samples every time, so the hundredth falls on 11,000 and not on floor(1000 * 11.025). */
    clarus_marks_stretch(m);
    for (int i = 0; i < 100; i++) {
        mk = index_mark(1000 + i);
        CHECK_EQ(clarus_marks_place(m, &mk, 10 * (i + 1), 0, RATE), 0);
    }
    for (int i = 0; i < 100; i++) {
        CHECK_EQ(next_due(m, &got), 110 * (i + 1));
        CHECK_EQ(got.value, 1000 + i);
    }

    clarus_marks_destroy(m);
    clarus_marks_destroy(NULL);
    return clarus_test_end();
}
