/*
 * Callback delivery protocol: required call ordering, callback invocation conditions (at most one
 * per eciSpeaking), handle pointer as first argument, waveform buffer sizes, buffer- and
 * mark-invariance of audio samples, exact mark offsets/ordering, leading and standalone marks,
 * 30 ms callback re-offer on return 0, NULL callback handling, and first-utterance determinism.
 */
#include <sched.h>

#include "api.h"

/* One utterance on a new instance with a buffer of `size`, delivered by `poll` or by eciSynchronize. */
static void speak_fresh(rec *r, int size, const char *const *pieces, const int *marks, int n, int poll)
{
    ECIHand h = new_reading_or_skip();

    rec_init(r, h, size);
    for (int i = 0; i < n; i++) {
        if (pieces[i] != NULL)
            CHECK_EQ(eciAddText(h, pieces[i]), 1);
        if (marks != NULL && marks[i] != 0)
            CHECK_EQ(eciInsertIndex(h, marks[i]), 1);
    }
    CHECK_EQ(eciSynthesize(h), 1);
    if (poll) {
        const int64_t deadline = now_ms() + 20000;

        for (;;) {
            int before = r->calls, s = eciSpeaking(h);

            CHECK(r->calls - before <= 1);      /* at most one message per eciSpeaking (7.2) */
            if (!s)
                break;
            if (now_ms() >= deadline) {
                fprintf(stderr, "buffer %d: %d callbacks, %zu samples\n", size, r->calls, r->n);
                CHECK(!"still speaking after 20 s of polling");
                break;
            }
            /* The worker can fill just four buffers before it needs another poll. A timed
               sleep on each empty poll can cost a Windows timer tick per four tiny buffers. */
            if (r->calls == before)
                sched_yield();
        }
    } else {
        CHECK_EQ(eciSynchronize(h), 1);
    }
    CHECK_EQ(eciSpeaking(h), 0);
    eciDelete(h);
}

static int offers, refusals;
static int64_t last_refusal, min_gap = 1 << 30;

/* Answers 0 to the first offer of every message, then 1. */
static int answer_once_later(rec *r, int msg, long param)
{
    int64_t t = now_ms();

    (void)r; (void)msg; (void)param;
    offers++;
    if (refusals < offers - refusals) {         /* every other offer: the first of each message */
        refusals++;
        last_refusal = t;
        return 0;
    }
    if (t - last_refusal < min_gap)
        min_gap = t - last_refusal;
    return 1;
}

/*
 * Mode 0 mark placement after complete sentences using pronunciation annotations: a mark following
 * a closed sentence arrives after every sample of that sentence and before any sample of the
 * following text (which uses plain words without periods so uncommitted sentence boundaries behave
 * consistently).
 */
static void mark_after_sentence(void)
{
    static const char first[] = "`[.1hE.0lo] `[.1Der]. ";
    static const char next[] = "and then some more words";
    ECIHand h = new_or_skip();
    rec alone, r;
    int64_t t0;

    /* The first sentence alone, committed: its length. */
    rec_init(&alone, h, 2048);
    CHECK_EQ(eciSetParam(h, eciInputType, 1), 0);
    say(h, first);
    eciDelete(h);
    if (alone.n == 0) {
        printf("pronunciation annotations give no samples in this build: the block is skipped\n");
        rec_free(&alone);
        return;
    }

    h = new_or_skip();
    rec_init(&r, h, 2048);
    CHECK_EQ(eciSetParam(h, eciInputType, 1), 0);
    CHECK_EQ(eciAddText(h, first), 1);
    CHECK_EQ(eciInsertIndex(h, 1), 1);
    CHECK_EQ(eciAddText(h, next), 1);
    t0 = now_ms();
    while (now_ms() - t0 < 2000 && !(r.nev > 0 && r.evs[r.nev - 1].msg == eciIndexReply))
        CHECK_EQ(eciSpeaking(h), 1);
    CHECK(r.nev > 0 && r.evs[r.nev - 1].msg == eciIndexReply);
    if (r.nev > 0 && r.evs[r.nev - 1].msg == eciIndexReply) {
        CHECK_EQ(r.evs[r.nev - 1].param, 1);
        CHECK_EQ(r.evs[r.nev - 1].at, alone.n);     /* the whole sentence, and nothing more */
        CHECK_EQ(r.n, alone.n);
        CHECK(memcmp(r.pcm, alone.pcm, alone.n * sizeof *r.pcm) == 0);
    }
    CHECK_EQ(eciSynchronize(h), 1);                 /* the next sentence still waits */
    CHECK_EQ(r.n, alone.n);
    CHECK_EQ(eciSpeaking(h), 1);
    CHECK_EQ(eciSynthesize(h), 1);
    CHECK_EQ(eciSynchronize(h), 1);
    CHECK(r.n > alone.n);
    CHECK_EQ(eciSpeaking(h), 0);
    CHECK_EQ(eciGetIndex(h), 1);
    eciDelete(h);
    rec_free(&r);
    rec_free(&alone);
}

int main(void)
{
    static const char *const one[] = { sentence };
    static const char *const marked[] = { "Hello", "there my", "friend. And", "more text" };
    static const int marks[] = { 1, 2, -7, 0 };
    static const char *const unmarked[] = { "Hello", "there my", "friend. And", "more text" };
    static const int sizes[] = { 1, 7, 512, 2048, 65536 };
    rec base, r;

    mark_after_sentence();      /* before the skip that plain text still takes */
    if (failures != 0)
        return finish("");

    /* ---- Call ordering ---- */
    {
        ECIHand h = new_reading_or_skip();
        short buf[64];

        CHECK_EQ(eciSetOutputBuffer(h, 64, buf), 0);            /* no callback yet */
        CHECK_EQ(eciAddText(h, "Too early."), 0);               /* nowhere to send samples */
        CHECK_EQ(eciSpeaking(h), 1);                            /* ... and the settings went down */
        rec_init(&r, h, 0);
        CHECK_EQ(eciSetOutputBuffer(h, 64, buf), 0);            /* refused while speaking */
        CHECK_EQ(eciSynthesize(h), 1);
        poll_idle(h);
        CHECK_EQ(eciSetOutputBuffer(h, -1, buf), 0);            /* non-positive buffer size */
        CHECK_EQ(eciSetOutputBuffer(h, 64, buf), 1);
        CHECK_EQ(eciSetOutputBuffer(h, 64, buf), 1);            /* again, harmless */
        CHECK_EQ(eciInsertIndex(h, 5), 1);
        CHECK_EQ(eciSetOutputDevice(h, 3), 0);                  /* speaking: refused */
        CHECK_EQ(eciSynthesize(h), 1);
        CHECK_EQ(eciSynchronize(h), 1);
        CHECK_EQ(eciSetOutputDevice(h, 3), 1);                  /* idle: nowhere, buffer dropped */
        CHECK_EQ(eciAddText(h, "x"), 0);
        CHECK_EQ(eciInsertIndex(h, 6), 0);
        eciDelete(h);
        rec_free(&r);
    }

    /* ---- one utterance, by polling and by eciSynchronize, at every buffer size ---- */
    speak_fresh(&base, 2048, one, NULL, 1, 1);
    CHECK(base.n > 0);
    CHECK_EQ(base.zero_waveform, 0);
    CHECK(base.max_waveform <= 2048);
    CHECK(pthread_equal(base.thread, pthread_self()));          /* on the caller's thread */
    CHECK(base.data_seen == &base);
    /* Every waveform message is full but the last before a cut. */
    for (size_t i = 0; i + 1 < base.nev; i++)
        if (base.evs[i].msg == eciWaveformBuffer && base.evs[i + 1].msg == eciWaveformBuffer)
            CHECK_EQ(base.evs[i].param, 2048);
    for (size_t s = 0; s < sizeof sizes / sizeof sizes[0]; s++) {
        speak_fresh(&r, sizes[s], one, NULL, 1, (int)(s & 1));
        CHECK(same_pcm(&r, &base));                             /* 7.4: whatever the size */
        CHECK(r.max_waveform <= sizes[s]);
        rec_free(&r);
    }

    /* ---- marks: exact places, in order, and no change to the samples (13.1) ---- */
    speak_fresh(&r, 1000, marked, marks, 4, 1);
    {
        rec plain;
        int seen = 0;

        speak_fresh(&plain, 333, unmarked, NULL, 4, 0);
        CHECK(same_pcm(&r, &plain));
        for (size_t i = 0; i < r.nev; i++) {
            if (r.evs[i].msg != eciIndexReply)
                continue;
            CHECK(seen < 3);
            if (seen < 3)
                CHECK_EQ(r.evs[i].param, marks[seen]);
            /* the stream is cut at a mark: the message before it is a part-filled buffer or none */
            seen++;
        }
        CHECK_EQ(seen, 3);
        rec_free(&plain);
    }
    rec_free(&r);
    /* A mark before any text comes before any sample; marks alone come on eciSynthesize; several
       at one place in the order inserted; getIndex follows them. */
    {
        ECIHand h = new_reading_or_skip();

        rec_init(&r, h, 256);
        CHECK_EQ(eciInsertIndex(h, 11), 1);
        CHECK_EQ(eciAddText(h, "Words."), 1);
        CHECK_EQ(eciSynthesize(h), 1);
        CHECK_EQ(eciSynchronize(h), 1);
        CHECK(r.nev > 0 && r.evs[0].msg == eciIndexReply && r.evs[0].param == 11 && r.evs[0].at == 0);
        CHECK_EQ(eciGetIndex(h), 11);
        rec_clear(&r);
        CHECK_EQ(eciInsertIndex(h, 21), 1);
        CHECK_EQ(eciInsertIndex(h, 0), 1);
        CHECK_EQ(eciInsertIndex(h, -2147483647 - 1), 1);
        CHECK_EQ(eciSynchronize(h), 1);         /* not committed: marks wait (they may not come) */
        CHECK_EQ(eciSynthesize(h), 1);
        CHECK_EQ(eciSynchronize(h), 1);
        CHECK_EQ(r.n, 0);
        CHECK_EQ(r.nev, 3);
        if (r.nev == 3) {
            CHECK_EQ(r.evs[0].param, 21);
            CHECK_EQ(r.evs[1].param, 0);
            CHECK_EQ(r.evs[2].param, -2147483647 - 1);          /* sign-extended into the long */
        }
        CHECK_EQ(eciGetIndex(h), -2147483647 - 1);
        /* First callback argument is the instance handle passed by the caller */
        CHECK(r.first_arg == h);
        eciDelete(h);
        rec_free(&r);
    }

    /* ---- Mode 0 sends complete sentences before eciSynthesize; final sentence waits ---- */
    {
        ECIHand h = new_reading_or_skip();
        int64_t t0;

        rec_init(&r, h, 2048);
        CHECK_EQ(eciAddText(h, "Hello there. "), 1);
        CHECK_EQ(eciInsertIndex(h, 1), 1);
        CHECK_EQ(eciAddText(h, "Second sentence here"), 1);
        t0 = now_ms();
        while (now_ms() - t0 < 2000) {
            CHECK_EQ(eciSpeaking(h), 1);        /* uncommitted input: speaking indefinitely */
            if (r.nev > 0 && r.evs[r.nev - 1].msg == eciIndexReply)
                break;
        }
        CHECK(r.nev > 0 && r.evs[r.nev - 1].msg == eciIndexReply);
        CHECK_EQ(eciSynchronize(h), 1);         /* returns once settled; remainder stays queued */
        CHECK_EQ(eciSpeaking(h), 1);
        CHECK_EQ(eciSynthesize(h), 1);
        CHECK_EQ(eciSynchronize(h), 1);
        CHECK_EQ(eciSpeaking(h), 0);
        eciDelete(h);
        rec_free(&r);
    }

    /* ---- the re-offer: 0 means "again in about 30 ms", nothing lost (7.6) ---- */
    {
        ECIHand h = new_reading_or_skip();
        int64_t t0;

        rec_init(&r, h, 4096);
        r.answer = answer_once_later;
        CHECK_EQ(eciInsertIndex(h, 3), 1);
        CHECK_EQ(eciAddText(h, sentence), 1);
        CHECK_EQ(eciSynthesize(h), 1);
        t0 = now_ms();
        CHECK_EQ(eciSpeaking(h), 1);            /* offered once and refused */
        CHECK_EQ(eciSpeaking(h), 1);            /* too soon: not offered again */
        CHECK(now_ms() - t0 >= 30 || offers <= 1);
        poll_idle(h);
        CHECK(same_pcm(&r, &base));
        CHECK(min_gap >= 29);
        CHECK(refusals > 1 && refusals == offers - refusals);
        CHECK_EQ(eciGetIndex(h), 3);
        eciDelete(h);
        rec_free(&r);
    }

    /* ---- a null callback: everything runs to completion and is discarded; marks still count ---- */
    {
        ECIHand h = new_reading_or_skip();

        rec_init(&r, h, 256);
        eciRegisterCallback(h, NULL, NULL);
        CHECK_EQ(eciInsertIndex(h, 9), 1);
        CHECK_EQ(eciAddText(h, "Discarded."), 1);
        CHECK_EQ(eciSynthesize(h), 1);
        CHECK_EQ(eciSynchronize(h), 1);
        CHECK_EQ(eciSpeaking(h), 0);
        CHECK_EQ(eciGetIndex(h), 9);
        CHECK_EQ(r.calls, 0);
        CHECK_EQ(eciSetOutputBuffer(h, 256, r.buf), 0);         /* refused without a callback */
        eciDelete(h);
        rec_free(&r);
    }

    /* ---- nothing is delivered without a driving call (7.2) ---- */
    {
        ECIHand h = new_reading_or_skip();

        rec_init(&r, h, 256);
        say(h, "");                             /* an empty string: accepted, adds nothing */
        CHECK_EQ(eciAddText(h, sentence), 1);
        CHECK_EQ(eciSynthesize(h), 1);
        sleep_ms(50);
        CHECK_EQ(r.calls, 0);
        CHECK_EQ(eciSynchronize(h), 1);
        CHECK(same_pcm(&r, &base) || r.n > 0);  /* a second utterance: not necessarily the first's */
        eciDelete(h);
        rec_free(&r);
    }
    rec_free(&base);
    return finish("callback protocol ok");
}
