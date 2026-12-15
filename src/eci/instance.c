/*
 * eci/instance.c -- ECI instance lifecycle, worker thread dispatch, event sink, and stop/reset
 * (docs/DESIGN.md).
 *
 * The worker is the only thread that calls the engine once it exists. It takes commands from the
 * input queue in order and hands the engine's events on as messages on the ready queue, which is
 * bounded: when it is full the sink blocks, and that is how a caller who does not poll, or whose
 * callback blocks, paces the engine. The thread is made lazily, by the first call that gives the
 * instance work, so an instance that is only asked questions costs no thread.
 *
 * A stop begins a new generation. Whatever is queued belongs to the old one and is dropped; the
 * command in hand is cancelled (clarus_core_cancel, the one engine call any thread may make) and
 * finds, when it next tries to post a message, that its generation is over. The worker then calls
 * clarus_core_forget and says so, and only then does the stopping call return.
 *
 * Before the first worker starts, the library is pinned (pin_library): a host that unloads it
 * with instances alive must not unmap the code a worker is running.
 */
#if defined(__unix__) || defined(__APPLE__)
/* dladdr and RTLD_NODELETE are extensions of the loaders, outside _POSIX_C_SOURCE. */
#  define _GNU_SOURCE
#  define _DARWIN_C_SOURCE
#  include <dlfcn.h>
#endif
#include <stdlib.h>
#include <string.h>

#include "eci/eci_int.h"

#include "base/low32.h"

/* ---- messages ---------------------------------------------------------------------------------- */

void eci_msg_free(eci_msg *m)
{
    if (m != NULL) {
        free(m->data);
        free(m);
    }
}

static void msg_recycle_locked(eci_inst *in, eci_msg *m)
{
    m->next = in->free_msgs;
    in->free_msgs = m;
}

/* A message with room for `bytes`, from the free list if it has one. Worker thread. */
static eci_msg *msg_get(eci_inst *in, int kind, size_t bytes)
{
    eci_msg *m;

    clarus_mutex_lock(&in->q_lock);
    m = in->free_msgs;
    if (m != NULL)
        in->free_msgs = m->next;
    clarus_mutex_unlock(&in->q_lock);
    if (m == NULL) {
        m = calloc(1, sizeof *m);
        if (m == NULL)
            return NULL;
    }
    if (m->cap < bytes) {
        uint8_t *p = realloc(m->data, bytes);

        if (p == NULL) {
            eci_msg_free(m);
            return NULL;
        }
        m->data = p;
        m->cap = bytes;
    }
    m->next = NULL;
    m->kind = kind;
    m->value = 0;
    m->n = 0;
    return m;
}

/* Puts a message on the ready queue, waiting while the queue is full. Returns non-zero, and keeps
   the message for reuse, if the generation of the command in hand has ended meanwhile. */
static int post(eci_inst *in, eci_msg *m)
{
    int over;

    clarus_mutex_lock(&in->q_lock);
    while (in->ring_count == ECI_READY_CAP && in->gen == in->wgen && !in->quit)
        clarus_cond_wait(&in->cv_work, &in->q_lock);
    over = in->gen != in->wgen || in->quit;
    if (over) {
        msg_recycle_locked(in, m);
    } else {
        in->ring[(in->ring_head + in->ring_count) % ECI_READY_CAP] = m;
        in->ring_count++;
        clarus_cond_broadcast(&in->cv_caller);
    }
    clarus_mutex_unlock(&in->q_lock);
    return over;
}

/* Sends on the message being filled, if it holds anything: the stream is cut here. */
static int flush(eci_inst *in)
{
    eci_msg *m = in->acc;

    if (m == NULL)
        return 0;
    in->acc = NULL;
    if (m->n == 0) {            /* empty messages are never emitted */
        clarus_mutex_lock(&in->q_lock);
        msg_recycle_locked(in, m);
        clarus_mutex_unlock(&in->q_lock);
        return 0;
    }
    return post(in, m);
}

static void drop_acc(eci_inst *in)
{
    if (in->acc != NULL) {
        in->acc->n = 0;
        (void)flush(in);
    }
}

/* Appends `n` units of `size` bytes to messages of `kind` that carry at most `cap` units each. */
static int fill(eci_inst *in, int kind, const void *src, size_t n, size_t size, size_t cap)
{
    const uint8_t *p = src;

    if (cap == 0)
        return 0;               /* nowhere to send them */
    while (n > 0) {
        size_t take;

        if (in->acc != NULL && in->acc->kind != kind && flush(in) != 0)
            return 1;
        if (in->acc == NULL) {
            in->acc = msg_get(in, kind, cap * size);
            if (in->acc == NULL)
                return 1;
        }
        take = cap - in->acc->n;
        if (take > n)
            take = n;
        memcpy(in->acc->data + in->acc->n * size, p, take * size);
        in->acc->n += take;
        p += take * size;
        n -= take;
        if (in->acc->n == cap && flush(in) != 0)
            return 1;
    }
    return 0;
}

/* Dispatch engine events in order on the worker thread; flush any partially filled sample or
   report buffer ahead of non-buffer events so mark/phoneme boundaries stay aligned. */
static int sink(void *ctx, const clarus_core_event *ev)
{
    eci_inst *in = ctx;
    eci_msg *m;

    switch (ev->kind) {
    case CLARUS_EV_SAMPLES:
        return fill(in, eciWaveformBuffer, ev->pcm, ev->n, sizeof(int16_t),
                    in->wcap > 0 ? (size_t)in->wcap : 0);
    case CLARUS_EV_REPORT:         /* reserve 1 byte for NUL terminator */
        return fill(in, eciPhonemeBuffer, ev->data, ev->n, 1,
                    in->wroom > 1 ? (size_t)in->wroom - 1 : 0);
    case CLARUS_EV_INDEX:
    case CLARUS_EV_PHONEME:
    case CLARUS_EV_STRING:
    case CLARUS_EV_AUDIO:
        if (flush(in) != 0)
            return 1;
        m = msg_get(in, ev->kind == CLARUS_EV_INDEX ? eciIndexReply
                      : ev->kind == CLARUS_EV_PHONEME ? eciPhonemeIndexReply
                      : ev->kind == CLARUS_EV_STRING ? eciStringIndexReply : eciAudioIndexReply,
                    ev->n + 1);
        if (m == NULL)
            return 1;
        if (ev->n > 0)
            memcpy(m->data, ev->data, ev->n);
        m->n = ev->n;
        m->value = ev->value;
        return post(in, m);
    case CLARUS_EV_CUT:
        return flush(in);
    case CLARUS_EV_DONE:
        return flush(in);       /* the worker posts the end itself, after the call returns */
    }
    return 0;
}

/* ---- commands ---------------------------------------------------------------------------------- */

eci_cmd *eci_cmd_new(eci_inst *in, eci_cmd_kind kind, const void *bytes, size_t n)
{
    eci_cmd *c = calloc(1, sizeof *c + n + 1);

    if (c == NULL)
        return NULL;
    c->kind = kind;
    c->cap = in->out != NULL ? in->out_cap : 0;
    c->room = in->phon != NULL ? in->phon_room : 0;   /* every command of a report request */
    c->n = n;
    if (n > 0)
        memcpy(c->data, bytes, n);
    if (kind == ECI_CMD_COMMIT) {
        c->done = calloc(1, sizeof *c->done);
        if (c->done == NULL) {
            free(c);
            return NULL;
        }
        c->done->kind = ECI_MSG_DONE;
    }
    return c;
}

static void cmd_free(eci_cmd *c)
{
    if (c->set != NULL)
        clarus_dictset_release(c->set);
    eci_msg_free(c->done);
    free(c);
}

/* What clarus_core_commit answers for an utterance that came to nothing for want of a unit that
   could be spoken. */
static bool unit_error(int rc)
{
    return rc == CLARUS_E_DATA || rc == CLARUS_E_INTERNAL || rc == CLARUS_E_LIMIT || rc == CLARUS_E_NOSYS;
}

/* One command, on the worker thread, with no lock held. */
static void run(eci_inst *in, eci_cmd *c)
{
    int rc = 0;

    in->wcap = c->cap;
    in->wroom = c->room;
    switch (c->kind) {
    case ECI_CMD_CTL:
        c->ctl.ptr = c->n > 0 ? c->data : NULL;
        c->ctl.len = (uint32_t)c->n;
        rc = clarus_core_put_ctl(in->engine, &c->ctl);
        if (rc == CLARUS_E_ARG)
            rc = 0;             /* a setting the engine will not take is not an error of the stream */
        break;
    case ECI_CMD_TEXT:
        rc = clarus_core_put_text(in->engine, c->data, c->n, c->flags);
        break;
    case ECI_CMD_COMMIT:
        rc = clarus_core_commit(in->engine, 0);
        break;
    case ECI_CMD_BEGIN:
        /* CLARUS_E_STATE (the engine holds input of an earlier utterance) leaves the request to be
           spoken with nowhere for its samples to go: nothing is reported, nothing is lost. */
        (void)clarus_core_begin(in->engine, CLARUS_OUT_PHONEMES);
        break;
    case ECI_CMD_DICT:
        (void)clarus_core_set_dict(in->engine, c->language, c->set);
        break;
    case ECI_CMD_RENEW:
        drop_acc(in);
        rc = clarus_core_renew(in->engine, c->language);
        clarus_mutex_lock(&in->q_lock);
        in->renew_result = rc;
        clarus_mutex_unlock(&in->q_lock);
        rc = 0;
        break;
    }
    if (c->kind == ECI_CMD_COMMIT && unit_error(rc)) {
        /* All units in the utterance failed (engine.h clarus_core_commit): record error status
           while still finishing mark/DONE delivery cleanly so the engine remains usable. */
        clarus_mutex_lock(&in->q_lock);
        in->status |= ECI_SYNTHESIZINGERROR;
        clarus_mutex_unlock(&in->q_lock);
        rc = 0;
    }
    if (rc != 0) {
        /* The engine dropped what it had in hand: a cancel, the sink's refusal, or no memory. It
           is made usable again here; if a stop is the cause the worker forgets once more, which
           costs nothing. */
        drop_acc(in);
        clarus_core_forget(in->engine);
    }
    if (c->kind == ECI_CMD_COMMIT) {
        /* Always post completion sentinel so speaking status clears even after unit abandonment. */
        eci_msg *done = c->done;

        c->done = NULL;
        (void)flush(in);
        (void)post(in, done);
    }
}

static void worker_main(void *arg)
{
    eci_inst *in = arg;

    clarus_mutex_lock(&in->q_lock);
    while (!in->quit) {
        eci_cmd *c;

        if (in->stop_req) {
            clarus_mutex_unlock(&in->q_lock);
            drop_acc(in);
            clarus_core_forget(in->engine);
            clarus_mutex_lock(&in->q_lock);
            in->stop_req = false;
            clarus_cond_broadcast(&in->cv_caller);
            continue;
        }
        c = in->in_head;
        if (c == NULL) {
            clarus_cond_wait(&in->cv_work, &in->q_lock);
            continue;
        }
        in->in_head = c->next;
        if (in->in_head == NULL)
            in->in_tail = NULL;
        in->wgen = c->gen;
        clarus_mutex_unlock(&in->q_lock);

        run(in, c);
        cmd_free(c);

        clarus_mutex_lock(&in->q_lock);
        in->pending--;
        clarus_cond_broadcast(&in->cv_caller);
    }
    clarus_mutex_unlock(&in->q_lock);
}

/* Makes the library stay mapped for the life of the process, whatever dlclose is called: the
   loader is asked for it again by its own path with RTLD_NODELETE, which marks the loaded object
   as the linker's `-z nodelete` would. Asking again only adds to its count, so this may be done
   by every instance, and by threads at once. Windows unloads a DLL only by FreeLibrary, which
   waits for its threads' detach, and needs nothing here. */
static void pin_library(void)
{
#if defined(__unix__) || defined(__APPLE__)
    Dl_info info;

    if (dladdr((void *)&pin_library, &info) != 0 && info.dli_fname != NULL)
        (void)dlopen(info.dli_fname, RTLD_NOW | RTLD_NOLOAD | RTLD_NODELETE);
#endif
}

int eci_enqueue(eci_inst *in, eci_cmd *c)
{
    if (c == NULL)
        return CLARUS_E_NOMEM;
    if (!in->worker_started) {
        pin_library();
        if (clarus_thread_start(&in->worker, worker_main, in, 0) != 0) {
            cmd_free(c);
            return CLARUS_E_NOMEM;
        }
        in->worker_started = true;
    }
    clarus_mutex_lock(&in->q_lock);
    c->gen = in->gen;
    c->next = NULL;
    if (in->in_tail != NULL)
        in->in_tail->next = c;
    else
        in->in_head = c;
    in->in_tail = c;
    in->pending++;
    clarus_cond_broadcast(&in->cv_work);
    clarus_mutex_unlock(&in->q_lock);
    return 0;
}

/* ---- stopping ---------------------------------------------------------------------------------- */

/*
 * Stopping behavior (shared by eciStop and callback eciDataAbort): discard undelivered items,
 * lift pause, clear mode-1 queue, and mark settings to resend with the next input. Preserves
 * last reported index and pending dictionary updates.
 */
void eci_do_stop(eci_inst *in)
{
    eci_cmd *drop = NULL, *keep_head = NULL, *keep_tail = NULL, *c, *next;

    clarus_mutex_lock(&in->q_lock);
    in->gen++;
    for (c = in->in_head; c != NULL; c = next) {
        next = c->next;
        if (c->kind == ECI_CMD_DICT) {
            c->gen = in->gen;
            c->next = NULL;
            if (keep_tail != NULL)
                keep_tail->next = c;
            else
                keep_head = c;
            keep_tail = c;
        } else {
            c->next = drop;
            drop = c;
            in->pending--;
        }
    }
    in->in_head = keep_head;
    in->in_tail = keep_tail;
    while (in->ring_count > 0) {
        msg_recycle_locked(in, in->ring[in->ring_head]);
        in->ring_head = (in->ring_head + 1) % ECI_READY_CAP;
        in->ring_count--;
    }
    if (in->worker_started) {
        /* Advance generation before cancelling (unlocked, docs/DESIGN.md), then wait for worker
           clarus_core_forget so the cancel flag is cleared cleanly before returning. */
        clarus_cond_broadcast(&in->cv_work);
        clarus_mutex_unlock(&in->q_lock);
        clarus_core_cancel(in->engine);
        clarus_mutex_lock(&in->q_lock);
        in->stop_req = true;
        clarus_cond_broadcast(&in->cv_work);
        while (in->stop_req)
            clarus_cond_wait(&in->cv_caller, &in->q_lock);
    }
    if (in->cur_msg != NULL) {
        msg_recycle_locked(in, in->cur_msg);
        in->cur_msg = NULL;
    }
    clarus_mutex_unlock(&in->q_lock);

    if (!in->worker_started)
        clarus_core_forget(in->engine);  /* no worker: this thread is the engine's one caller */
    for (c = drop; c != NULL; c = next) {
        next = c->next;
        cmd_free(c);
    }
    in->offered = false;
    in->uncommitted = false;
    in->outstanding = 0;
    eci_queue1_clear(in);
    in->paused = false;
    in->resend = true;
}

/* ---- making and ending ------------------------------------------------------------------------- */

eci_inst *eci_inst_new(uint32_t language)
{
    eci_inst *in = calloc(1, sizeof *in);
    clarus_core_cfg cfg;
    int made = 0;

    if (in == NULL)
        return NULL;
    atomic_flag_clear(&in->in_call);
    if (eci_lang_info(language, &in->cur) != 0)
        goto fail;
    if (clarus_mutex_init(&in->get_lock) != 0)
        goto fail;
    made = 1;
    if (clarus_mutex_init(&in->q_lock) != 0)
        goto fail;
    made = 2;
    if (clarus_cond_init(&in->cv_work) != 0)
        goto fail;
    made = 3;
    if (clarus_cond_init(&in->cv_caller) != 0)
        goto fail;
    made = 4;
    in->in_force = calloc((size_t)clarus_lang_count() + 1, sizeof *in->in_force);
    if (in->in_force == NULL)
        goto fail;

    /* Create the core engine immediately on the caller thread to validate language readiness
       (docs/DESIGN.md). */
    memset(&cfg, 0, sizeof cfg);
    cfg.language = language;
    cfg.sink = sink;
    cfg.sink_ctx = in;
    if (clarus_core_create(&cfg, &in->engine) != 0 || in->engine == NULL)
        goto fail;

    eci_params_init(in, false);
    in->param[eciLanguageDialect] = (int32_t)language;
    eci_voices_init(in);
    eci_sent_begin(in, language);
    return in;

fail:
    free(in->in_force);
    if (made >= 4) clarus_cond_destroy(&in->cv_caller);
    if (made >= 3) clarus_cond_destroy(&in->cv_work);
    if (made >= 2) clarus_mutex_destroy(&in->q_lock);
    if (made >= 1) clarus_mutex_destroy(&in->get_lock);
    free(in);
    return NULL;
}

void eci_inst_delete(eci_inst *in)
{
    eci_cmd *c, *next;
    eci_msg *m, *mnext;

    clarus_mutex_lock(&in->q_lock);
    in->quit = true;
    in->gen++;
    clarus_cond_broadcast(&in->cv_work);
    clarus_mutex_unlock(&in->q_lock);
    if (in->worker_started) {
        clarus_core_cancel(in->engine);
        clarus_thread_join(&in->worker);
    }

    clarus_core_destroy(in->engine);
    for (c = in->in_head; c != NULL; c = next) {
        next = c->next;
        cmd_free(c);
    }
    while (in->ring_count > 0) {
        eci_msg_free(in->ring[in->ring_head]);
        in->ring_head = (in->ring_head + 1) % ECI_READY_CAP;
        in->ring_count--;
    }
    for (m = in->free_msgs; m != NULL; m = mnext) {
        mnext = m->next;
        eci_msg_free(m);
    }
    eci_msg_free(in->acc);
    eci_msg_free(in->cur_msg);
    eci_queue1_clear(in);
    eci_dicts_free(in);
    eci_filters_free(in);
    clarus_low32_put(in->low);
    clarus_buf_free(&in->dict_key);
    clarus_buf_free(&in->dict_tr);
    free(in->in_force);
    clarus_cond_destroy(&in->cv_caller);
    clarus_cond_destroy(&in->cv_work);
    clarus_mutex_destroy(&in->q_lock);
    clarus_mutex_destroy(&in->get_lock);
    free(in);
}

/*
 * eciReset: stop playback, reload default parameters (preserving 4 and 6) including default
 * language, reinitialise voices from that language's presets, clear output destination, and renew
 * the engine to a fresh instance state while preserving callback, last index, and dictionaries.
 */
int eci_do_reset(eci_inst *in)
{
    uint32_t language = eci_default_language();
    eci_langinfo info;
    int rc;

    eci_do_stop(in);
    if (!eci_lang_usable(language, false))
        language = (uint32_t)in->param[eciLanguageDialect] & 0xFFFF00FFu;
    if (eci_lang_info(language, &info) != 0)
        return 0;

    if (in->worker_started) {
        eci_cmd *c = eci_cmd_new(in, ECI_CMD_RENEW, NULL, 0);

        if (c == NULL)
            return 0;
        c->language = language;
        if (eci_enqueue(in, c) != 0)
            return 0;
        clarus_mutex_lock(&in->q_lock);
        while (in->pending != 0)
            clarus_cond_wait(&in->cv_caller, &in->q_lock);
        rc = in->renew_result;
        clarus_mutex_unlock(&in->q_lock);
    } else {
        rc = clarus_core_renew(in->engine, language);
    }
    if (rc != 0)
        return 0;               /* the engine is unchanged; so is the instance, but for the stop */

    clarus_mutex_lock(&in->get_lock);
    eci_params_init(in, true);
    in->param[eciLanguageDialect] = (int32_t)language;
    in->cur = info;
    eci_voices_init(in);
    clarus_mutex_unlock(&in->get_lock);
    in->out = NULL;
    in->out_cap = 0;
    eci_sent_begin(in, language);
    return 1;
}
