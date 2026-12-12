/*
 * Process exit with live instances: idle instances with worker threads, speaking instances with full
 * output queues, paused instances, and queued instances left alive at return from main must not
 * hang or fault.
 */
#include "api.h"

static const char text[] = "A long text that nobody will ever poll for, left speaking at exit. "
                           "It goes on for a while, so that the worker fills its queue and waits.";

int main(void)
{
    static rec r[8];
    ECIHand h[8];

    for (int i = 0; i < 8; i++) {
        h[i] = new_or_skip();
        rec_init(&r[i], h[i], 16);
    }
    say(h[0], "Idle, with a worker that has spoken.");
    for (int i = 1; i < 5; i++) {               /* speaking, unpolled */
        CHECK_EQ(eciAddText(h[i], text), 1);
        CHECK_EQ(eciSynthesize(h[i]), 1);
    }
    CHECK_EQ(eciPause(h[5], 1), 1);             /* paused with work */
    CHECK_EQ(eciAddText(h[5], text), 1);
    CHECK_EQ(eciSynthesize(h[5]), 1);
    CHECK(eciSpeaking(h[5]) == 1);
    CHECK_EQ(eciSetParam(h[6], eciSynthMode, 1), 0);
    CHECK_EQ(eciAddText(h[6], text), 1);        /* a mode-1 queue */
    CHECK_EQ(eciAddText(h[7], "Uncommitted mode-0 text"), 1);
    sleep_ms(50);
    return finish("the program left eight live instances and returned");
}
