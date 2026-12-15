/*
 * base/thread.h: the monotonic clock and sleep helper, used by the ECI delivery pump for the
 * 30 ms re-offer of a message the caller did not accept. Upper bounds are loose on purpose so a
 * loaded machine cannot cause spurious timing failures.
 */
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <time.h>

#include "base/thread.h"
#include "test.h"

static void on_signal(int sig) { (void)sig; }

typedef struct nagger {
    pthread_t whom;
    int       sent;
} nagger;

/* Interrupts another thread's sleep, a dozen times over its first sixty milliseconds. */
static void nag(void *arg)
{
    nagger *n = arg;
    for (int i = 0; i < 12; i++) {
        clarus_sleep_ms(5);
        if (pthread_kill(n->whom, SIGUSR1) == 0) n->sent++;
    }
}

static void sleep_long(void *arg)
{
    int64_t t0 = clarus_clock_ms();
    clarus_sleep_ms(1010);
    *(int64_t *)arg = clarus_clock_ms() - t0;
}

int main(void)
{
    /* The clock runs, and never backwards. */
    int64_t first = clarus_clock_ms();
    int64_t prev = first;
    int backwards = 0;
    for (int i = 0; i < 100000; i++) {
        int64_t now = clarus_clock_ms();
        if (now < prev) backwards++;
        prev = now;
    }
    CHECK_EQ(backwards, 0);

    /* It is not the wall clock, which somebody may set while a message waits to be offered again.
       (Its origin is its own; all that can be asked is that it does not read what the calendar
       reads. On a machine whose two clocks agree, nothing is shown.) */
    struct timespec wall, mono;
    CHECK_EQ(clock_gettime(CLOCK_REALTIME, &wall), 0);
    CHECK_EQ(clock_gettime(CLOCK_MONOTONIC, &mono), 0);
    int64_t wall_ms = (int64_t)wall.tv_sec * 1000 + wall.tv_nsec / 1000000;
    int64_t mono_ms = (int64_t)mono.tv_sec * 1000 + mono.tv_nsec / 1000000;
    if (llabs(wall_ms - mono_ms) > 60000) CHECK(llabs(clarus_clock_ms() - wall_ms) > 30000);

    /* A sleep lasts at least what it was asked to last. The clock reads whole milliseconds, so
       thirty may be seen as twenty-nine. */
    int64_t t0 = clarus_clock_ms();
    clarus_sleep_ms(30);
    int64_t slept = clarus_clock_ms() - t0;
    CHECK(slept >= 29);
    CHECK(slept < 5000);

    t0 = clarus_clock_ms();
    for (int i = 0; i < 10; i++) clarus_sleep_ms(3);
    slept = clarus_clock_ms() - t0;
    CHECK(slept >= 29);
    CHECK(slept < 5000);

    /* More than a second, so that both parts of a time are used: a sleep on one thread, and
       beside it, so that the test waits once and not twice, a timed wait nobody signals. The
       wait is as long as it takes for the fraction of a second it adds to the fraction the clock
       stands at to pass a whole second: the one sum in the wait that carries. */
    CHECK_EQ(clock_gettime(CLOCK_MONOTONIC, &mono), 0);
    int over = 1005 - (int)(mono.tv_nsec / 1000000);
    int long_wait = 1000 + (over < 1000 ? over : 999);
    int64_t long_sleep = 0;
    clarus_thread sleeper;
    clarus_mutex m;
    clarus_cond  c;
    CHECK_EQ(clarus_mutex_init(&m), CLARUS_E_OK);
    CHECK_EQ(clarus_cond_init(&c), CLARUS_E_OK);
    CHECK_EQ(clarus_thread_start(&sleeper, sleep_long, &long_sleep, 0), CLARUS_E_OK);
    clarus_mutex_lock(&m);
    t0 = clarus_clock_ms();
    bool signalled = true;
    int early = 0;
    while (signalled && clarus_clock_ms() - t0 < long_wait) {
        signalled = clarus_cond_wait_ms(&c, &m, long_wait);
        early += signalled;
    }
    int64_t waited = clarus_clock_ms() - t0;
    clarus_mutex_unlock(&m);
    clarus_thread_join(&sleeper);
    CHECK(!signalled);
    CHECK(early <= 3);          /* a wait may return early with nothing signalled, but not as a habit */
    CHECK(waited >= long_wait - 1);
    CHECK(waited < 10000);
    CHECK(long_sleep >= 1009);
    CHECK(long_sleep < 10000);
    clarus_cond_destroy(&c);
    clarus_mutex_destroy(&m);

    /* No time, and less than none, is no sleep. */
    t0 = clarus_clock_ms();
    for (int i = 0; i < 1000; i++) { clarus_sleep_ms(0); clarus_sleep_ms(-1); clarus_sleep_ms(-2000000000); }
    CHECK(clarus_clock_ms() - t0 < 2000);

    /* A signal that arrives during a sleep does not shorten it. */
    struct sigaction act, old;
    memset(&act, 0, sizeof act);
    act.sa_handler = on_signal;
    sigemptyset(&act.sa_mask);
    CHECK_EQ(sigaction(SIGUSR1, &act, &old), 0);
    sigset_t usr1, inherited;
    sigemptyset(&usr1);
    sigaddset(&usr1, SIGUSR1);
    pthread_sigmask(SIG_UNBLOCK, &usr1, &inherited);
    nagger n = { .whom = pthread_self(), .sent = 0 };
    clarus_thread t;
    CHECK_EQ(clarus_thread_start(&t, nag, &n, 0), CLARUS_E_OK);
    t0 = clarus_clock_ms();
    clarus_sleep_ms(150);
    slept = clarus_clock_ms() - t0;
    clarus_thread_join(&t);
    CHECK_EQ(n.sent, 12);
    CHECK(slept >= 149);
    CHECK(slept < 10000);
    pthread_sigmask(SIG_SETMASK, &inherited, NULL);
    sigaction(SIGUSR1, &old, NULL);

    return clarus_test_end();
}
