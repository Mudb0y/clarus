/*
 * tests/api/check.h -- what the interface tests of libclarus share: checks that count failures,
 * and a handler that records every event of an utterance. Header only; uses include/clarus.h and
 * the C library and nothing else.
 *
 * A test is run with the build directory as its one argument and exits 0 when every check held.
 */
#ifndef CLARUS_TEST_CHECK_H
#define CLARUS_TEST_CHECK_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "clarus.h"

static int check_failures;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond);               \
            check_failures++;                                                                      \
        }                                                                                          \
    } while (0)

/* expr is a clarus_status that must be `want`. */
#define CHECK_IS(expr, want)                                                                       \
    do {                                                                                           \
        clarus_status got_ = (expr), want_ = (want);                                               \
        if (got_ != want_) {                                                                       \
            fprintf(stderr, "%s:%d: %s is %d (%s), not %d (%s)\n", __FILE__, __LINE__, #expr,      \
                    (int)got_, clarus_status_string(got_), (int)want_, clarus_status_string(want_)); \
            check_failures++;                                                                      \
        }                                                                                          \
    } while (0)

#define CHECK_OK(expr) CHECK_IS(expr, CLARUS_OK)

/* The test's verdict, as its exit status. */
static inline int check_end(const char *name)
{
    if (check_failures != 0) {
        fprintf(stderr, "%s: %d checks failed\n", name, check_failures);
        return 1;
    }
    printf("%s: ok\n", name);
    return 0;
}

/* ---- recording an utterance --------------------------------------------------------------------- */

enum { REC_MAX_EVENTS = 4096 };

typedef struct {
    clarus_event_type type;
    uint64_t          offset;
    uint32_t          rate;
    size_t            count;
    int32_t           id;
    char              name[64];
    int               has_name;
} rec_event;

typedef struct {
    rec_event ev[REC_MAX_EVENTS];
    size_t    n;
    int16_t  *pcm;              /* CLARUS_FORMAT_S16 */
    float    *flt;              /* CLARUS_FORMAT_F32 */
    size_t    samples, cap;
    int       ends;
    int       stop_after_audio; /* answer CLARUS_STOP to the audio event of this number (1 the first) */
    int       audio_events;
    int       float_format;
    void    (*hook)(void *hook_ctx, const clarus_event *ev);
    void     *hook_ctx;
} recorder;

static inline void rec_clear(recorder *r)
{
    free(r->pcm);
    free(r->flt);
    memset(r, 0, sizeof *r);
}

static inline int rec_handler(void *user, const clarus_event *ev)
{
    recorder *r = user;
    rec_event *e;

    if (r->hook != NULL)
        r->hook(r->hook_ctx, ev);
    if (r->n < REC_MAX_EVENTS) {
        e = &r->ev[r->n++];
        memset(e, 0, sizeof *e);
        e->type = ev->type;
        e->offset = ev->offset;
        e->rate = ev->sample_rate;
        e->count = ev->sample_count;
        e->id = ev->id;
        if (ev->name != NULL) {
            e->has_name = 1;
            snprintf(e->name, sizeof e->name, "%s", ev->name);
        }
    }
    if (ev->type == CLARUS_EVENT_AUDIO) {
        r->audio_events++;
        if (r->samples + ev->sample_count > r->cap) {
            size_t cap = r->cap != 0 ? r->cap * 2 : 65536;

            while (cap < r->samples + ev->sample_count)
                cap *= 2;
            if (r->float_format) {
                float *f = realloc(r->flt, cap * sizeof *f);
                if (f == NULL)
                    return CLARUS_STOP;
                r->flt = f;
            } else {
                int16_t *p = realloc(r->pcm, cap * sizeof *p);
                if (p == NULL)
                    return CLARUS_STOP;
                r->pcm = p;
            }
            r->cap = cap;
        }
        if (r->float_format)
            memcpy(r->flt + r->samples, ev->samples, ev->sample_count * sizeof(float));
        else
            memcpy(r->pcm + r->samples, ev->samples, ev->sample_count * sizeof(int16_t));
        r->samples += ev->sample_count;
        if (r->stop_after_audio != 0 && r->audio_events == r->stop_after_audio)
            return CLARUS_STOP;
    }
    if (ev->type == CLARUS_EVENT_END)
        r->ends++;
    return CLARUS_CONTINUE;
}

/* How many recorded events are of a type. */
static inline size_t rec_count(const recorder *r, clarus_event_type type)
{
    size_t n = 0;

    for (size_t i = 0; i < r->n; i++)
        n += r->ev[i].type == type;
    return n;
}

/* A new engine for `language` recording into *r. */
static inline clarus_engine *rec_engine(const char *language, recorder *r)
{
    clarus_engine *e = NULL;

    if (clarus_engine_new(language, &e) != CLARUS_OK || e == NULL) {
        fprintf(stderr, "no engine for %s\n", language != NULL ? language : "(default)");
        exit(1);
    }
    if (r != NULL)
        (void)clarus_engine_set_handler(e, rec_handler, r);
    return e;
}

#endif /* CLARUS_TEST_CHECK_H */
