/*
 * engine/out.c -- frame-generator event sink: synthesiser lifecycle driver (docs/DESIGN.md),
 * 16-bit wrapping and output resampling, and exact sample-level mark scheduling.
 *
 * Marks are counted in one stream and samples are delivered in another. The scheduler
 * (seam/marks.h) counts in the synthesiser's stream, or in the 22,050 Hz stream when the wideband
 * voice is in effect (each synthesiser sample is then two positions). A mark that stands before
 * position n of that stream is reported before sample map(n) of the caller's: n itself at the two
 * native rates, ceil(n * R / 11025) or ceil(n * R / 22050) above them (clarus_resample_map). The
 * output samples a push produces are held in a small queue and handed to the sink only as far as
 * map of the scheduler's count, so that a mark due at a position the converter has passed by part
 * of an input sample still finds the samples before it delivered and none after.
 *
 * Contract: engine/engine.h.
 */
#include <stdlib.h>
#include <string.h>

#include "engine/engine_int.h"

/* ---- buffers ------------------------------------------------------------------------------- */

static int grow(void **p, size_t *cap, size_t want, size_t elem)
{
    if (want <= *cap)
        return 0;
    size_t n = *cap != 0 ? *cap : 256;
    while (n < want)
        n *= 2;
    void *q = realloc(*p, n * elem);
    if (q == NULL)
        return CLARUS_E_NOMEM;
    *p = q;
    *cap = n;
    return 0;
}

bool clarus_eng_wide(const clarus_core *e)
{
    return e->wideband && e->out_rate > CLARUS_RESAMPLE_IN_RATE;
}

static bool converted(const clarus_core *e) { return e->out_rate > CLARUS_RESAMPLE_IN_RATE; }

/* The output samples that stand before position n of the stream marks are counted in. */
static int64_t map(const clarus_core *e, int64_t n)
{
    return converted(e) && e->rs != NULL ? clarus_resample_map(e->rs, n) : n;
}

int clarus_eng_out_init(clarus_core *e)
{
    int rc;
    if ((rc = clarus_tracks_create(&e->tracks)) != 0 ||
        (rc = clarus_framegen_create(&e->gen, clarus_eng_fg_sink, e)) != 0 ||
        (rc = clarus_marks_create(&e->marks)) != 0 || (rc = clarus_synth_create(&e->synth)) != 0)
        return rc;
    e->configured = false;
    e->need_create = false;
    return clarus_eng_set_output(e, e->out_rate, e->wideband);
}

void clarus_eng_out_fini(clarus_core *e)
{
    clarus_tracks_destroy(e->tracks);
    clarus_framegen_destroy(e->gen);
    clarus_marks_destroy(e->marks);
    clarus_synth_destroy(e->synth);
    clarus_wide_destroy(e->wide);
    clarus_resample_destroy(e->rs);
    free(e->raw);
    free(e->wraw);
    free(e->fifo);
    free(e->ftime);
    free(e->mk);
    clarus_buf_free(&e->mkbuf);
    e->tracks = NULL; e->gen = NULL; e->marks = NULL; e->synth = NULL; e->wide = NULL; e->rs = NULL;
    e->raw = e->wraw = NULL; e->fifo = NULL; e->ftime = NULL; e->mk = NULL;
}

/*
 * The output rate and the wideband switch, between utterances. A converter is made for a raised
 * rate and kept while neither changes; the companion is made the first time wideband comes into
 * effect. Whether wideband is in effect is decided anew at every open.
 */
int clarus_eng_set_output(clarus_core *e, int32_t rate, bool wideband)
{
    if (rate != 8000 && (rate < CLARUS_RESAMPLE_IN_RATE || rate > 48000))
        return CLARUS_E_ARG;
    bool raised = rate > CLARUS_RESAMPLE_IN_RATE;
    if (raised && (e->rs == NULL || e->rs_rate != rate || e->rs_wide != wideband)) {
        clarus_resample *r = NULL;
        int rc = clarus_resample_create(&r, rate, wideband);
        if (rc != 0)
            return rc;
        clarus_resample_destroy(e->rs);
        e->rs = r;
        e->rs_rate = rate;
        e->rs_wide = wideband;
    }
    if (raised && wideband && e->wide == NULL) {
        int rc = clarus_wide_create(&e->wide);
        if (rc != 0)
            return rc;
    }
    e->out_rate = rate;
    e->wideband = wideband;
    return 0;
}

/* ---- to the sink ----------------------------------------------------------------------------- */

/* Hands the first k samples of the queue to the sink. */
static int emit_fifo(clarus_core *e, size_t k)
{
    if (k == 0)
        return 0;
    if (k > e->fifo_n)
        k = e->fifo_n;
    clarus_core_event ev = { .kind = CLARUS_EV_SAMPLES, .pcm = e->fifo, .n = k };
    int rc = clarus_eng_emit(e, &ev);
    e->out_n += (int64_t)k;
    memmove(e->fifo, e->fifo + k, (e->fifo_n - k) * sizeof *e->fifo);
    e->fifo_n -= k;
    return rc;
}

/* Everything that stands before the scheduler's present position. */
static int emit_due_samples(clarus_core *e)
{
    int64_t to = map(e, clarus_marks_samples(e->marks) + (CLARUS_ENGINE_PLANT == 5 && converted(e)));
    return to > e->out_n ? emit_fifo(e, (size_t)(to - e->out_n)) : 0;
}

static int report(clarus_core *e, const clarus_mark *m)
{
    int rc = emit_due_samples(e);
    if (rc != 0)
        return rc;
    clarus_core_event ev = { .kind = CLARUS_EV_CUT };
    if (!m->silent && m->ref < e->nmk) {
        const clarus_mkrec *r = &e->mk[m->ref];
        ev.kind = (clarus_core_ev_kind)r->kind;
        ev.value = r->value;
        ev.data = e->mkbuf.p + r->off;
        ev.n = r->len;
    }
    return clarus_eng_emit(e, &ev);
}

static int report_due(clarus_core *e)
{
    clarus_mark m;
    while (clarus_marks_due(e->marks, &m)) {
        int rc = report(e, &m);
        if (rc != 0)
            return rc;
    }
    return 0;
}

static inline int16_t clamp16(int32_t v)
{
    if (v > 32767)
        return 32767;
    if (v < -32768)
        return -32768;
    return (int16_t)v;
}

/* Input samples [a, b) of the frame in hand leave the synthesiser: into the queue. */
static int push(clarus_core *e, size_t a, size_t b)
{
    if (b <= a)
        return 0;
    size_t n = b - a;
    if (!converted(e)) {
        int rc = grow((void **)&e->fifo, &e->fifo_cap, e->fifo_n + n, sizeof *e->fifo);
        if (rc != 0)
            return rc;
        for (size_t i = 0; i < n; i++)
            e->fifo[e->fifo_n + i] = clamp16(e->raw[a + i]);
        e->fifo_n += n;
        return 0;
    }
    size_t bound = clarus_resample_bound(e->rs, n);
    int rc = grow((void **)&e->fifo, &e->fifo_cap, e->fifo_n + bound, sizeof *e->fifo);
    if (rc != 0)
        return rc;
    rc = clarus_resample_push(e->rs, e->raw + a, n, clarus_eng_wide(e) ? e->wraw + 2 * a : NULL,
                           e->fifo + e->fifo_n, e->fifo_cap - e->fifo_n);
    if (rc < 0)
        return rc;
    e->fifo_n += (size_t)rc;
    return 0;
}

/* n samples of one frame are in e->raw: count them past every mark on the way. */
static int deliver(clarus_core *e, size_t n)
{
    const uint32_t u = clarus_eng_wide(e) ? 2 : 1;
    uint64_t total = (uint64_t)n * u, done = 0;
    size_t pushed = 0;
    int rc = report_due(e);
    while (rc == 0 && done < total) {
        uint32_t room = clarus_marks_room(e->marks);
        uint64_t step = room < total - done ? room : total - done;
        clarus_marks_advance(e->marks, (uint32_t)step);
        done += step;
        size_t need = (size_t)clarus_udiv64(done + u - 1, u);
        if ((rc = push(e, pushed, need)) != 0)
            break;
        pushed = need;
        rc = report_due(e);
    }
    return rc != 0 ? rc : emit_due_samples(e);
}

/* ---- synthesiser lifecycle driver (docs/DESIGN.md) ------------------------------------------- */

static void tap_op(clarus_core *e, clarus_synth_op op, const clarus_setup *su, const int32_t *frame, clarus_ms t,
                   uint32_t delivered)
{
    if (e->tap != NULL && e->tap->synth != NULL)
        e->tap->synth(e->tap->ctx, op, su, frame, t, delivered);
}

static int configure(clarus_core *e, const clarus_setup *su)
{
    clarus_synth_cfg c = clarus_synth_cfg_of(su);
    bool w = clarus_eng_wide(e);
    if (w) {
        int rc = clarus_wide_configure(e->wide, &c);
        if (rc != 0)
            return rc;
    }
    int rc = clarus_synth_configure(e->synth, &c);
    if (rc != 0)
        return rc;
    e->configured = true;
    e->last_cfg = c;
    e->last_wide = w;
    tap_op(e, CLARUS_OP_CONFIGURE, su, NULL, 0, 0);
    return 0;
}

static void open_run(clarus_core *e, const clarus_setup *su)
{
    /* An open refused because already open (e.g. after a dropped stretch) is harmless. */
    if (clarus_eng_wide(e))
        (void)clarus_wide_open(e->wide);
    (void)clarus_synth_open(e->synth);
    tap_op(e, CLARUS_OP_OPEN, su, NULL, 0, 0);
}

static void close_run(clarus_core *e, const clarus_setup *su)
{
    if (clarus_eng_wide(e) && e->wide != NULL)
        (void)clarus_wide_close(e->wide);
    (void)clarus_synth_close(e->synth);
    tap_op(e, CLARUS_OP_CLOSE, su, NULL, 0, 0);
}

static int frame(clarus_core *e, const clarus_fg_event *ev)
{
    int32_t n = clarus_synth_frame_len(&e->last_cfg, ev->frame[CLARUS_P_UI]);
    int rc = grow((void **)&e->raw, &e->raw_cap, (size_t)n + 1, sizeof *e->raw);
    if (rc != 0)
        return rc;
    if (clarus_eng_wide(e)) {
        if ((rc = grow((void **)&e->wraw, &e->wraw_cap, 2 * (size_t)n + 2, sizeof *e->wraw)) != 0)
            return rc;
        if ((rc = clarus_wide_frame(e->wide, ev->frame, e->wraw, e->wraw_cap)) < 0)
            return rc;
    }
    rc = clarus_synth_frame(e->synth, ev->frame, e->raw, e->raw_cap);
    if (rc < 0)
        return rc;
    n = rc;
    tap_op(e, CLARUS_OP_FRAME, ev->setup, ev->frame, ev->t, (uint32_t)n);
    if (e->tap != NULL && e->tap->raw != NULL)
        e->tap->raw(e->tap->ctx, e->raw, (size_t)n);
    if ((rc = grow((void **)&e->ftime, &e->cap_ftime, e->nftime + 1, sizeof *e->ftime)) != 0)
        return rc;
    e->ftime[e->nftime++] = ev->t;
    e->frame_no++;
    return deliver(e, (size_t)n);
}

/* The frame generator's sink. A non-zero return abandons the stretch; e->err says why. */
int clarus_eng_fg_sink(void *ctx, const clarus_fg_event *ev)
{
    clarus_core *e = ctx;
    int rc = 0;

    switch (ev->what) {
    case CLARUS_FG_OPEN:
        if (e->need_create) {           /* a reset or a change of language: a new synthesiser */
            clarus_synth *s = NULL;
            if ((rc = clarus_synth_create(&s)) != 0)
                break;
            clarus_synth_destroy(e->synth);
            e->synth = s;
            if (e->wide != NULL) {
                clarus_wide *w = NULL;
                if ((rc = clarus_wide_create(&w)) != 0)
                    break;
                clarus_wide_destroy(e->wide);
                e->wide = w;
            }
            e->configured = false;
            e->need_create = false;
            tap_op(e, CLARUS_OP_CREATE, ev->setup, NULL, 0, 0);
        }
        {
            clarus_synth_cfg c = clarus_synth_cfg_of(ev->setup);
            if (!e->configured || !clarus_synth_cfg_equal(&c, &e->last_cfg) || e->last_wide != clarus_eng_wide(e) ||
                CLARUS_ENGINE_PLANT == 1)
                if ((rc = configure(e, ev->setup)) != 0)
                    break;
        }
        open_run(e, ev->setup);
        break;
    case CLARUS_FG_FRAME:
        if (clarus_eng_cancelled(e)) {
            rc = CLARUS_E_CANCELLED;
            break;
        }
        if (e->voice_frames != NULL) {
            clarus_fg_event voiced = *ev;
            if (e->nftime >= e->nvoice_frames ||
                e->voice_frames[e->nftime][CLARUS_P_UI] != ev->frame[CLARUS_P_UI]) {
                rc = CLARUS_E_INTERNAL;
                break;
            }
            voiced.frame = e->voice_frames[e->nftime];
            rc = frame(e, &voiced);
        } else {
            rc = frame(e, ev);
        }
        break;
    case CLARUS_FG_HOLD:
        if (e->s != NULL && !e->s->omit_point_log) {
            clarus_point p = { .t = ev->t, .v = ev->value, .track = (uint8_t)ev->track, .kind = CLARUS_PT_HOLD,
                            .seg = (uint16_t)e->s->segs_requested };
            if ((rc = clarus_stretch_log_point(e->s, &p)) < 0)
                break;
            rc = 0;
            if (e->tap != NULL && e->tap->point != NULL)
                e->tap->point(e->tap->ctx, e->s, &p);
        }
        break;
    case CLARUS_FG_SETUP: {
        e->flushed = true;
        clarus_synth_cfg c = clarus_synth_cfg_of(ev->setup);
        if (!clarus_synth_cfg_equal(&c, &e->last_cfg)) {
            if ((rc = configure(e, ev->setup)) != 0)
                break;
            open_run(e, ev->setup);
        }
        break;
    }
    case CLARUS_FG_REQUEST:
        if (clarus_eng_wide(e))
            clarus_wide_set_volume(e->wide, ev->setup->volume);
        clarus_synth_set_volume(e->synth, ev->setup->volume);
        tap_op(e, CLARUS_OP_VOLUME, ev->setup, NULL, 0, 0);
        break;
    case CLARUS_FG_FINISHED:
        if (CLARUS_ENGINE_PLANT != 2)
            close_run(e, ev->setup);
        break;
    case CLARUS_FG_DROPPED:
        break;
    }
    if (rc != 0) {
        if (e->err == 0)
            e->err = rc;
        return 1;
    }
    return 0;
}

/* ---- marks ------------------------------------------------------------------------------------ */

int clarus_eng_place(clarus_core *e, int kind, bool silent, int32_t value, const uint8_t *data, size_t n)
{
    int rc = grow((void **)&e->mk, &e->cap_mk, e->nmk + 1, sizeof *e->mk);
    if (rc != 0)
        return rc;
    clarus_mkrec *r = &e->mk[e->nmk];
    r->kind = (uint8_t)kind;
    r->value = value;
    r->off = (uint32_t)e->mkbuf.len;
    r->len = (uint32_t)n;
    if (n != 0 && (rc = clarus_buf_append(&e->mkbuf, data, n)) != 0)
        return rc;
    clarus_mark m = { .silent = silent ? 1 : 0, .value = value, .ref = (uint32_t)e->nmk };
    m.kind = kind == CLARUS_EV_PHONEME ? CLARUS_MK_PHONEME : kind == CLARUS_EV_STRING ? CLARUS_MK_STRING
           : kind == CLARUS_EV_AUDIO ? CLARUS_MK_AUDIO : CLARUS_MK_INDEX;
    e->nmk++;
    int32_t rate = clarus_eng_wide(e) ? CLARUS_RESAMPLE_WIDE_RATE : e->mark_sr;
    if ((rc = clarus_marks_place(e->marks, &m, e->E, clarus_framegen_position(e->gen), rate)) != 0)
        return rc;
    if (e->tap != NULL && e->tap->mark != NULL)
        e->tap->mark(e->tap->ctx, &m, false, e->E, clarus_framegen_position(e->gen), clarus_marks_samples(e->marks));
    return report_due(e);
}

/* ---- the end of an utterance ------------------------------------------------------------------ */

int clarus_eng_end_utterance(clarus_core *e)
{
    clarus_mark m;
    int rc = 0;
    /* Drain remaining queued marks regardless of sample count, then flush audio and tail. */
    while (rc == 0 && clarus_marks_drain(e->marks, &m))
        rc = report(e, &m);
    if (rc == 0)
        rc = emit_fifo(e, e->fifo_n);
    if (rc == 0 && converted(e) && e->rs != NULL) {
        size_t bound = clarus_resample_flush_bound(e->rs);
        if ((rc = grow((void **)&e->fifo, &e->fifo_cap, bound, sizeof *e->fifo)) == 0) {
            rc = clarus_resample_flush(e->rs, e->fifo, e->fifo_cap);
            if (rc >= 0) {
                e->fifo_n = (size_t)rc;
                rc = emit_fifo(e, e->fifo_n);
            }
        }
    }
    if (rc == 0) {
        clarus_core_event ev = { .kind = CLARUS_EV_DONE };
        rc = clarus_eng_emit(e, &ev);
    }
    clarus_marks_reset(e->marks);
    e->out_n = 0;
    e->fifo_n = 0;
    e->nmk = 0;
    clarus_buf_clear(&e->mkbuf);
    return rc;
}

void clarus_eng_out_forget(clarus_core *e)
{
    if (clarus_framegen_is_open(e->gen) || clarus_synth_is_open(e->synth))
        close_run(e, NULL);
    clarus_framegen_abandon(e->gen);
    clarus_tracks_reset(e->tracks);
    clarus_marks_reset(e->marks);
    if (e->rs != NULL)
        clarus_resample_reset(e->rs);
    e->E = 0;
    e->out_n = 0;
    e->fifo_n = 0;
    e->nmk = 0;
    clarus_buf_clear(&e->mkbuf);
}
