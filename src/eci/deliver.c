/*
 * eci/deliver.c -- ECI callback delivery protocol.
 *
 * Messages reach the caller on the caller's own thread, from inside eciSpeaking, eciSynchronize
 * and eciGeneratePhonemes and from nowhere else. One message is in hand at a time: it is taken
 * off the ready queue, its contents are put where the caller reads them (the caller's sample or
 * phoneme buffer; for a record or a name, this instance's slot below 4 GiB), the callback is
 * called with the caller's own handle, and its answer decides what happens next:
 *
 *   1, or anything else   taken; the message is done with
 *   0                     the same message, contents intact, is offered again 30 ms later
 *   2                     a stop, exactly as eciStop
 *
 * The callback runs with the instance's in-call flag held, refusing re-entrant mutating calls
 * without holding any mutex across the callback invocation.
 */
#include <string.h>

#include "eci/eci_int.h"

#include "base/low32.h"

/* Callback invocation hook; overridden on 32-bit Windows to guard ESP against __cdecl/__stdcall
   mismatches (port/win32/clarus_callback_win32.h). */
#ifndef CLARUS_CALL_CALLBACK
#  define CLARUS_CALL_CALLBACK(cb, h, m, p, d) ((cb)((h), (m), (p), (d)))
#endif

enum { PUMP_NONE, PUMP_DELIVERED, PUMP_LATER, PUMP_QUIET, PUMP_STOPPED };

/*
 * True while speaking: input has been sent in mode 0 (or pending settings), a commit hasn't
 * drained off the ready queue yet (synthesising, queued messages, or paused with work remaining),
 * or a message is currently being offered.
 */
bool eci_is_speaking(eci_inst *in)
{
    bool speaking = in->uncommitted || in->outstanding > 0 || in->cur_msg != NULL;

    if (!speaking) {
        clarus_mutex_lock(&in->q_lock);
        speaking = in->ring_count != 0;
        clarus_mutex_unlock(&in->q_lock);
    }
    return speaking;
}

static void recycle(eci_inst *in, eci_msg *m)
{
    clarus_mutex_lock(&in->q_lock);
    m->next = in->free_msgs;
    in->free_msgs = m;
    clarus_mutex_unlock(&in->q_lock);
}

/* Puts the contents of a record or a name where an address of 32 bits finds it. False if there
   is no such memory to be had: the message is then not sent (base/low32.h). */
static bool to_low(eci_inst *in, const eci_msg *m, int *param)
{
    size_t n = m->n;

    if (in->low == NULL && !in->low_refused) {
        in->low = clarus_low32_get();
        in->low_refused = in->low == NULL;
    }
    if (in->low == NULL)
        return false;
    if (n > CLARUS_LOW32_SLOT - 1)
        n = CLARUS_LOW32_SLOT - 1; /* a name longer than a slot is cut, never overrun */
    memset(in->low, 0, m->kind == eciPhonemeIndexReply ? sizeof(ECIMouthData) : 1);
    if (n > 0)
        memcpy(in->low, m->data, n);
    ((uint8_t *)in->low)[n] = 0;
    *param = clarus_low32_param(in->low);
    return true;
}

/*
 * One step of delivery: at most one message is shown to the callback.
 *   PUMP_NONE       nothing was ready (or the instance is paused)
 *   PUMP_DELIVERED  the callback was called
 *   PUMP_LATER      a message is waiting to be offered again and its time has not come
 *   PUMP_QUIET      nothing is ready and the worker has nothing left to do
 *   PUMP_STOPPED    the callback answered eciDataAbort and the stop has been performed
 * With `wait`, the step sleeps until one of the last four can be said.
 */
static int pump(eci_inst *in, bool wait)
{
    eci_msg *m;
    int param = 0, answer;
    bool show = true;

    if (in->paused)
        return PUMP_NONE;       /* paused: ready queue fills until worker blocks at capacity */
    for (;;) {
        m = in->cur_msg;
        if (m != NULL) {
            int64_t now = clarus_clock_ms();

            if (in->offered && now < in->not_before) {
                if (!wait)
                    return PUMP_LATER;
                clarus_sleep_ms((int)(in->not_before - now));
            }
            break;
        }
        clarus_mutex_lock(&in->q_lock);
        while (in->ring_count == 0) {
            bool quiet = in->pending == 0;

            if (quiet || !wait) {
                clarus_mutex_unlock(&in->q_lock);
                return quiet ? PUMP_QUIET : PUMP_NONE;
            }
            clarus_cond_wait(&in->cv_caller, &in->q_lock);
        }
        m = in->ring[in->ring_head];
        in->ring_head = (in->ring_head + 1) % ECI_READY_CAP;
        in->ring_count--;
        clarus_cond_broadcast(&in->cv_work);       /* room for the worker's next message */
        clarus_mutex_unlock(&in->q_lock);

        if (m->kind == ECI_MSG_DONE) {          /* the end of a commit: no message of the caller's */
            if (in->outstanding > 0)
                in->outstanding--;
            recycle(in, m);
            continue;
        }
        in->cur_msg = m;
        in->offered = false;
        break;
    }

    switch (m->kind) {
    case eciWaveformBuffer:
        if (in->out == NULL) {
            show = false;
        } else {
            size_t n = m->n > (size_t)in->out_cap ? (size_t)in->out_cap : m->n;

            memcpy(in->out, m->data, n * sizeof(short));
            param = (int)n;
        }
        break;
    case eciPhonemeBuffer:
        if (in->phon == NULL) {
            show = false;
        } else {
            size_t n = m->n > (size_t)in->phon_room - 1 ? (size_t)in->phon_room - 1 : m->n;

            memcpy(in->phon, m->data, n);
            in->phon[n] = 0;
            param = (int)n;
        }
        break;
    case eciIndexReply:
        param = m->value;
        break;
    default:                    /* a phoneme record, or the name of a string or audio mark */
        show = to_low(in, m, &param);
        break;
    }

    answer = eciDataProcessed;
    if (show && in->cb != NULL) {
        /* Sign-extend integer indices and zero-extend low32 addresses across long/int callers. */
        long lp = m->kind == eciIndexReply ? (long)param : (long)(unsigned long)(uint32_t)param;

        answer = (int)CLARUS_CALL_CALLBACK(in->cb, (ECIHand)in, (ECIMessage)m->kind, lp, in->cb_data);
    }
    in->offered = true;

    if (answer == eciDataNotProcessed) {
        in->not_before = clarus_clock_ms() + ECI_REOFFER_MS;
        return PUMP_DELIVERED;
    }
    if (answer == eciDataAbort) {
        eci_do_stop(in);
        return PUMP_STOPPED;
    }
    /* Update last reported index; string and audio marks clear the index to 0. */
    if (m->kind == eciIndexReply || m->kind == eciStringIndexReply || m->kind == eciAudioIndexReply) {
        clarus_mutex_lock(&in->get_lock);
        in->last_index = m->kind == eciIndexReply ? m->value : 0;
        clarus_mutex_unlock(&in->get_lock);
    }
    in->cur_msg = NULL;
    in->offered = false;
    recycle(in, m);
    return PUMP_DELIVERED;
}

int eci_do_speaking(eci_inst *in)
{
    if (pump(in, false) == PUMP_STOPPED)
        return 0;
    return eci_is_speaking(in) ? 1 : 0;
}

/* Drain until the worker is idle; returns cleanly even if uncommitted mode-0 input remains. */
void eci_drain(eci_inst *in)
{
    for (;;) {
        int st = pump(in, true);

        if (st != PUMP_DELIVERED)
            return;
    }
}

int eci_do_synchronize(eci_inst *in)
{
    if (in->paused)
        return 0;
    eci_drain(in);
    return 1;
}

int eci_do_stop_call(eci_inst *in)
{
    eci_do_stop(in);
    return 1;
}

int eci_do_pause(eci_inst *in, int pause)
{
    in->paused = pause != 0;
    return 1;
}
