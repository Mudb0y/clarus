/*
 * t_threads -- engines on threads: several speaking at once give what each gives alone; a cancel
 * from another thread stops a call within moments and leaves the engine as good as new; a cancel
 * racing calls never wedges an engine.
 */
#include <pthread.h>
#include <stdatomic.h>
#include <time.h>

#include "check.h"

static const char *const LONG_TEXT =
    "It was the best of times, it was the worst of times, it was the age of wisdom, it was the age "
    "of foolishness, it was the epoch of belief, it was the epoch of incredulity, it was the season "
    "of light, it was the season of darkness, it was the spring of hope, it was the winter of "
    "despair. We had everything before us, we had nothing before us.";

static double now(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static void sleep_ms(long ms)
{
    struct timespec t = { ms / 1000, (ms % 1000) * 1000000L };

    nanosleep(&t, NULL);
}

/* ---- several engines at once ------------------------------------------------------------------------ */

typedef struct {
    const char *language, *text;
    recorder    r;
    clarus_status st;
} job;

static void *speak_job(void *arg)
{
    job *j = arg;
    clarus_engine *e = rec_engine(j->language, &j->r);

    j->st = clarus_engine_speak(e, j->text, CLARUS_NUL_TERMINATED, 0);
    clarus_engine_free(e);
    return NULL;
}

static void concurrent(void)
{
    enum { N = 5 };
    static job alone[N], together[N];
    static const char *const langs[N] = { "pl-PL", "en-US", "de-DE", "fr-FR", "en-GB" };
    static const char *const texts[N] = {
        "Jest godzina ósma.", "The engines are independent.", "Die Maschinen sind unabhängig.",
        "Les moteurs sont indépendants.", "The engines are independent."
    };
    pthread_t th[N];

    for (int i = 0; i < N; i++) {
        alone[i].language = together[i].language = clarus_language_find(langs[i]) != NULL ? langs[i] : "en-US";
        alone[i].text = together[i].text = texts[i];
    }
    /* Polish voice 1 also uses the English family. Race its acoustic
       view against both complete dictionaries on a cold cache. */
    for (int i = 0; i < N; i++)
        CHECK(pthread_create(&th[i], NULL, speak_job, &together[i]) == 0);
    for (int i = 0; i < N; i++)
        pthread_join(th[i], NULL);
    for (int i = 0; i < N; i++) {
        speak_job(&alone[i]);
        CHECK_OK(alone[i].st);
        CHECK_OK(together[i].st);
        CHECK(alone[i].r.samples > 0 && alone[i].r.samples == together[i].r.samples);
        CHECK(memcmp(alone[i].r.pcm, together[i].r.pcm, alone[i].r.samples * sizeof(int16_t)) == 0);
        rec_clear(&alone[i].r);
        rec_clear(&together[i].r);
    }
}

/* ---- a cancel from elsewhere ------------------------------------------------------------------------ */

typedef struct {
    clarus_engine  *e;
    recorder        r;
    clarus_status   st;
    atomic_int      started;
    double          returned;
} speaker;

static void note_start(void *ctx, const clarus_event *ev)
{
    speaker *s = ctx;

    if (ev->type == CLARUS_EVENT_AUDIO)
        atomic_store(&s->started, 1);
}

static void *speak_long(void *arg)
{
    speaker *s = arg;

    s->st = clarus_engine_speak(s->e, LONG_TEXT, CLARUS_NUL_TERMINATED, 0);
    s->returned = now();
    return NULL;
}

static void cancel_from_elsewhere(void)
{
    static speaker s;
    pthread_t th;
    size_t all;
    double asked;

    atomic_init(&s.started, 0);
    s.e = rec_engine("en-US", &s.r);
    CHECK_OK(clarus_engine_speak(s.e, LONG_TEXT, CLARUS_NUL_TERMINATED, 0));
    all = s.r.samples;
    rec_clear(&s.r);
    s.r.hook = note_start;
    s.r.hook_ctx = &s;

    CHECK(pthread_create(&th, NULL, speak_long, &s) == 0);
    while (!atomic_load(&s.started))
        sleep_ms(1);
    asked = now();
    clarus_engine_cancel(s.e);
    pthread_join(th, NULL);
    CHECK_IS(s.st, CLARUS_ERR_CANCELLED);
    CHECK(s.r.ends == 0 && s.r.samples < all);
    CHECK(s.returned - asked < 0.5);
    rec_clear(&s.r);

    /* and then the engine is as good as new */
    s.r.hook = NULL;
    CHECK_OK(clarus_engine_speak(s.e, LONG_TEXT, CLARUS_NUL_TERMINATED, 0));
    CHECK(s.r.samples == all && s.r.ends == 1);
    rec_clear(&s.r);
    clarus_engine_free(s.e);
}

/* ---- cancels at random moments --------------------------------------------------------------------- */

typedef struct {
    clarus_engine *e;
    atomic_int     done;
} storm;

static void *cancel_storm(void *arg)
{
    storm *st = arg;

    while (!atomic_load(&st->done)) {
        clarus_engine_cancel(st->e);
        sleep_ms(3);
    }
    return NULL;
}

static void races(void)
{
    static recorder r;
    storm st;
    pthread_t th;
    size_t all;
    int cancelled = 0;

    st.e = rec_engine("en-US", &r);
    atomic_init(&st.done, 0);
    CHECK_OK(clarus_engine_speak(st.e, "One two three four five.", CLARUS_NUL_TERMINATED, 0));
    all = r.samples;
    rec_clear(&r);
    CHECK(pthread_create(&th, NULL, cancel_storm, &st) == 0);
    for (int i = 0; i < 60; i++) {
        clarus_status s = clarus_engine_speak(st.e, "One two three four five.", CLARUS_NUL_TERMINATED, 0);

        CHECK(s == CLARUS_OK || s == CLARUS_ERR_CANCELLED);
        if (s == CLARUS_OK)
            CHECK(r.samples == all && r.ends == 1);
        else
            cancelled++;
        rec_clear(&r);
    }
    atomic_store(&st.done, 1);
    pthread_join(th, NULL);
    CHECK(cancelled > 0);
    /* every cancel is spent: the engine speaks whole again */
    CHECK_OK(clarus_engine_speak(st.e, "One two three four five.", CLARUS_NUL_TERMINATED, 0));
    CHECK(r.samples == all && r.ends == 1);
    rec_clear(&r);
    clarus_engine_free(st.e);
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    concurrent();
    cancel_from_elsewhere();
    races();
    return check_end("t_threads");
}
