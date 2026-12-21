/*
 * tests/unit/t_engine_core.c -- the engine core with every stage forced (engine/engine.h,
 * engine/trace.h), on a hand-made stretch: what needs no language or model data.
 *
 *   the readiness rule: an engine is refused while a module on the path is a stub, and made when
 *     every stage is forced; a language that is listed and not ready is one the build lacks
 *   the synthesiser call sequence: configure and open before the first request, a set_volume for
 *     every request, close at the end; one configure for two utterances; a mid-stretch change of
 *     the nine settings is configure and open with no close, one of the volume alone a flush
 *     and nothing more
 *   marks: a mark before a segment, one after the utterance, phoneme marks with replies and
 *     silent ones, each after exactly the samples before it
 *   a refused point is logged and the unit goes on
 *   the output kind: in phoneme output nothing is synthesised and the marks are reported
 *   cancel within one frame, and an engine that is usable after it; an abandoned unit likewise
 *   the carried state: forget leaves the synthesiser's state alone, renew discards it, and two
 *     instances do not influence each other
 *
 * The stretch is from tests/unit/t_utt_fixture.h, constructed for these checks.
 */
#include <stdlib.h>
#include <string.h>

#include "test.h"
#include "t_utt_fixture.h"

#include "engine/engine_int.h"
#include "engine/trace.h"
#include "lang/lang.h"
#include "model/feat.h"

/* ---- the forces ------------------------------------------------------------------------------- */

typedef struct ctx {
    int       plans_left;           /* stretches still to hand out, one an utterance */
    bool      gave;                 /* one was handed out in the utterance in hand */
    clarus_arena *a;
    clarus_setup su, su2;              /* su2 from segment `change` on, if change >= 0 */
    int       change;
    bool      refused_point;        /* hand over a point a track must refuse */
    bool      bad;                  /* a set-up outside the synthesiser's domain */
    /* what the taps and the sink saw */
    char      ops[4096];  size_t nops;
    int       refused, flushes;
    long long samples, after_cancel;
    uint64_t  hash;
    int       marks, replies, cuts, done, reports;
    long long index_at[8]; int nindex;
    bool      cancel_after_first;
    clarus_core *e;
    clarus_force force;
    clarus_tap   tap;
} ctx;

/* The fixture's stretch is 1,867 ms: 374 frames of 5 ms at 11,025 Hz, 55 samples each except the
   last, which the final request shortens to 3 ms, 33 samples. */
enum { FULL = 373 * 55 + 33 };

static int f_realise_none(void *c_, clarus_stretch *s, uint32_t word)
{
    (void)c_; (void)s; (void)word;
    return 0;
}

static int f_plan(void *c_, uint32_t utt, clarus_arena *a, clarus_stretch **out)
{
    ctx *c = c_;
    (void)utt;
    if (c->gave || c->plans_left <= 0) {
        c->gave = false;            /* the engine asks until it hears 0: the utterance is over */
        return 0;
    }
    c->plans_left--;
    c->gave = true;
    int rc = fx_build(a, out, CLARUS_CHK_TIMED);
    return rc != 0 ? rc : 1;
}

static void pt(clarus_point *out, int *n, int track, clarus_ms t, int32_t v)
{
    memset(&out[*n], 0, sizeof out[*n]);
    out[*n].track = (uint8_t)track;
    out[*n].t = t;
    out[*n].v = v;
    (*n)++;
}

static int f_f0(void *c_, const clarus_stretch *s, uint32_t seg, clarus_point *out, int cap, int *n)
{
    ctx *c = c_;
    (void)cap;
    *n = 0;
    if (seg >= s->nseg)
        return 1;
    pt(out, n, CLARUS_T_F0, s->seg[seg].start, 1000 + 10 * (int32_t)seg);
    if (c->refused_point && seg == 3)
        pt(out, n, CLARUS_T_F0, 0, 1200);          /* earlier than the track's last: refused */
    return 1;
}

static int f_targets(void *c_, const clarus_stretch *s, uint32_t seg, clarus_point *out, int cap, int *n)
{
    (void)c_; (void)cap;
    static const int32_t v[CLARUS_TRACK_N] = {
        0, 50, 50, 0, 0, 0, 0, 0, 500, 1500, 2500, 3500, 4500, 60, 90, 150, 200, 250,
        250, 250, 250, 250, 0, 0, 0, 0, 0, 0 };
    *n = 0;
    clarus_ms t = s->seg[seg].start;
    for (int tr = 1; tr < CLARUS_TRACK_N; tr++)
        pt(out, n, tr, t, tr == CLARUS_T_AV && s->seg[seg].kind != CLARUS_SEG_PHONE ? 0 : v[tr] + (int32_t)seg);
    return 1;
}

static int f_setup(void *c_, const clarus_stretch *s, uint32_t seg, clarus_setup *out)
{
    ctx *c = c_;
    (void)s;
    *out = c->change >= 0 && (int)seg >= c->change ? c->su2 : c->su;
    if (c->bad)
        out->SR = 9999;
    return 1;
}

/* An index mark (7) before segment 5, a named one after the utterance. */
static int f_marks(void *c_, const clarus_stretch *s, uint32_t seg, clarus_ctl *out, int cap, int *n)
{
    (void)c_; (void)cap;
    static const uint8_t name[3] = { 'e', 'n', 'd' };
    *n = 0;
    memset(out, 0, sizeof *out);
    if (s == NULL) {
        out->kind = CLARUS_C_MARK_STRING;
        out->ptr = name;
        out->len = 3;
        *n = 1;
    } else if (seg == 5) {
        out->kind = CLARUS_C_MARK_INDEX;
        out->value = 7;
        *n = 1;
    }
    return 1;
}

static int f_reply(void *c_, const clarus_stretch *s, uint32_t seg, uint8_t rec[24])
{
    (void)c_;
    const clarus_seg *g = &s->seg[seg];
    if (g->kind == CLARUS_SEG_PAUSE)
        return 0;
    rec[0] = g->kind == CLARUS_SEG_CLOSING_PAUSE ? 0xA4 : (uint8_t)('a' + g->sound);
    return 1;
}

static void t_synth(void *c_, clarus_synth_op op, const clarus_setup *su, const int32_t *frame, clarus_ms t,
                    uint32_t delivered)
{
    ctx *c = c_;
    (void)su; (void)frame; (void)t; (void)delivered;
    static const char letter[] = "NCVOFX";      /* create configure volume open frame close */
    if (op != CLARUS_OP_FRAME && c->nops + 1 < sizeof c->ops)
        c->ops[c->nops++] = letter[op];
    c->ops[c->nops] = 0;
}

static void t_point(void *c_, const clarus_stretch *s, const clarus_point *p)
{
    ctx *c = c_;
    (void)s;
    if (p->kind == CLARUS_PT_REFUSED)
        c->refused++;
}

static void t_request(void *c_, const clarus_stretch *s, uint32_t seg, clarus_ms t0, clarus_ms t1, bool final,
                      bool flushed)
{
    ctx *c = c_;
    (void)s; (void)seg; (void)t0; (void)t1; (void)final;
    c->flushes += flushed;
}

static int sink(void *c_, const clarus_core_event *ev)
{
    ctx *c = c_;
    switch (ev->kind) {
    case CLARUS_EV_SAMPLES:
        if (c->cancel_after_first && c->samples > 0)
            c->after_cancel += (long long)ev->n;
        c->samples += (long long)ev->n;
        for (size_t i = 0; i < ev->n; i++)
            c->hash = (c->hash ^ (uint16_t)ev->pcm[i]) * 1099511628211ull;
        if (c->cancel_after_first)
            clarus_core_cancel(c->e);
        break;
    case CLARUS_EV_INDEX:
        if (c->nindex < 8)
            c->index_at[c->nindex++] = c->samples;
        c->marks++;
        break;
    case CLARUS_EV_STRING:
        CHECK(ev->n == 3 && memcmp(ev->data, "end", 3) == 0);
        c->marks++;
        break;
    case CLARUS_EV_PHONEME:
        CHECK(ev->n == 24);
        c->replies++;
        break;
    case CLARUS_EV_CUT:     c->cuts++; break;
    case CLARUS_EV_REPORT:  c->reports++; break;
    case CLARUS_EV_DONE:    c->done++; break;
    default: break;
    }
    return 0;
}

static clarus_setup a_setup(void)
{
    clarus_setup su;
    memset(&su, 0, sizeof su);
    su.SR = 11025; su.NF = 5; su.RS = 8; su.GV = -5; su.GH = 6; su.GF = 0; su.G0 = 4; su.OS = 0;
    su.time_scale = 100; su.volume = 100;
    return su;
}

static clarus_core *make(ctx *c, int plans)
{
    memset(c, 0, sizeof *c);
    c->plans_left = plans;
    c->su = c->su2 = a_setup();
    c->change = -1;
    c->force.ctx = c;
    c->force.plan = f_plan;
    c->force.f0 = f_f0;
    c->force.targets = f_targets;
    c->force.setup = f_setup;
    c->force.marks = f_marks;
    c->force.reply = f_reply;
    c->force.period_ms = 5;
    c->tap.ctx = c;
    c->tap.synth = t_synth;
    c->tap.point = t_point;
    c->tap.request = t_request;
    clarus_core_cfg cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.language = 0;
    cfg.sink = sink;
    cfg.sink_ctx = c;
    cfg.force = &c->force;
    cfg.tap = &c->tap;
    clarus_core *e = NULL;
    int rc = clarus_core_create(&cfg, &e);
    CHECK_EQ(rc, 0);
    c->e = e;
    return e;
}

static void phonemes_on(clarus_core *e, int on)
{
    clarus_ctl k;
    memset(&k, 0, sizeof k);
    k.kind = CLARUS_C_WANT_PHONEMES;
    k.value = on;
    CHECK_EQ(clarus_core_put_ctl(e, &k), 0);
}

/* ---- the tests -------------------------------------------------------------------------------- */

static void test_readiness(void)
{
    const clarus_lang *lg = clarus_lang_at(0);
    CHECK(lg != NULL);
    int probe = clarus_core_probe(lg->id);
    clarus_core_cfg cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.language = lg->id;
    cfg.sink = sink;
    static ctx c;
    memset(&c, 0, sizeof c);
    cfg.sink_ctx = &c;
    clarus_core *e = (clarus_core *)&c;
    int rc = clarus_core_create(&cfg, &e);
    CHECK_EQ(rc, probe);                            /* the same rule, asked two ways */
    CHECK(rc != 0 || e != NULL);
    if (rc != 0) {
        CHECK(e == NULL);
        CHECK(rc == CLARUS_E_NOSYS || rc == CLARUS_E_DATA);
    }
    clarus_core_destroy(rc == 0 ? e : NULL);
    CHECK_EQ(clarus_core_probe(0x7F000000u), CLARUS_E_ARG);    /* no such language */

    /* Every stage forced: an engine is made whatever is still a stub, even for a language word
       the build lacks (a forced plan needs no language). */
    static ctx d;
    clarus_core *f = make(&d, 0);
    CHECK(f != NULL);
    clarus_core_destroy(f);
    /* A forced plan without a forced set-up asks the voice module. */
    make(&d, 0);
    clarus_core_destroy(d.e);
    d.force.setup = NULL;
    clarus_core *g = (clarus_core *)&d;
    cfg.language = 0;
    cfg.sink_ctx = &d;
    cfg.force = &d.force;
    rc = clarus_core_create(&cfg, &g);
    if (rc != 0)
        CHECK(g == NULL && (rc == CLARUS_E_NOSYS || rc == CLARUS_E_DATA));
    clarus_core_destroy(rc == 0 ? g : NULL);

    /* Stage B forced by `unit`, C by `realise`: a change of language to one that is listed and
       not ready is refused as one the build lacks would be. */
    make(&d, 0);
    clarus_core_destroy(d.e);
    d.force.plan = NULL;
    d.force.unit = f_plan;
    d.force.realise = f_realise_none;
    d.force.timing = NULL;
    cfg.language = lg->id;          /* stage B forced by `unit` still reads in a language */
    clarus_core *u = NULL;
    rc = clarus_core_create(&cfg, &u);
    if (rc == 0) {
        clarus_ctl k;
        memset(&k, 0, sizeof k);
        k.kind = CLARUS_C_LANGUAGE;
        k.value = (int32_t)lg->id;
        CHECK_EQ(clarus_core_put_ctl(u, &k), probe == 0 ? 0 : CLARUS_E_ARG);
        k.value = 0x7F000000;
        CHECK_EQ(clarus_core_put_ctl(u, &k), CLARUS_E_ARG);
        clarus_core_destroy(u);
    } else {
        CHECK(rc == CLARUS_E_NOSYS || rc == CLARUS_E_DATA);  /* timing is asked, and may be a stub */
    }
}

static void test_sequence(void)
{
    static ctx c;
    clarus_core *e = make(&c, 2);
    phonemes_on(e, 1);
    CHECK_EQ(clarus_core_commit(e, 0), 0);
    /* one stretch: configure, open, a volume for each of fifteen requests, close */
    CHECK_STR(c.ops, "COVVVVVVVVVVVVVVVX");
    CHECK_EQ(c.done, 1);
    CHECK_EQ(c.marks, 2);
    CHECK_EQ(c.flushes, 0);
    /* replies: twelve sounds and the closing pause; the two inner pauses are silent marks, and
       so is the closing pause's second */
    CHECK_EQ(c.replies, 12);
    CHECK(c.cuts >= 1);
    /* the frames: 1,867 ms at 5 ms a frame, the last one shortened: 373 frames of 55 samples and
       one of 2 ms */
    CHECK_EQ(c.samples, FULL);
    /* the index mark stands before segment 5, which starts at 530 ms: frames had been made up to
       there or behind it, and it is reported no later than the frame after */
    CHECK_EQ(c.nindex, 1);
    CHECK(c.index_at[0] >= 5843 - 55 && c.index_at[0] <= 5843 + 55);
    long long first = c.samples;
    uint64_t h1 = c.hash;

    /* a second utterance: no configure, the same samples count */
    c.nops = 0;
    c.samples = 0;
    c.hash = 0;
    CHECK_EQ(clarus_core_commit(e, 0), 0);
    CHECK_STR(c.ops, "OVVVVVVVVVVVVVVVX");
    CHECK_EQ(c.samples, first);
    CHECK(c.hash != h1 || c.hash == 0);          /* noise generators run independently per call */
    /* an utterance with nothing to say: no call at all, still the end */
    c.nops = 0;
    c.ops[0] = 0;
    CHECK_EQ(clarus_core_commit(e, 0), 0);
    CHECK_STR(c.ops, "");
    CHECK_EQ(c.done, 3);
    clarus_core_destroy(e);
}

static void test_changes(void)
{
    static ctx c;
    /* GV changes at segment 9: the flush's frames, then configure and open with no close */
    clarus_core *e = make(&c, 1);
    c.change = 9;
    c.su2.GV = -3;
    CHECK_EQ(clarus_core_commit(e, 0), 0);
    CHECK_STR(c.ops, "COVVVVVVVVVCOVVVVVVX");
    CHECK_EQ(c.flushes, 1);
    clarus_core_destroy(e);

    /* the volume alone: a flush and nothing else */
    e = make(&c, 1);
    c.change = 9;
    c.su2.volume = 150;
    CHECK_EQ(clarus_core_commit(e, 0), 0);
    CHECK_STR(c.ops, "COVVVVVVVVVVVVVVVX");
    CHECK_EQ(c.flushes, 1);
    clarus_core_destroy(e);
}

static void test_refused_and_kind(void)
{
    static ctx c;
    clarus_core *e = make(&c, 1);
    c.refused_point = true;
    CHECK_EQ(clarus_core_commit(e, 0), 0);
    CHECK_EQ(c.refused, 1);                      /* logged, and the unit went on to its end */
    CHECK_EQ(c.samples, FULL);
    clarus_core_destroy(e);

    /* phoneme output: the marks, nothing synthesised, the end */
    e = make(&c, 1);
    CHECK_EQ(clarus_core_begin(e, CLARUS_OUT_PHONEMES), 0);
    CHECK_EQ(clarus_core_commit(e, 0), 0);
    CHECK_EQ(c.samples, 0);
    CHECK_STR(c.ops, "");
    CHECK_EQ(c.marks, 2);
    CHECK_EQ(c.done, 1);
    CHECK_EQ(clarus_core_begin(e, 7), CLARUS_E_ARG);
    clarus_core_destroy(e);
}

static void test_cancel_and_abandon(void)
{
    static ctx c;
    clarus_core *e = make(&c, 2);
    c.cancel_after_first = true;
    CHECK_EQ(clarus_core_commit(e, 0), CLARUS_E_CANCELLED);
    CHECK(c.after_cancel <= 55);                 /* within one frame */
    CHECK_EQ(c.done, 0);
    clarus_core_forget(e);
    CHECK_EQ(clarus_core_carry(e), CLARUS_CARRY_BEFORE);
    c.cancel_after_first = false;
    c.gave = false;                              /* the stopped utterance never heard its 0 */
    c.samples = 0;
    CHECK_EQ(clarus_core_commit(e, 0), 0);        /* usable again */
    CHECK_EQ(c.samples, FULL);
    CHECK_EQ(c.done, 1);
    clarus_core_destroy(e);

    /* a set-up the synthesiser refuses: the unit is given up, and the next one is spoken */
    e = make(&c, 2);
    c.bad = true;
    CHECK(clarus_core_commit(e, 0) < 0);
    CHECK_EQ(c.done, 1);
    c.bad = false;
    c.gave = false;
    c.samples = 0;
    CHECK_EQ(clarus_core_commit(e, 0), 0);
    CHECK_EQ(c.samples, FULL);
    clarus_core_destroy(e);
}

/* What forget and renew do to the synthesiser's state, and two instances side by side. */
static int test_carried(void)
{
    static ctx a, b;
    uint64_t first, second;
    clarus_core *x = make(&a, 2);
    CHECK_EQ(clarus_core_commit(x, 0), 0);
    first = a.hash;
    a.hash = 0;
    CHECK_EQ(clarus_core_commit(x, 0), 0);
    second = a.hash;
    CHECK(first != second);
    clarus_core_destroy(x);

    clarus_core *y = make(&b, 2);
    CHECK_EQ(clarus_core_commit(y, 0), 0);
    CHECK_EQ(b.hash, first);
    clarus_core_forget(y);                        /* the noise generators run on */
    b.hash = 0;
    CHECK_EQ(clarus_core_commit(y, 0), 0);
    CHECK_EQ(b.hash, second);
    clarus_core_destroy(y);

    clarus_core *z = make(&b, 2);
    clarus_scratch *scratch = z->scratch;
    CHECK(scratch != NULL);
    CHECK_EQ(clarus_core_commit(z, 0), 0);
    CHECK_EQ(clarus_core_renew(z, 0), 0);         /* a new instance's first utterance again */
    CHECK(z->scratch == scratch);
    CHECK_EQ(clarus_core_renew(z, 0), 0);
    CHECK(z->scratch == scratch);
    b.hash = 0;
    CHECK_EQ(clarus_core_commit(z, 0), 0);
    CHECK_EQ(b.hash, first);
    CHECK_EQ(clarus_core_carry(z), CLARUS_CARRY_BEFORE);
    clarus_core_destroy(z);

    /* two instances made together, one speaking between the other's two utterances: each says
       what it says alone */
    static ctx p, q;
    clarus_core *m = make(&p, 2);
    clarus_core *n = make(&q, 2);
    CHECK_EQ(clarus_core_commit(m, 0), 0);
    CHECK_EQ(clarus_core_commit(n, 0), 0);
    q.hash = 0;
    CHECK_EQ(clarus_core_commit(m, 0), 0);
    CHECK_EQ(clarus_core_commit(n, 0), 0);
    CHECK_EQ(q.hash, second);
    clarus_core_destroy(m);
    clarus_core_destroy(n);
    return 0;
}

int main(void)
{
    test_readiness();
    test_sequence();
    test_changes();
    test_refused_and_kind();
    test_cancel_and_abandon();
    int rc = test_carried();
    if (rc != 0)
        return rc;
    return clarus_test_end();
}
