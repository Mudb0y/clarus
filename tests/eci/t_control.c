/*
 * Stopping, pausing, and callback reentrancy guards: eciStop timing on idle and speaking
 * instances, callback aborts, eciPause effects on eciSpeaking and eciSynchronize, mutating calls
 * refused inside callbacks and from concurrent threads during active calls, read-only getters
 * inside callbacks, eciDelete refused inside callbacks, and driving a second instance from a
 * callback.
 */
#include <stdatomic.h>

#include "api.h"

static const char long_text[] =
    "This is the first of several sentences. Here is the second one, a little longer than the first. "
    "And a third, so that there is plenty to stop in the middle of. A fourth. A fifth sentence ends it.";

/* ---- refusals from inside the callback ---- */

static ECIHand other;
static int inside_checked;

static int answer_inside(rec *r, int msg, long param)
{
    ECIHand h = r->h;
    char name[64];

    (void)param;
    if (msg != eciWaveformBuffer || inside_checked)
        return 1;
    inside_checked = 1;
    CHECK_EQ(eciSpeaking(h), 0);
    CHECK_EQ(eciStop(h), 0);
    CHECK_EQ(eciAddText(h, "x"), 0);
    CHECK_EQ(eciSynchronize(h), 0);
    CHECK_EQ(eciInsertIndex(h, 1), 0);
    CHECK_EQ(eciPause(h, 1), 0);
    CHECK_EQ(eciCopyVoice(h, 1, 0), 0);
    CHECK_EQ(eciClearInput(h), 0);
    CHECK_EQ(eciSetOutputBuffer(h, 16, r->buf), 0);
    CHECK_EQ(eciReset(h), 0);
    CHECK_EQ(eciSynthesize(h), 0);
    CHECK_EQ(eciSetParam(h, eciTextMode, 1), -1);
    CHECK_EQ(eciSetVoiceParam(h, 0, eciSpeed, 60), -1);
    CHECK_EQ(eciSetVoiceName(h, 9, "x"), 0);
    CHECK_EQ(eciTestPhrase(h), 0);
    CHECK(eciNewDict(h) == NULL);
    CHECK_EQ(eciGeneratePhonemes(h, 64, name), 0);
    CHECK_EQ(eciSetOutputDevice(h, 0), 0);
    CHECK(eciDelete(h) == NULL);                        /* refused: the instance lives on */
    eciRegisterCallback(h, NULL, NULL);                 /* not taken: delivery goes on */
    /* the getters answer */
    CHECK_EQ(eciGetParam(h, eciTextMode), 0);
    CHECK(eciGetVoiceParam(h, 0, eciSpeed) >= 0);
    CHECK_EQ(eciGetVoiceName(h, 0, name), 1);
    CHECK(eciGetIndex(h) == 0 || eciGetIndex(h) == 4);
    /* another instance is not affected: a whole utterance from in here */
    {
        rec o;

        rec_init(&o, other, 512);
        say(other, "From inside.");
        CHECK(o.n > 0);
        rec_free(&o);
    }
    return 1;
}

/* ---- refusals from a second thread ---- */

static atomic_int gate;             /* 1: the callback is waiting; 2: the second thread is done */

static int answer_blocking(rec *r, int msg, long param)
{
    (void)r; (void)param;
    if (msg == eciWaveformBuffer && atomic_load(&gate) == 0) {
        atomic_store(&gate, 1);
        while (atomic_load(&gate) != 2)
            sleep_ms(1);
    }
    return 1;
}

static void *second_thread(void *arg)
{
    ECIHand h = arg;
    char name[64];

    while (atomic_load(&gate) != 1)
        sleep_ms(1);
    CHECK_EQ(eciSpeaking(h), 0);
    CHECK_EQ(eciSetParam(h, eciTextMode, 1), -1);
    CHECK_EQ(eciStop(h), 0);                            /* and it stops nothing */
    CHECK_EQ(eciAddText(h, "x"), 0);
    CHECK_EQ(eciPause(h, 0), 0);
    CHECK_EQ(eciGetParam(h, eciTextMode), 0);
    CHECK_EQ(eciGetVoiceName(h, 0, name), 1);
    atomic_store(&gate, 2);
    return NULL;
}

static int abort_after;

static int answer_abort(rec *r, int msg, long param)
{
    (void)param;
    if (msg == eciWaveformBuffer && r->n > 0 && --abort_after <= 0)
        return 2;
    return 1;
}

static void *stop_thread(void *arg)
{
    CHECK_EQ(eciStop(arg), 1);
    return NULL;
}

static void *resume_later(void *arg)
{
    sleep_ms(60);
    CHECK_EQ(eciPause(arg, 0), 1);       /* from a second thread, none in a call (8.4) */
    return NULL;
}

int main(void)
{
    ECIHand h = new_reading_or_skip();
    rec r, whole;
    pthread_t t;

    rec_init(&whole, h, 1024);
    say(h, long_text);
    CHECK(whole.n > 0);
    eciDelete(h);

    /* ---- eciStop: idle; mid-utterance, within milliseconds; nothing after; a mark lost ---- */
    h = new_reading_or_skip();
    rec_init(&r, h, 1024);
    CHECK_EQ(eciStop(h), 1);
    CHECK_EQ(eciAddText(h, long_text), 1);
    CHECK_EQ(eciInsertIndex(h, 77), 1);
    CHECK_EQ(eciSynthesize(h), 1);
    while (r.n == 0)
        (void)eciSpeaking(h);
    {
        int64_t t0 = now_ms();
        int calls;

        CHECK_EQ(eciStop(h), 1);
        CHECK(now_ms() - t0 < 200);
        calls = r.calls;
        CHECK_EQ(eciSpeaking(h), 0);
        CHECK_EQ(eciSynchronize(h), 1);
        CHECK_EQ(r.calls, calls);
        CHECK_EQ(eciGetIndex(h), 0);
    }
    /* the next utterance is complete: as long as the same text spoken alone */
    rec_clear(&r);
    say(h, long_text);
    CHECK_EQ(r.n, whole.n);
    CHECK_EQ(eciGetIndex(h), 0);
    eciDelete(h);
    rec_free(&r);

    /* ---- an abort from the callback is a stop; the next utterance is spoken normally ---- */
    h = new_reading_or_skip();
    rec_init(&r, h, 512);
    r.answer = answer_abort;
    abort_after = 2;
    CHECK_EQ(eciAddText(h, long_text), 1);
    CHECK_EQ(eciInsertIndex(h, 5), 1);
    CHECK_EQ(eciSynthesize(h), 1);
    poll_idle(h);
    CHECK(r.n > 0 && r.n < whole.n);
    CHECK_EQ(eciGetIndex(h), 0);                        /* the mark was never reached */
    r.answer = NULL;
    rec_clear(&r);
    say(h, long_text);
    CHECK_EQ(r.n, whole.n);
    /* an abort inside eciSynchronize ends it */
    r.answer = answer_abort;
    abort_after = 1;
    rec_clear(&r);
    CHECK_EQ(eciAddText(h, long_text), 1);
    CHECK_EQ(eciSynthesize(h), 1);
    CHECK_EQ(eciSynchronize(h), 1);
    CHECK_EQ(eciSpeaking(h), 0);
    CHECK(r.n < whole.n);
    eciDelete(h);
    rec_free(&r);

    /* ---- eciPause ---- */
    h = new_reading_or_skip();
    rec_init(&r, h, 1024);
    CHECK_EQ(eciPause(h, 1), 1);                        /* idle, and it stays in force */
    CHECK_EQ(eciAddText(h, long_text), 1);
    CHECK_EQ(eciSynthesize(h), 1);
    for (int i = 0; i < 200; i++)
        CHECK_EQ(eciSpeaking(h), 1);
    CHECK_EQ(r.calls, 0);
    CHECK_EQ(eciSynchronize(h), 0);                     /* at once, while paused */
    CHECK_EQ(eciPause(h, 0), 1);
    CHECK_EQ(eciSynchronize(h), 1);
    CHECK(same_pcm(&r, &whole));                        /* nothing lost */
    /* paused halfway, resumed from another thread while this one polls */
    rec_clear(&r);
    CHECK_EQ(eciStop(h), 1);                            /* the first utterance's length again */
    CHECK_EQ(eciAddText(h, long_text), 1);
    CHECK_EQ(eciSynthesize(h), 1);
    while (r.n == 0)
        (void)eciSpeaking(h);
    CHECK_EQ(eciPause(h, 1), 1);
    {
        int calls = r.calls;

        for (int i = 0; i < 100; i++)
            CHECK_EQ(eciSpeaking(h), 1);
        CHECK_EQ(r.calls, calls);
    }
    pthread_create(&t, NULL, resume_later, h);
    sleep_ms(120);
    pthread_join(t, NULL);
    poll_idle(h);
    CHECK_EQ(r.n, whole.n);
    /* a stop lifts a pause */
    CHECK_EQ(eciPause(h, 1), 1);
    CHECK_EQ(eciStop(h), 1);
    rec_clear(&r);
    say(h, "After the pause.");
    CHECK(r.n > 0);
    eciDelete(h);
    rec_free(&r);

    /* ---- refused from inside the callback; another instance unaffected ---- */
    h = new_reading_or_skip();
    other = new_reading_or_skip();
    rec_init(&r, h, 256);
    r.answer = answer_inside;
    CHECK_EQ(eciAddText(h, long_text), 1);
    CHECK_EQ(eciInsertIndex(h, 4), 1);
    CHECK_EQ(eciSynthesize(h), 1);
    CHECK_EQ(eciSynchronize(h), 1);
    CHECK(inside_checked);
    CHECK_EQ(r.n, whole.n);                             /* delivered in full */
    CHECK_EQ(eciGetIndex(h), 4);
    eciDelete(other);
    eciDelete(h);
    rec_free(&r);

    /* ---- refused from a second thread while this one is inside eciSynchronize ---- */
    h = new_reading_or_skip();
    rec_init(&r, h, 256);
    r.answer = answer_blocking;
    CHECK_EQ(eciAddText(h, long_text), 1);
    CHECK_EQ(eciSynthesize(h), 1);
    pthread_create(&t, NULL, second_thread, h);
    CHECK_EQ(eciSynchronize(h), 1);
    pthread_join(t, NULL);
    CHECK_EQ(r.n, whole.n);                             /* the stop from there stopped nothing */
    /* between calls a second thread's stop is accepted */
    CHECK_EQ(eciAddText(h, long_text), 1);
    CHECK_EQ(eciSynthesize(h), 1);
    pthread_create(&t, NULL, stop_thread, h);
    pthread_join(t, NULL);
    poll_idle(h);
    eciDelete(h);
    rec_free(&r);

    /* ---- delete while speaking ---- */
    h = new_reading_or_skip();
    rec_init(&r, h, 256);
    CHECK_EQ(eciAddText(h, long_text), 1);
    CHECK_EQ(eciSynthesize(h), 1);
    CHECK_EQ(eciSpeaking(h), 1);
    CHECK(eciDelete(h) == NULL);
    rec_free(&r);

    rec_free(&whole);
    return finish("stopping, pausing, and reentrancy guards ok");
}
