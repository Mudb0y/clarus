/*
 * tests/unit/t_engine_speak.c -- end-to-end US English synthesis, from plain and annotated text to
 * audio samples, with nothing forced (engine/engine.h):
 *
 *   an engine is made for the language and speaks an annotated text: samples, a phoneme reply
 *     for each sound and the closing pause, an index mark at its place, the end of the utterance
 *   chunking invariance: the same input in one piece and in several gives the same samples and
 *     the same events at the same offsets
 *   a unit of plain words is read and spoken, its mark inside its samples and before the next
 *     unit's (the refusal of engine/engine.h, ONE EXCEPTION, no longer arises in US English)
 *   the output kind: a text of two sentences reported whole, with its mark, and nothing spoken
 *   history: a second utterance is not the first, two instances given the same history agree,
 *     and clarus_core_renew makes the engine what a new one is
 *
 * Skips while a module on the path is a stub. The texts are our own.
 */
#include <stdlib.h>
#include <string.h>

#include "test.h"

#include "engine/engine.h"
#include "engine/trace.h"
#include "lang/lang.h"
#include "utt/ctl.h"

typedef struct rec {
    uint64_t hash;                  /* FNV-1a over samples and events, offsets included */
    long long samples;
    int phonemes, indices, reports, done;
    long long index_at[8];
    char report[2048];
    size_t nreport;
} rec;

static void mix(rec *r, const void *p, size_t n)
{
    const uint8_t *b = p;
    for (size_t i = 0; i < n; i++) {
        r->hash ^= b[i];
        r->hash *= 1099511628211ull;
    }
}

static int sink(void *ctx, const clarus_core_event *ev)
{
    rec *r = ctx;
    int32_t kind = (int32_t)ev->kind;
    if (ev->kind == CLARUS_EV_SAMPLES) {
        mix(r, ev->pcm, ev->n * sizeof *ev->pcm);
        r->samples += (long long)ev->n;
        return 0;
    }
    if (ev->kind == CLARUS_EV_CUT)
        return 0;                   /* where the stream is cut is the engine's to choose */
    mix(r, &kind, sizeof kind);
    mix(r, &r->samples, sizeof r->samples);
    mix(r, &ev->value, sizeof ev->value);
    if (ev->data != NULL)
        mix(r, ev->data, ev->n);
    switch (ev->kind) {
    case CLARUS_EV_PHONEME: r->phonemes++; break;
    case CLARUS_EV_INDEX:
        if (r->indices < 8)
            r->index_at[r->indices] = r->samples;
        r->indices++;
        break;
    case CLARUS_EV_REPORT:
        r->reports++;
        if (r->nreport + ev->n < sizeof r->report) {
            memcpy(r->report + r->nreport, ev->data, ev->n);
            r->nreport += ev->n;
        }
        break;
    case CLARUS_EV_DONE: r->done++; break;
    default: break;
    }
    return 0;
}

static uint32_t enus(void)
{
    for (int i = 0; i < clarus_lang_count(); i++)
        if (strcmp(clarus_lang_at(i)->tag, "enus") == 0)
            return clarus_lang_at(i)->id;
    return 0;
}

static clarus_core *make_as(rec *r, clarus_out_kind kind, const clarus_tap *tap)
{
    memset(r, 0, sizeof *r);
    r->hash = 1469598103934665603ull;
    clarus_core_cfg cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.language = enus();
    cfg.sink = sink;
    cfg.sink_ctx = r;
    cfg.tap = tap;
    clarus_core *e = NULL;
    CHECK_EQ(clarus_core_create(&cfg, &e), 0);
    CHECK_EQ(clarus_core_begin(e, kind), 0);
    clarus_ctl c;
    memset(&c, 0, sizeof c);
    c.kind = CLARUS_C_WANT_PHONEMES;
    c.value = 1;
    CHECK_EQ(clarus_core_put_ctl(e, &c), 0);
    return e;
}

static clarus_core *make(rec *r) { return make_as(r, CLARUS_OUT_SPEECH, NULL); }

/* A segment observer also sees the point log, without a point callback. */
static void check_log(void *ctx, const clarus_langdata *L, const clarus_stretch *s, uint32_t seg,
                      bool after, uint32_t first_frame, uint32_t nframes)
{
    unsigned *entries = ctx;
    const clarus_seg *g = &s->seg[seg];
    (void)L;
    (void)first_frame;
    (void)nframes;
    if (after)
        return;
    CHECK(!s->omit_point_log);
    CHECK(g->point0 + g->npoint <= s->nlog);
    for (uint32_t i = 0; i < g->npoint; i++) {
        const clarus_point *p = &s->log[g->point0 + i];
        if (p->track >= CLARUS_T_B1 && p->track <= CLARUS_T_B5 && (p->rule & 0xFFFFFFu))
            (*entries)++;
    }
}

static void text(clarus_core *e, const char *t)
{
    CHECK_EQ(clarus_core_put_text(e, (const uint8_t *)t, strlen(t), CLARUS_TX_ANNOT), 0);
}

static void mark(clarus_core *e, int32_t v)
{
    clarus_ctl c;
    memset(&c, 0, sizeof c);
    c.kind = CLARUS_C_MARK_INDEX;
    c.value = v;
    CHECK_EQ(clarus_core_put_ctl(e, &c), 0);
}

/* A force that replaces the set-up of the synthesiser and nothing else, and refuses it when asked
   (the driver then gives the unit up: engine.h, clarus_core_commit). */
typedef struct fail_ctx {
    bool     fail;                  /* refuse every set-up                                    */
    int64_t  fail_stretch;          /* or only those of the stretch with this index, if >= 0   */
} fail_ctx;

static int f_setup(void *c_, const clarus_stretch *s, uint32_t seg, clarus_setup *out)
{
    const fail_ctx *c = c_;
    (void)seg;
    if (c->fail || (c->fail_stretch >= 0 && (int64_t)s->index == c->fail_stretch))
        return 0;                   /* "no set-up": CLARUS_E_DATA */
    memset(out, 0, sizeof *out);
    out->SR = 11025; out->NF = 5; out->RS = 8; out->GV = -5; out->GH = 6; out->GF = 0; out->G0 = 4;
    out->OS = 0; out->time_scale = 100; out->volume = 100;
    return 1;
}

static clarus_core *make_failing(rec *r, fail_ctx *fc, clarus_force *f)
{
    memset(r, 0, sizeof *r);
    r->hash = 1469598103934665603ull;
    memset(f, 0, sizeof *f);
    f->ctx = fc;
    f->setup = f_setup;
    clarus_core_cfg cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.language = enus();
    cfg.sink = sink;
    cfg.sink_ctx = r;
    cfg.force = f;
    clarus_core *e = NULL;
    CHECK_EQ(clarus_core_create(&cfg, &e), 0);
    return e;
}

/* Our own words, each a pronunciation annotation. */
static const char *const ONE = "`[.1hE.0lo] `[.1Der], `[.2mi.1stR] `[.1tAt.0R].";
static const char *const TWO = "`[.1tIb] `[.1gHn].";

int main(void)
{
    uint32_t id = enus();
    if (id == 0) {
        printf("US English in this build is not implemented yet\n");
        return 77;
    }
    SKIP_IF_NOSYS(clarus_core_probe(id), "a module on US English's path");
    CHECK_EQ(clarus_core_probe(id), 0);

    /* An annotated text spoken, with a mark between its two sentences. */
    static rec a;
    clarus_core *e = make(&a);
    text(e, ONE);
    mark(e, 7);
    text(e, " ");
    text(e, TWO);
    CHECK_EQ(clarus_core_commit(e, 0), 0);
    CHECK(a.samples > 11025 / 2);
    CHECK_EQ(a.indices, 1);
    CHECK(a.index_at[0] > 0 && a.index_at[0] < a.samples);
    CHECK(a.phonemes >= 20);
    CHECK_EQ(a.done, 1);

    /* The same input in other pieces (an annotation lies inside one piece of text: text/input.h). */
    static rec b;
    clarus_core *f = make(&b);
    const char *p = ONE;
    size_t n = strlen(ONE);
    CHECK_EQ(clarus_core_put_text(f, (const uint8_t *)p, 12, CLARUS_TX_ANNOT), 0);
    CHECK_EQ(clarus_core_put_text(f, (const uint8_t *)p + 12, n - 12, CLARUS_TX_ANNOT), 0);
    mark(f, 7);
    text(f, " ");
    CHECK_EQ(clarus_core_put_text(f, (const uint8_t *)TWO, 9, CLARUS_TX_ANNOT), 0);
    CHECK_EQ(clarus_core_put_text(f, (const uint8_t *)TWO + 9, strlen(TWO) - 9, CLARUS_TX_ANNOT), 0);
    CHECK_EQ(clarus_core_commit(f, 0), 0);
    CHECK_EQ(b.samples, a.samples);
    CHECK(b.hash == a.hash);
    clarus_core_destroy(f);

    unsigned entries = 0;
    const clarus_tap tap = { .ctx = &entries, .segment = check_log };
    f = make_as(&b, CLARUS_OUT_SPEECH, &tap);
    text(f, ONE);
    mark(f, 7);
    text(f, " ");
    text(f, TWO);
    CHECK_EQ(clarus_core_commit(f, 0), 0);
    CHECK(entries > 0);
    CHECK_EQ(b.samples, a.samples);
    CHECK(b.hash == a.hash);
    clarus_core_destroy(f);

    /* History: the second utterance is not the first; another instance with the same history
       gives the same second utterance; a renewed engine gives the first again. */
    static rec a2;
    a2 = a;
    a.hash = 1469598103934665603ull;
    a.samples = 0;
    text(e, ONE);
    mark(e, 7);
    text(e, " ");
    text(e, TWO);
    CHECK_EQ(clarus_core_commit(e, 0), 0);
    uint64_t second = a.hash;
    CHECK(second != a2.hash);
    static rec c;
    f = make(&c);
    for (int k = 0; k < 2; k++) {
        c.hash = 1469598103934665603ull;
        c.samples = 0;
        text(f, ONE);
        mark(f, 7);
        text(f, " ");
        text(f, TWO);
        CHECK_EQ(clarus_core_commit(f, 0), 0);
    }
    CHECK(c.hash == second);
    clarus_core_destroy(f);
    CHECK_EQ(clarus_core_renew(e, id), 0);
    clarus_ctl on;
    memset(&on, 0, sizeof on);
    on.kind = CLARUS_C_WANT_PHONEMES;
    on.value = 1;
    CHECK_EQ(clarus_core_put_ctl(e, &on), 0);
    a.hash = 1469598103934665603ull;
    a.samples = 0;
    text(e, ONE);
    mark(e, 7);
    text(e, " ");
    text(e, TWO);
    CHECK_EQ(clarus_core_commit(e, 0), 0);
    CHECK(a.hash == a2.hash);
    clarus_core_destroy(e);

    /* Plain text spoken end-to-end: index marks arrive within the unit's samples before the next unit. */
    static rec d, s;
    clarus_core *g = make(&s);
    text(g, TWO);
    CHECK_EQ(clarus_core_commit(g, 0), 0);
    clarus_core_destroy(g);
    g = make(&d);
    text(g, "Plain words ");
    mark(g, 3);
    text(g, "here. ");
    text(g, TWO);
    CHECK_EQ(clarus_core_commit(g, 0), 0);
    CHECK_EQ(d.indices, 1);
    CHECK(d.samples > s.samples);
    CHECK(d.index_at[0] > 0 && d.index_at[0] < d.samples - s.samples);
    clarus_core_destroy(g);

    /* A mark arriving after a sentence is queued is placed at that sentence's end while the next
       sentence waits for commit; marks alone wait for commit in every utterance. */
    static rec m;
    clarus_core *k = make(&m);
    mark(k, 4);
    CHECK_EQ(m.indices, 0);
    text(k, ONE);
    text(k, " ");
    long long first = m.samples;
    mark(k, 5);
    text(k, "`[.1tIb] `[.1gHn] `[.1tIb]");
    if (first > 0) {                /* the sentence was taken up before the mark came */
        CHECK_EQ(m.indices, 2);
        CHECK_EQ(m.index_at[1], first);
        CHECK_EQ(m.samples, first);
    }
    CHECK_EQ(clarus_core_commit(k, 0), 0);
    CHECK_EQ(m.indices, 2);
    CHECK(m.samples > m.index_at[1]);
    CHECK_EQ(m.index_at[0], 0);
    mark(k, 6);
    CHECK_EQ(m.indices, 2);         /* a new utterance: nothing taken up yet */
    CHECK_EQ(clarus_core_commit(k, 0), 0);
    CHECK_EQ(m.indices, 3);
    clarus_core_destroy(k);

    /* The phoneme report: both sentences, the mark, no samples. */
    static rec r;
    clarus_core *h = make_as(&r, CLARUS_OUT_PHONEMES, NULL);
    text(h, ONE);
    mark(h, 9);
    text(h, " ");
    text(h, TWO);
    CHECK_EQ(clarus_core_commit(h, 0), 0);
    CHECK_EQ(r.samples, 0);
    CHECK_EQ(r.indices, 1);
    CHECK_EQ(r.reports, 2);
    r.report[r.nreport < sizeof r.report ? r.nreport : sizeof r.report - 1] = 0;
    CHECK(strstr(r.report, "hE") != NULL && strstr(r.report, "gHn") != NULL);
    CHECK_EQ(r.phonemes, 0);
    clarus_core_destroy(h);

    /* A text the engine could not speak is not a success (engine.h, clarus_core_commit): every
       unit given up and nothing delivered answers the error of the first, after the end of the
       utterance has been reported, and the engine then speaks the next utterance; some units
       spoken and some given up is 0 as before; nothing to speak is 0. */
    static rec x;
    static fail_ctx fc;
    static clarus_force fo;
    fc.fail = true;
    fc.fail_stretch = -1;
    clarus_core *w = make_failing(&x, &fc, &fo);
    text(w, ONE);
    mark(w, 7);
    CHECK_EQ(clarus_core_commit(w, 0), CLARUS_E_DATA);
    CHECK_EQ(x.samples, 0);
    CHECK_EQ(x.done, 1);
    fc.fail = false;
    text(w, TWO);
    CHECK_EQ(clarus_core_commit(w, 0), 0);
    CHECK(x.samples > 0);
    CHECK_EQ(x.done, 2);
    long long spoken = x.samples;
    CHECK_EQ(clarus_core_commit(w, 0), 0);           /* no text at all */
    CHECK_EQ(x.samples, spoken);
    CHECK_EQ(x.done, 3);
    fc.fail = true;
    text(w, TWO);
    CHECK_EQ(clarus_core_commit(w, 0), CLARUS_E_DATA);
    clarus_core_forget(w);                           /* what forget has left stays clean */
    fc.fail = false;
    CHECK_EQ(clarus_core_commit(w, 0), 0);
    clarus_core_destroy(w);

    fc.fail = false;
    w = make_failing(&x, &fc, &fo);
    fc.fail_stretch = 1;                            /* the second unit of the utterance */
    text(w, ONE);
    text(w, " ");
    text(w, TWO);
    CHECK_EQ(clarus_core_commit(w, 0), 0);
    CHECK(x.samples > 0);
    clarus_core_destroy(w);

    fc.fail_stretch = -1;
    fc.fail = true;                                 /* the phoneme report asks for no set-up */
    w = make_failing(&x, &fc, &fo);
    CHECK_EQ(clarus_core_begin(w, CLARUS_OUT_PHONEMES), 0);
    clarus_ctl wp;
    memset(&wp, 0, sizeof wp);
    wp.kind = CLARUS_C_WANT_PHONEMES;
    wp.value = 1;
    CHECK_EQ(clarus_core_put_ctl(w, &wp), 0);
    text(w, ONE);
    CHECK_EQ(clarus_core_commit(w, 0), 0);
    CHECK(x.reports > 0);
    clarus_core_destroy(w);
    return clarus_test_end();
}
