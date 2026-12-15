/*
 * Phoneme reporting API: eciGeneratePhonemes preconditions, multi-sentence output with inline
 * marks (no audio), room - 1 truncation with NUL termination, chunk-size invariance, queue
 * consumption preserving output buffer, throughput stability, and ECIMouthData index replies
 * (addressable below 4 GiB, 24 readable bytes, language dialect at offset 10, audio unchanged).
 */
#include "api.h"

static const char text[] = "One sentence here. Another one follows it! And a third? Yes, a fourth.";

/* The report of `text` with a mark between its sentences, at `room`. */
static void report(rec *r, ECIHand h, int room)
{
    char *buf = malloc((size_t)room);

    r->phon = buf;
    r->room = room;
    memset(buf, 0x55, (size_t)room);
    CHECK_EQ(eciAddText(h, "One sentence here. Another one follows it! "), 1);
    CHECK_EQ(eciInsertIndex(h, 42), 1);
    CHECK_EQ(eciAddText(h, "And a third? Yes, a fourth."), 1);
    CHECK_EQ(eciGeneratePhonemes(h, room, buf), 1);
    free(buf);
    r->phon = NULL;
}

static int room_ok = 1, room_now;

static int check_room(rec *r, int msg, long param)
{
    if (msg == eciPhonemeBuffer) {
        if (param < 1 || param > room_now - 1 || r->phon[param] != 0)
            room_ok = 0;
    }
    return 1;
}

int main(void)
{
    ECIHand h = new_reading_or_skip();
    rec r, first;
    char buf[64];

    rec_init(&r, h, 0);
    /* preconditions: a callback, mode 1, room of at least 2 (16.1) */
    CHECK_EQ(eciGeneratePhonemes(h, 64, buf), 0);               /* mode 0 */
    CHECK_EQ(eciSetParam(h, eciSynthMode, 1), 0);
    CHECK_EQ(eciGeneratePhonemes(h, 1, buf), 0);
    CHECK_EQ(eciGeneratePhonemes(h, 64, buf), 1);               /* an empty queue */
    CHECK_EQ(r.calls, 0);
    eciRegisterCallback(h, NULL, NULL);
    CHECK_EQ(eciAddText(h, "x"), 1);
    CHECK_EQ(eciGeneratePhonemes(h, 64, buf), 0);               /* no callback */
    CHECK_EQ(eciClearInput(h), 1);
    eciRegisterCallback(h, rec_callback, &r);

    /* the whole text, every sentence, its mark, and no waveform message */
    r.answer = check_room;
    room_now = 64;
    report(&r, h, 64);
    CHECK(room_ok);
    CHECK(r.nreport > 0);
    CHECK_EQ(r.n, 0);
    {
        int marks = 0, waves = 0;

        for (size_t i = 0; i < r.nev; i++) {
            marks += r.evs[i].msg == eciIndexReply && r.evs[i].param == 42;
            waves += r.evs[i].msg == eciWaveformBuffer;
        }
        CHECK_EQ(marks, 1);
        CHECK_EQ(waves, 0);
    }
    CHECK_EQ(eciGetIndex(h), 42);
    CHECK_EQ(eciSpeaking(h), 0);                                /* the queue is consumed */
    CHECK_EQ(eciSynthesize(h), 1);
    first = r;
    first.report = malloc(r.nreport + 1);
    memcpy(first.report, r.report, r.nreport + 1);

    /* the same report at every room */
    for (int room = 2; room <= 300; room += room < 8 ? 1 : 97) {
        rec_clear(&r);
        room_ok = 1;
        room_now = room;
        report(&r, h, room);
        CHECK(room_ok);
        CHECK_EQ(r.nreport, first.nreport);
        CHECK(r.nreport == first.nreport && memcmp(r.report, first.report, r.nreport) == 0);
    }
    r.answer = NULL;

    /* a sample buffer registered before is registered after, and speech works (16.1) */
    {
        short samples[512];

        CHECK_EQ(eciSetParam(h, eciSynthMode, 0), 1);
        free(r.buf);
        r.buf = samples;
        r.size = 512;
        CHECK_EQ(eciSetOutputBuffer(h, 512, samples), 1);
        CHECK_EQ(eciSetParam(h, eciSynthMode, 1), 0);
        rec_clear(&r);
        report(&r, h, 64);
        CHECK_EQ(r.n, 0);
        CHECK_EQ(eciSetParam(h, eciSynthMode, 0), 1);
        rec_clear(&r);
        say(h, text);
        CHECK(r.n > 0);
        CHECK_EQ(r.nreport, 0);

        /* phoneme index replies: records below 4 GiB, 24 bytes readable, the language at 10;
           they cut the stream and change no sample (16.3) */
        {
            int records = 0;

            {
                ECIHand g = new_reading_or_skip();
                rec q;
                int lang = eciGetParam(g, eciLanguageDialect);

                rec_init(&q, g, 512);
                CHECK_EQ(eciSetParam(g, eciWantPhonemeIndices, 1), 0);
                say(g, text);
                for (size_t i = 0; i < q.nev; i++) {
                    const uint8_t *rec24 = (const uint8_t *)q.evs[i].name;
                    ECIMouthData md;

                    if (q.evs[i].msg != eciPhonemeIndexReply)
                        continue;
                    records++;
                    CHECK(q.evs[i].param > 0 && (unsigned long)q.evs[i].param <= 0xFFFFFFFFul);
                    memcpy(&md, rec24, sizeof md);
                    CHECK_EQ(md.eciLanguageDialect, lang);
                    CHECK(rec24[22] == 0 && rec24[23] == 0);
                    CHECK(rec24[4] == 0);       /* a name of at most four bytes, then zeros */
                }
#if CLARUS_NO_LOW32
                CHECK_EQ(records, 0);   /* a record has no address to go to (api.h) */
#else
                CHECK(records > 0);
#endif
                /* the same text without them, on a fresh instance: the same samples */
                {
                    ECIHand p = new_reading_or_skip();
                    rec pr;

                    rec_init(&pr, p, 512);
                    say(p, text);
                    CHECK(same_pcm(&q, &pr));
                    eciDelete(p);
                    rec_free(&pr);
                }
                eciDelete(g);
                rec_free(&q);
            }
        }
        r.buf = NULL;
    }
    eciDelete(h);
    free(first.report);
    r.phon = NULL;
    free(r.pcm);
    free(r.report);
    free(r.evs);

    /* thousands of calls on one instance, and many instances each used once, at a steady rate */
    {
        int64_t t0, t1 = 0, t2;
        char out[256];

        h = new_reading_or_skip();
        rec_init(&r, h, 0);
        CHECK_EQ(eciSetParam(h, eciSynthMode, 1), 0);
        r.phon = out;
        t0 = now_ms();
        for (int i = 0; i < 3000; i++) {
            if (i == 1500)
                t1 = now_ms();
            CHECK_EQ(eciAddText(h, "word"), 1);
            CHECK_EQ(eciGeneratePhonemes(h, sizeof out, out), 1);
        }
        t2 = now_ms();
        CHECK(t2 - t1 <= 3 * (t1 - t0) + 50);
        eciDelete(h);
        rec_free(&r);
        t0 = now_ms();
        for (int i = 0; i < 1000; i++) {
            rec q;

            if (i == 500)
                t1 = now_ms();
            h = new_reading_or_skip();
            rec_init(&q, h, 0);
            q.phon = out;
            CHECK_EQ(eciSetParam(h, eciSynthMode, 1), 0);
            CHECK_EQ(eciAddText(h, "word"), 1);
            CHECK_EQ(eciGeneratePhonemes(h, sizeof out, out), 1);
            CHECK(q.nreport > 0);
            eciDelete(h);
            q.phon = NULL;
            rec_free(&q);
        }
        t2 = now_ms();
        CHECK(t2 - t1 <= 3 * (t1 - t0) + 50);
    }
    return finish("phoneme reporting ok");
}
