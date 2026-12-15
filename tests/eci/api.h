/*
 * tests/eci/api.h -- shared helpers for public ECI API black-box tests (exercising include/eci.h).
 * Tests restate expected constants/layouts independently of src/eci/api.c.
 *
 * Tests requiring audio skip cleanly when eciNew returns NULL (unready default language). All
 * structural and state-machine checks run across every build. Tests compare library behavior
 * for self-consistency (across buffer sizes, routes, and fresh instances).
 */
#ifndef API_TEST_H
#define API_TEST_H

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "eci.h"

/* 1 where the library has no memory below 4 GiB to lend (base/low32.h): a 64-bit Apple process,
   whose bottom 4 GiB is __PAGEZERO. There the three messages whose parameter is an address
   (eciPhonemeIndexReply, eciStringIndexReply, eciAudioIndexReply) are never sent. */
#if defined(__APPLE__) && UINTPTR_MAX > 0xFFFFFFFFu
#  define CLARUS_NO_LOW32 1
#else
#  define CLARUS_NO_LOW32 0
#endif

static int failures;

#define CHECK(cond) do { \
        if (!(cond)) { failures++; fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #cond); } \
    } while (0)
#define CHECK_EQ(got, want) do { \
        long long g_ = (long long)(intptr_t)(got), w_ = (long long)(intptr_t)(want); \
        if (g_ != w_) { failures++; \
            fprintf(stderr, "%s:%d: %s is %lld, expected %lld\n", __FILE__, __LINE__, #got, g_, w_); } \
    } while (0)

static inline int finish(const char *what)
{
    if (failures != 0) {
        fprintf(stderr, "%d checks failed\n", failures);
        return 1;
    }
    printf("%s\n", what);
    return 0;
}

/* The skip tests/run.zig accepts: the engine for the language is not there yet. */
static inline void skip_no_engine(void)
{
    printf("the engine for the build's first language is not implemented yet\n");
    exit(77);
}

static inline int64_t now_ms(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static inline void sleep_ms(int ms)
{
    struct timespec t = { ms / 1000, (long)(ms % 1000) * 1000000L };

    nanosleep(&t, NULL);
}

/* ---- a recording of everything the callback was given ----------------------------------------- */

enum { MAX_EVENTS = 1 << 16 };

typedef struct ev {
    int    msg;
    long   param;
    size_t at;              /* samples delivered before it */
    char   name[32];        /* messages 5 and 6; for 3, the phoneme's first byte in name[0] */
} ev;

typedef struct rec {
    ECIHand  h;
    short   *buf;
    int      size;
    int16_t *pcm;           /* every sample, concatenated */
    size_t   n, cap;
    uint8_t *report;        /* every phoneme-buffer byte, concatenated */
    size_t   nreport, capreport;
    char    *phon;          /* the phoneme buffer, for eciGeneratePhonemes */
    int      room;
    ev      *evs;
    size_t   nev;
    int      calls;         /* callbacks */
    int      max_waveform;  /* the largest waveform param seen */
    int      zero_waveform; /* waveform messages with param 0 */
    ECIHand  first_arg;     /* the first argument of the last callback */
    void    *data_seen;
    pthread_t thread;       /* the thread of the last callback */
    /* how to answer: by default 1. With `answer`, its result. */
    int    (*answer)(struct rec *r, int msg, long param);
    void    *user;
} rec;

static inline void grow(void **p, size_t *cap, size_t need, size_t elem)
{
    if (need > *cap) {
        size_t c = *cap ? *cap * 2 : 4096;

        while (c < need)
            c *= 2;
        *p = realloc(*p, c * elem);
        if (*p == NULL) {
            fprintf(stderr, "out of memory\n");
            exit(1);
        }
        *cap = c;
    }
}

static inline ECICallbackReturn rec_callback(ECIHand h, ECIMessage msg, long param, void *data)
{
    rec *r = data;
    int answer = 1;

    r->calls++;
    r->first_arg = h;
    r->data_seen = data;
    r->thread = pthread_self();
    if (r->answer != NULL)
        answer = r->answer(r, (int)msg, param);
    if (answer == 0)
        return eciDataNotProcessed;     /* nothing taken: it comes again */
    if (r->nev < MAX_EVENTS) {
        ev *e;

        e = &r->evs[r->nev++];
        memset(e, 0, sizeof *e);
        e->msg = (int)msg;
        e->param = param;
        e->at = r->n;
        if (msg == eciStringIndexReply || msg == eciAudioIndexReply)
            snprintf(e->name, sizeof e->name, "%s", (const char *)(uintptr_t)(unsigned long)param);
        if (msg == eciPhonemeIndexReply)
            memcpy(e->name, (const void *)(uintptr_t)(unsigned long)param, 24);     /* 24 readable */
    }
    if (msg == eciWaveformBuffer) {
        if (param == 0)
            r->zero_waveform++;
        if (param > r->max_waveform)
            r->max_waveform = (int)param;
        grow((void **)&r->pcm, &r->cap, r->n + (size_t)param, sizeof *r->pcm);
        memcpy(r->pcm + r->n, r->buf, (size_t)param * sizeof *r->pcm);
        r->n += (size_t)param;
    } else if (msg == eciPhonemeBuffer) {
        grow((void **)&r->report, &r->capreport, r->nreport + (size_t)param + 1, 1);
        memcpy(r->report + r->nreport, r->phon, (size_t)param);
        r->nreport += (size_t)param;
        r->report[r->nreport] = 0;
    }
    return answer == 2 ? eciDataAbort : eciDataProcessed;
}

/* A recorder on instance h, with a sample buffer of `size` (none if 0). The event list has a fixed
   allocation of MAX_EVENTS; later events are counted and not kept. */
static inline void rec_init(rec *r, ECIHand h, int size)
{
    memset(r, 0, sizeof *r);
    r->h = h;
    r->size = size;
    r->buf = calloc((size_t)size + 1, sizeof *r->buf);
    r->evs = calloc(MAX_EVENTS, sizeof *r->evs);
    if (r->buf == NULL || r->evs == NULL)
        exit(1);
    eciRegisterCallback(h, rec_callback, r);
    if (size > 0 && !eciSetOutputBuffer(h, size, r->buf)) {
        fprintf(stderr, "eciSetOutputBuffer refused a buffer of %d\n", size);
        failures++;
    }
}

/* Forget what was recorded, keep the set-up. */
static inline void rec_clear(rec *r)
{
    r->n = 0;
    r->nreport = 0;
    r->nev = 0;
    r->calls = 0;
    r->max_waveform = 0;
    r->zero_waveform = 0;
}

static inline void rec_free(rec *r)
{
    free(r->buf);
    free(r->pcm);
    free(r->report);
    free(r->evs);
    memset(r, 0, sizeof *r);
}

/* Drive delivery by polling, as most callers do, until the instance is idle. */
static inline void poll_idle(ECIHand h)
{
    int64_t t0 = now_ms();

    while (eciSpeaking(h))
        if (now_ms() - t0 > 20000) {
            fprintf(stderr, "still speaking after 20 s of polling\n");
            failures++;
            return;
        }
}

/* Say a text and wait for the whole of it. */
static inline void say(ECIHand h, const char *text)
{
    CHECK(eciAddText(h, text) == ECITrue);
    CHECK(eciSynthesize(h) == ECITrue);
    CHECK(eciSynchronize(h) == ECITrue);
}

/* The same samples, sample for sample. */
static inline int same_pcm(const rec *a, const rec *b)
{
    return a->n == b->n && (a->n == 0 || memcmp(a->pcm, b->pcm, a->n * sizeof *a->pcm) == 0);
}

/* An instance in the build's first language, or the skip. */
static inline ECIHand new_or_skip(void)
{
    ECIHand h = eciNewEx(NODEFINEDCODESET);

    if (h == NULL_ECI_HAND)
        skip_no_engine();
    return h;
}

/* Opens an instance in the first available language that reads plain text, or exits 77 (skip)
   if unimplemented languages speak pronunciation annotations only. */
static inline ECIHand new_reading_or_skip(void)
{
    static int reads;           /* asked once a process */
    ECIHand h;
    rec r;
    size_t n;

    if (reads)
        return new_or_skip();
    h = new_or_skip();
    rec_init(&r, h, 4096);
    eciAddText(h, "Hello.");
    eciSynthesize(h);
    eciSynchronize(h);
    n = r.n;
    eciRegisterCallback(h, NULL, NULL);
    rec_free(&r);
    eciDelete(h);
    if (n == 0) {
        printf("reading plain text in the build's first language is not implemented yet\n");
        exit(77);
    }
    reads = 1;
    return new_or_skip();
}

/* The languages of the build. */
static inline int languages(ECILanguageDialect *out, int cap)
{
    int n = cap;

    if (eciGetAvailableLanguages(out, &n) != 0)
        return 0;
    return n;
}

static const char sentence[] = "Hello there, my friend. How are you today? Fine.";

#endif /* API_TEST_H */
