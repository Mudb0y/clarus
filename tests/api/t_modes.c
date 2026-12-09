/*
 * Synthesis modes and parameter timing: mode 1 queueing matching mode 0 execution, eciClearInput,
 * switching back to mode 0 with pending queued items, mode 1 without an output buffer, applying
 * settings captured at call time, split mid-sentence utterances, mirrored parameters, and
 * annotation state drift cleared only by stop or voice-0 copy.
 */
#include "api.h"

/* Standard sequence: copy preset 1, text, mark, copy preset 2, text, mark, speed 90, text, mark. */
static void sequence(ECIHand h)
{
    CHECK_EQ(eciCopyVoice(h, 1, 0), 1);
    CHECK_EQ(eciAddText(h, "The first part is here."), 1);
    CHECK_EQ(eciInsertIndex(h, 1), 1);
    CHECK_EQ(eciCopyVoice(h, 2, 0), 1);
    CHECK_EQ(eciAddText(h, "The second part follows."), 1);
    CHECK_EQ(eciInsertIndex(h, 2), 1);
    CHECK(eciSetVoiceParam(h, 0, eciSpeed, 90) >= 0);
    CHECK_EQ(eciAddText(h, "And the third ends it."), 1);
    CHECK_EQ(eciInsertIndex(h, 3), 1);
}

static int same_events(const rec *a, const rec *b)
{
    if (a->nev != b->nev)
        return 0;
    for (size_t i = 0; i < a->nev; i++)
        if (a->evs[i].msg != b->evs[i].msg || (a->evs[i].msg != eciWaveformBuffer
                                               && (a->evs[i].param != b->evs[i].param
                                                   || a->evs[i].at != b->evs[i].at)))
            return 0;
    return 1;
}

/* One sentence on a fresh instance, after `prep`. */
static void fresh(rec *r, void (*prep)(ECIHand), const char *text)
{
    ECIHand h = new_reading_or_skip();

    rec_init(r, h, 4096);
    if (prep != NULL)
        prep(h);
    say(h, text);
    eciDelete(h);
}

static void prep_annot(ECIHand h) { CHECK_EQ(eciSetParam(h, eciInputType, 1), 0); }

int main(void)
{
    ECIHand h;
    rec a, b;

    /* ---- 6.4: mode 0 and mode 1 say the same sequence alike ---- */
    h = new_reading_or_skip();
    rec_init(&a, h, 1024);
    sequence(h);
    CHECK_EQ(eciSynthesize(h), 1);
    CHECK_EQ(eciSynchronize(h), 1);
    eciDelete(h);

    h = new_reading_or_skip();
    rec_init(&b, h, 1024);
    CHECK_EQ(eciSetParam(h, eciSynthMode, 1), 0);
    sequence(h);
    CHECK_EQ(eciSpeaking(h), 0);                /* queued elements do not count (8.1) */
    CHECK_EQ(eciSynchronize(h), 1);             /* at once, nothing spoken (6.2) */
    CHECK_EQ(b.calls, 0);
    CHECK_EQ(eciSynthesize(h), 1);
    CHECK_EQ(eciSynchronize(h), 1);
    CHECK(a.n > 0);
    CHECK(same_pcm(&a, &b));
    CHECK(same_events(&a, &b));
    CHECK_EQ(eciGetIndex(h), 3);

    /* eciClearInput withdraws the queue; in mode 0 it withdraws nothing */
    rec_clear(&b);
    CHECK_EQ(eciAddText(h, "Withdrawn."), 1);
    CHECK_EQ(eciInsertIndex(h, 9), 1);
    CHECK_EQ(eciClearInput(h), 1);
    CHECK_EQ(eciSynthesize(h), 1);
    CHECK_EQ(eciSynchronize(h), 1);
    CHECK_EQ(b.calls, 0);
    CHECK_EQ(eciSetParam(h, eciSynthMode, 0), 1);
    CHECK_EQ(eciAddText(h, "Kept."), 1);
    CHECK_EQ(eciClearInput(h), 1);
    CHECK_EQ(eciSynthesize(h), 1);
    CHECK_EQ(eciSynchronize(h), 1);
    CHECK(b.n > 0);

    /* 6.3: a queue left from mode 1 goes first, in order, when mode 0 adds text */
    rec_clear(&b);
    CHECK_EQ(eciSetParam(h, eciSynthMode, 1), 0);
    CHECK_EQ(eciInsertIndex(h, 31), 1);
    CHECK_EQ(eciSetParam(h, eciSynthMode, 0), 1);
    CHECK_EQ(eciInsertIndex(h, 32), 1);
    CHECK_EQ(eciSynthesize(h), 1);
    CHECK_EQ(eciSynchronize(h), 1);
    CHECK_EQ(b.nev, 2);
    if (b.nev == 2) {
        CHECK_EQ(b.evs[0].param, 31);
        CHECK_EQ(b.evs[1].param, 32);
    }

    /* Mode 1 with no output buffer: eciSynthesize returns 0, drops queue, stays idle */
    CHECK_EQ(eciSetOutputBuffer(h, 0, NULL), 1);
    CHECK_EQ(eciSetParam(h, eciSynthMode, 1), 0);
    CHECK_EQ(eciAddText(h, "Nowhere to go."), 1);   /* merely queued */
    CHECK_EQ(eciSynthesize(h), 0);
    CHECK_EQ(eciSpeaking(h), 0);
    CHECK_EQ(eciSynchronize(h), 1);
    CHECK_EQ(eciSetOutputBuffer(h, 1024, b.buf), 1);
    rec_clear(&b);
    CHECK_EQ(eciSynthesize(h), 1);
    CHECK_EQ(eciSynchronize(h), 1);
    CHECK_EQ(b.calls, 0);                           /* nothing was left of it */
    eciDelete(h);
    rec_free(&a);
    rec_free(&b);

    /* ---- 4.4: a change after eciAddText does not change how that text is said ---- */
    for (int mode = 0; mode < 2; mode++) {
        h = new_reading_or_skip();
        rec_init(&a, h, 1024);
        CHECK_EQ(eciSetParam(h, eciSynthMode, mode), 0);
        CHECK_EQ(eciAddText(h, "Said at the speed in force."), 1);
        CHECK(eciSetVoiceParam(h, 0, eciSpeed, 120) >= 0);
        CHECK_EQ(eciSynthesize(h), 1);
        CHECK_EQ(eciSynchronize(h), 1);
        eciDelete(h);
        fresh(&b, NULL, "Said at the speed in force.");
        CHECK(same_pcm(&a, &b));
        rec_free(&a);
        rec_free(&b);
    }

    /* ---- 4.4: a word never continues from one call into the next ---- */
    {
        static const char *const parts[] = { "Hello", "there, my", "friend." };

        h = new_reading_or_skip();
        rec_init(&a, h, 1024);
        for (int i = 0; i < 3; i++)
            CHECK_EQ(eciAddText(h, parts[i]), 1);
        CHECK_EQ(eciSynthesize(h), 1);
        CHECK_EQ(eciSynchronize(h), 1);
        eciDelete(h);
        fresh(&b, NULL, "Hello there, my friend.");
        CHECK(same_pcm(&a, &b));
        rec_free(&a);
        rec_free(&b);
    }

    /* ---- 6.1: committed in mid-sentence, it is two utterances ---- */
    h = new_reading_or_skip();
    rec_init(&a, h, 1024);
    CHECK_EQ(eciAddText(h, "Hello there"), 1);
    CHECK_EQ(eciSynthesize(h), 1);
    CHECK_EQ(eciAddText(h, " my friend."), 1);
    CHECK_EQ(eciSynthesize(h), 1);
    CHECK_EQ(eciSynchronize(h), 1);
    eciDelete(h);
    fresh(&b, NULL, "Hello there my friend.");
    CHECK(!same_pcm(&a, &b));
    rec_free(&a);
    rec_free(&b);

    /* ---- 11.6: what annotations do to the getters ---- */
    h = new_reading_or_skip();
    rec_init(&a, h, 1024);
    CHECK_EQ(eciSetParam(h, eciInputType, 1), 0);
    {
        int speed = eciGetVoiceParam(h, 0, eciSpeed), pitch;
        char name[64];

        say(h, "Faster `vs%+10 now `v2 and in another voice.");
        CHECK_EQ(eciGetVoiceParam(h, 0, eciSpeed), speed);          /* relative: not mirrored */
        CHECK_EQ(eciGetVoiceName(h, 0, name), 1);
        CHECK(strcmp(name, "Adult Male 1") == 0);                   /* a preset: not mirrored */
        say(h, "`vs80 Absolute `vb300 numbers `ts1 spelled `da1 abbreviations.");
        CHECK_EQ(eciGetVoiceParam(h, 0, eciSpeed), 80);
        CHECK_EQ(eciGetVoiceParam(h, 0, eciPitchBaseline), 100);    /* above the range: the top */
        CHECK_EQ(eciGetParam(h, eciTextMode), 1);
        CHECK_EQ(eciGetParam(h, eciDictionary), 0);                 /* inverted, as always */
        /* in real-world units both copies are kept in step */
        CHECK_EQ(eciSetParam(h, eciRealWorldUnits, 1), 0);
        say(h, "`vs200 In words a minute.");
        CHECK_EQ(eciGetVoiceParam(h, 0, eciSpeed), 200);
        CHECK_EQ(eciSetParam(h, eciRealWorldUnits, 0), 1);
        CHECK_EQ(eciGetVoiceParam(h, 0, eciSpeed), 58);
        pitch = eciGetVoiceParam(h, 0, eciPitchBaseline);
        /* with annotations off nothing is noted */
        CHECK_EQ(eciSetParam(h, eciInputType, 0), 1);
        say(h, "`vb10 read aloud.");
        CHECK_EQ(eciGetVoiceParam(h, 0, eciPitchBaseline), pitch);
    }
    eciDelete(h);
    rec_free(&a);

    /* ---- 6.5: an in-text change the getters do not show outlasts its utterance ---- */
    {
        static const char plain[] = "This is a plain sentence for counting.";
        rec base;
        size_t fast;

        fresh(&base, prep_annot, plain);
        h = new_reading_or_skip();
        rec_init(&a, h, 4096);
        CHECK_EQ(eciSetParam(h, eciInputType, 1), 0);
        say(h, plain);
        CHECK_EQ(a.n, base.n);
        rec_clear(&a);
        say(h, "`vs%+50 This is a plain sentence for counting.");
        fast = a.n;
        CHECK(fast != base.n);
        rec_clear(&a);
        say(h, plain);                                  /* still fast */
        CHECK_EQ(a.n, fast);
        CHECK(eciSetVoiceParam(h, 0, eciSpeed, eciGetVoiceParam(h, 0, eciSpeed)) >= 0);
        rec_clear(&a);
        say(h, plain);                                  /* no effect: nothing changed */
        CHECK_EQ(a.n, fast);
        {
            int s = eciGetVoiceParam(h, 0, eciSpeed);

            CHECK(eciSetVoiceParam(h, 0, eciSpeed, s + 1) >= 0);
            CHECK(eciSetVoiceParam(h, 0, eciSpeed, s) >= 0);
        }
        rec_clear(&a);
        say(h, plain);                                  /* the value at the next eciAddText counts */
        CHECK_EQ(a.n, fast);
        CHECK_EQ(eciStop(h), 1);                        /* a stop sends everything again */
        rec_clear(&a);
        say(h, plain);
        CHECK_EQ(a.n, base.n);
        rec_clear(&a);
        say(h, "`vs%+50 This is a plain sentence for counting.");
        CHECK_EQ(eciCopyVoice(h, 1, 0), 1);             /* and so does a copy onto voice 0 */
        rec_clear(&a);
        say(h, plain);
        eciDelete(h);
        /* That was the second utterance since stop; carry propagates between consecutive
           utterances, so compare against a second utterance of the same sentence at voice 1. */
        h = new_reading_or_skip();
        rec_init(&b, h, 4096);
        prep_annot(h);
        say(h, plain);
        rec_clear(&b);
        say(h, plain);
        eciDelete(h);
        CHECK_EQ(a.n, b.n);
        CHECK(a.n != fast);
        rec_free(&b);
        rec_free(&a);
        rec_free(&base);
    }
    return finish("synthesis modes and parameter timing ok");
}
