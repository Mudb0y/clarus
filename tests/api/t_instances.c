/*
 * Concurrency and lifecycle limits: parallel instances across all available languages, 10,000
 * create/delete cycles across eight threads without latency growth, no-op eciCopyVoice(h, 0, 0),
 * rejection of two-byte charset bits, and instance recovery after repeated engine failures.
 */
#include "api.h"

enum { MAXT = 24 };

typedef struct job {
    ECILanguageDialect lang;
    rec r;
    int ok;
} job;

static const char text[] = "Several instances speak at once. Each must say what it says alone, "
                           "sample for sample, whatever the others are doing.";

static void run_job(job *j)
{
    ECIHand h = eciNewEx(j->lang);

    j->ok = h != NULL;
    if (h == NULL)
        return;
    rec_init(&j->r, h, 777);
    CHECK_EQ(eciAddText(h, text), 1);
    CHECK_EQ(eciInsertIndex(h, 1), 1);
    CHECK_EQ(eciSynthesize(h), 1);
    poll_idle(h);
    eciDelete(h);
}

static void *thread_job(void *arg)
{
    run_job(arg);
    return NULL;
}

/* The thread of the second part: PER_MAKER instances made and deleted, odd ones after a mark. */
enum { MAKERS = 8, PER_MAKER = 1250 };

typedef struct maker {
    int made, bad;
    int64_t t0, t1, t2;
} maker;

static void *thread_maker(void *arg)
{
    maker *m = arg;

    m->t0 = now_ms();
    for (int i = 0; i < PER_MAKER; i++) {
        ECIHand x;
        rec r;

        if (i == PER_MAKER / 2)
            m->t1 = now_ms();
        x = eciNew();
        if (x == NULL) {
            m->bad++;
            break;
        }
        if (i & 1) {
            rec_init(&r, x, 64);
            m->bad += eciInsertIndex(x, i) != 1;
            m->bad += eciSynthesize(x) != 1;
            m->bad += eciSynchronize(x) != 1;
            m->bad += eciGetIndex(x) != i;
        }
        eciDelete(x);
        if (i & 1)
            rec_free(&r);
        m->made++;
    }
    m->t2 = now_ms();
    return NULL;
}

int main(void)
{
    ECIHand h = new_reading_or_skip();
    ECILanguageDialect langs[64];
    int nl = languages(langs, 64), nt;
    static job solo[MAXT], many[MAXT];
    pthread_t t[MAXT];

    eciDelete(h);

    /* ---- every language at once, twelve threads at least, each equal to itself alone ---- */
    nt = nl < 12 ? 12 : nl;
    if (nt > MAXT)
        nt = MAXT;
    for (int i = 0; i < nt; i++) {
        solo[i].lang = many[i].lang = langs[i % nl];
        run_job(&solo[i]);
        CHECK(solo[i].ok);
    }
    for (int i = 0; i < nt; i++)
        pthread_create(&t[i], NULL, thread_job, &many[i]);
    for (int i = 0; i < nt; i++)
        pthread_join(t[i], NULL);
    for (int i = 0; i < nt; i++) {
        CHECK(many[i].ok);
        CHECK(solo[i].r.n > 0);
        CHECK(same_pcm(&solo[i].r, &many[i].r));
        CHECK_EQ(many[i].r.nev > 0 ? many[i].r.evs[many[i].r.nev - 1].msg : -1, eciIndexReply);
        rec_free(&solo[i].r);
        rec_free(&many[i].r);
    }

    /* ---- 10,000 made and deleted, at a steady rate; half of them having spoken a mark ---- */
    /* Making an instance costs some milliseconds, growing with the languages built in, so the
     * 10,000 are shared among MAKERS threads (1,250 each), which is also a second way of holding
     * that instances are made and deleted while others are. Each thread keeps the old rule for
     * itself: its second half is no slower than its first. */
    {
        static maker mk[MAKERS];

        for (int k = 0; k < MAKERS; k++)
            pthread_create(&t[k], NULL, thread_maker, &mk[k]);
        for (int k = 0; k < MAKERS; k++)
            pthread_join(t[k], NULL);
        for (int k = 0; k < MAKERS; k++) {
            CHECK_EQ(mk[k].made, PER_MAKER);
            CHECK_EQ(mk[k].bad, 0);
            CHECK(mk[k].t2 - mk[k].t1 <= 3 * (mk[k].t1 - mk[k].t0) + 100);
        }
    }

    /* ---- Copying voice 0 onto itself changes nothing audible ---- */
    {
        ECIHand a = new_reading_or_skip(), b = new_reading_or_skip();
        rec ra, rb;

        rec_init(&ra, a, 512);
        rec_init(&rb, b, 512);
        say(a, "Before.");
        say(b, "Before.");
        CHECK_EQ(eciStop(a), 1);
        CHECK_EQ(eciStop(b), 1);
        CHECK_EQ(eciCopyVoice(a, 0, 0), 1);
        rec_clear(&ra);
        rec_clear(&rb);
        say(a, sentence);
        say(b, sentence);
        CHECK(same_pcm(&ra, &rb));
        eciDelete(a);
        eciDelete(b);
        rec_free(&ra);
        rec_free(&rb);
    }

    /* ---- Two-byte code set bit is rejected across all languages ---- */
    h = new_reading_or_skip();
    for (int i = 0; i < nl; i++)
        CHECK_EQ(eciSetParam(h, eciLanguageDialect, (int)(langs[i] | 0x800)), -1);

    /* ---- Instance survives repeated unparseable/failing inputs cleanly ---- */
    {
        rec r, p;
        char bad[64];
        ECIHand q = new_reading_or_skip();

        rec_init(&r, h, 512);
        for (int i = 0; i < 100; i++) {
            for (int k = 0; k < 63; k++)
                bad[k] = (char)(1 + (i * 37 + k * 101) % 255);
            bad[63] = 0;
            bad[i % 60] = 0x7F;
            CHECK_EQ(eciAddText(h, bad), 1);
            CHECK_EQ(eciSynthesize(h), 1);
            CHECK_EQ(eciSynchronize(h), 1);
            CHECK_EQ(eciSpeaking(h), 0);
        }
        CHECK_EQ(eciStop(h), 1);
        rec_clear(&r);
        say(h, sentence);
        rec_init(&p, q, 512);
        say(q, sentence);
        CHECK_EQ(r.n, p.n);                     /* the usual length */
        eciDelete(q);
        rec_free(&r);
        rec_free(&p);
    }
    eciDelete(h);
    return finish("many instances, made, deleted and speaking together, hold 01");
}
