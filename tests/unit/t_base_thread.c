/*
 * base/thread.h: mutexes, condition variables, and threads. -Dsanitize=thread adds thread-sanitiser
 * checking over concurrent accesses and locking discipline.
 */
#define _GNU_SOURCE 1           /* pthread_getattr_np: to read back the stack a thread was given */

#include <signal.h>
#include <string.h>

#include "base/thread.h"
#include "test.h"

#if defined(__linux__)
#include <link.h>

/* The thread-local storage of every object loaded, which glibc takes from each thread's stack (and
   which clarus_thread_start adds to the stack it asks for). */
static int add_tls(struct dl_phdr_info *info, size_t size, void *bytes)
{
    (void)size;
    for (size_t i = 0; i < info->dlpi_phnum; i++)
        if (info->dlpi_phdr[i].p_type == PT_TLS)
            *(size_t *)bytes += info->dlpi_phdr[i].p_memsz + info->dlpi_phdr[i].p_align;
    return 0;
}

static size_t tls_bytes(void)
{
    size_t bytes = 0;
    dl_iterate_phdr(add_tls, &bytes);
    return bytes;
}
#endif

#if defined(CLARUS_SANITIZE_ADDRESS) || defined(CLARUS_SANITIZE_THREAD) || \
    defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#  define STACK_SCALE 4         /* base/thread.h: four times the stack in a build with a sanitiser */
#else
#  define STACK_SCALE 1
#endif

/* ---- mutual exclusion -------------------------------------------------------------------------- */

enum { COUNTERS = 8, COUNT_EACH = 20000 };

typedef struct counter {
    clarus_mutex m;
    long      count;
} counter;

static void count_up(void *arg)
{
    counter *c = arg;
    for (int i = 0; i < COUNT_EACH; i++) {
        clarus_mutex_lock(&c->m);
        c->count++;
        clarus_mutex_unlock(&c->m);
    }
}

static clarus_mutex static_mutex = CLARUS_MUTEX_INIT(static_mutex);
static long      static_count;

static void count_up_static(void *arg)
{
    (void)arg;
    for (int i = 0; i < COUNT_EACH; i++) {
        clarus_mutex_lock(&static_mutex);
        static_count++;
        clarus_mutex_unlock(&static_mutex);
    }
}

/* ---- condition variables ----------------------------------------------------------------------- */

typedef struct gate {
    clarus_mutex m;
    clarus_cond  c;
    int       open;             /* what the waiters wait for            */
    int       waiting;          /* waiters that have reached their wait */
    int       through;          /* waiters that have come out of it     */
} gate;

static void wait_at_gate(void *arg)
{
    gate *g = arg;
    clarus_mutex_lock(&g->m);
    g->waiting++;
    clarus_cond_broadcast(&g->c);
    while (!g->open) clarus_cond_wait(&g->c, &g->m);
    g->through++;
    clarus_mutex_unlock(&g->m);
}

static void open_gate_soon(void *arg)
{
    gate *g = arg;
    clarus_sleep_ms(20);
    clarus_mutex_lock(&g->m);
    g->open = 1;
    clarus_cond_signal(&g->c);
    clarus_mutex_unlock(&g->m);
}

/* ---- what a new thread is given ---------------------------------------------------------------- */

typedef struct probe {
    int      ran;
    int      arg_seen;
    sigset_t mask;              /* the thread's signal mask */
    size_t   stack;             /* the size of its stack    */
    int      depth_reached;
} probe;

static void look_around(void *arg)
{
    probe *p = arg;
    p->ran = 1;
    pthread_sigmask(SIG_SETMASK, NULL, &p->mask);
#if defined(__linux__)
    pthread_attr_t at;
    if (pthread_getattr_np(pthread_self(), &at) == 0) {
        void *addr = NULL;
        pthread_attr_getstack(&at, &addr, &p->stack);
        pthread_attr_destroy(&at);
    }
#endif
}

/* Uses about 6 KiB of stack a level: under the 8 KiB a function may have, and thirty levels of it
   are most of what the default stack is for. */
__attribute__((noinline)) static int descend(int depth, volatile uint8_t *above)
{
    volatile uint8_t frame[6000];
    for (size_t i = 0; i < sizeof frame; i += 256) frame[i] = (uint8_t)depth;
    if (above != NULL) above[0] = frame[0];
    int below = depth > 1 ? descend(depth - 1, frame) : 0;
    return below + (frame[256] == (uint8_t)depth);
}

static void use_the_stack(void *arg)
{
    probe *p = arg;
    p->depth_reached = descend(30, NULL);
}

static void say_seven(void *arg) { *(int *)arg = 7; }

static void finish_late(void *arg)
{
    clarus_sleep_ms(30);
    *(int *)arg = 1;
}

static void do_nothing(void *arg) { (void)arg; }

int main(void)
{
    /* ---- mutexes ---- */
    counter c = { .count = 0 };
    int rc = clarus_mutex_init(&c.m);
    SKIP_IF_NOSYS(rc, "base/thread.c");
    CHECK_EQ(rc, CLARUS_E_OK);

    clarus_thread th[COUNTERS];
    memset(th, 0, sizeof th);
    for (int i = 0; i < COUNTERS; i++) CHECK_EQ(clarus_thread_start(&th[i], count_up, &c, 0), CLARUS_E_OK);
    for (int i = 0; i < COUNTERS; i++) clarus_thread_join(&th[i]);
    CHECK_EQ(c.count, (long)COUNTERS * COUNT_EACH);
    clarus_mutex_destroy(&c.m);

    /* A statically initialised mutex needs no call before its first lock. */
    for (int i = 0; i < COUNTERS; i++) CHECK_EQ(clarus_thread_start(&th[i], count_up_static, NULL, 0), CLARUS_E_OK);
    for (int i = 0; i < COUNTERS; i++) clarus_thread_join(&th[i]);
    CHECK_EQ(static_count, (long)COUNTERS * COUNT_EACH);

    /* ---- condition variables ---- */
    gate g = { .open = 0 };
    CHECK_EQ(clarus_mutex_init(&g.m), CLARUS_E_OK);
    CHECK_EQ(clarus_cond_init(&g.c), CLARUS_E_OK);

    /* A wait with nothing signalled ends when its time is up, and says so; and not much before:
       a clock that reads whole milliseconds may make fifty look like forty-nine. */
    clarus_mutex_lock(&g.m);
    int64_t t0 = clarus_clock_ms();
    bool signalled = true;
    while (signalled && clarus_clock_ms() - t0 < 50) signalled = clarus_cond_wait_ms(&g.c, &g.m, 50);
    int64_t waited = clarus_clock_ms() - t0;
    CHECK(!signalled);
    CHECK(waited >= 49);
    CHECK(waited < 5000);
    /* A wait of no length, or of less, is over at once. */
    t0 = clarus_clock_ms();
    CHECK(!clarus_cond_wait_ms(&g.c, &g.m, 0));
    CHECK(!clarus_cond_wait_ms(&g.c, &g.m, -1000));
    CHECK(clarus_clock_ms() - t0 < 1000);
    clarus_mutex_unlock(&g.m);

    /* A signal ends a timed wait long before its time, and the wait says it was not the time. */
    clarus_thread opener;
    CHECK_EQ(clarus_thread_start(&opener, open_gate_soon, &g, 0), CLARUS_E_OK);
    clarus_mutex_lock(&g.m);
    t0 = clarus_clock_ms();
    bool in_time = true;
    while (!g.open && in_time) in_time = clarus_cond_wait_ms(&g.c, &g.m, 20000);
    waited = clarus_clock_ms() - t0;
    CHECK(g.open);
    CHECK(in_time);
    CHECK(waited < 10000);
    clarus_mutex_unlock(&g.m);
    clarus_thread_join(&opener);

    /* A broadcast lets every waiter through; before it, none. */
    clarus_mutex_lock(&g.m);
    g.open = 0;
    clarus_mutex_unlock(&g.m);
    for (int i = 0; i < COUNTERS; i++) CHECK_EQ(clarus_thread_start(&th[i], wait_at_gate, &g, 0), CLARUS_E_OK);
    clarus_mutex_lock(&g.m);
    while (g.waiting < COUNTERS) clarus_cond_wait(&g.c, &g.m);
    CHECK_EQ(g.through, 0);
    g.open = 1;
    clarus_cond_broadcast(&g.c);
    clarus_mutex_unlock(&g.m);
    for (int i = 0; i < COUNTERS; i++) clarus_thread_join(&th[i]);
    CHECK_EQ(g.through, COUNTERS);
    clarus_cond_destroy(&g.c);
    clarus_mutex_destroy(&g.m);

    /* ---- threads ---- */

    /* The function runs with its argument, and join waits for it to have finished. */
    int seven = 0, late = 0;
    clarus_thread t;
    CHECK_EQ(clarus_thread_start(&t, say_seven, &seven, 0), CLARUS_E_OK);
    clarus_thread_join(&t);
    CHECK_EQ(seven, 7);
    CHECK_EQ(clarus_thread_start(&t, finish_late, &late, 0), CLARUS_E_OK);
    clarus_thread_join(&t);
    CHECK_EQ(late, 1);
    clarus_thread_join(&t);                    /* joined already: ignored */
    clarus_thread never;
    memset(&never, 0, sizeof never);
    clarus_thread_join(&never);                /* never started: ignored  */
    clarus_thread_join(NULL);
    CHECK_EQ(clarus_thread_start(&never, NULL, NULL, 0), CLARUS_E_ARG);
    clarus_thread_join(&never);

    /* A new thread has every signal blocked, so that a host program's handlers run on the host's
       own threads; and starting one leaves the starter's own mask as it was. "Every signal" is
       every one a thread can block: two cannot be blocked by anyone, the C library keeps the
       first real-time ones for itself, and an emulator may keep another. So what can be blocked
       is found by trying, here, and the new thread must have exactly that. */
    sigset_t none, all, blockable, inherited, before, after;
    sigemptyset(&none);
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, &inherited);     /* whatever ran this test may block some */
    pthread_sigmask(SIG_SETMASK, NULL, &blockable);
    pthread_sigmask(SIG_SETMASK, &none, NULL);
    pthread_sigmask(SIG_SETMASK, NULL, &before);
    CHECK_EQ(sigismember(&blockable, SIGTERM), 1);
    CHECK_EQ(sigismember(&blockable, SIGINT), 1);
    CHECK_EQ(sigismember(&blockable, SIGUSR1), 1);
    CHECK_EQ(sigismember(&blockable, SIGALRM), 1);
    probe p;
    memset(&p, 0, sizeof p);
    sigemptyset(&p.mask);
    CHECK_EQ(clarus_thread_start(&t, look_around, &p, 0), CLARUS_E_OK);
    clarus_thread_join(&t);
    pthread_sigmask(SIG_SETMASK, NULL, &after);
    CHECK_EQ(p.ran, 1);
    int last = 31, open_signals = 0, moved = 0, blocked = 0;
#if defined(SIGRTMAX)
    last = SIGRTMAX;
#endif
    for (int sig = 1; sig <= last; sig++) {
        if (sigismember(&blockable, sig) != 1) continue;
        blocked++;
        if (sigismember(&p.mask, sig) != 1) open_signals++;
        if (sigismember(&before, sig) != sigismember(&after, sig)) moved++;
    }
    CHECK(blocked >= 29);                   /* the classic signals less the two, at the least */
    CHECK_EQ(open_signals, 0);
    CHECK_EQ(moved, 0);
    CHECK_EQ(sigismember(&after, SIGTERM), 0);
    pthread_sigmask(SIG_SETMASK, &inherited, NULL);

#if defined(__linux__)
    /* The stack is what was asked for. The default is 256 KiB and not whatever the system gives
       a thread that asks for nothing, which is megabytes; every thread of this test so far had
       the default, so none can have been handed a larger one that an earlier thread left behind
       (the C library keeps the stacks of finished threads and gives them out again to whoever
       asks for no more than they hold, which is why only this first size is bounded above). */
    size_t want = CLARUS_THREAD_STACK * STACK_SCALE;
    CHECK(p.stack + 8192 >= want);
    CHECK(p.stack <= 2 * want + tls_bytes());   /* the C library takes the TLS from the stack */
    /* A size of the caller's. */
    memset(&p, 0, sizeof p);
    CHECK_EQ(clarus_thread_start(&t, look_around, &p, 3 * CLARUS_THREAD_STACK), CLARUS_E_OK);
    clarus_thread_join(&t);
    CHECK_EQ(p.ran, 1);
    CHECK(p.stack + 8192 >= 3 * want);
    /* A size too small for any thread is raised to the least a thread is given, 64 KiB. */
    memset(&p, 0, sizeof p);
    CHECK_EQ(clarus_thread_start(&t, look_around, &p, 1), CLARUS_E_OK);
    clarus_thread_join(&t);
    CHECK_EQ(p.ran, 1);
    CHECK(p.stack + 8192 >= (size_t)65536 * STACK_SCALE);
#endif

    /* The default stack holds what the core's budget allows: thirty levels of 6 KiB frames. */
    memset(&p, 0, sizeof p);
    CHECK_EQ(clarus_thread_start(&t, use_the_stack, &p, 0), CLARUS_E_OK);
    clarus_thread_join(&t);
    CHECK_EQ(p.depth_reached, 30);

    /* Threads come and go: started and joined a few hundred times, nothing left behind (the
       address sanitiser would say so) and nothing that slows down. */
    int refused = 0;
    for (int i = 0; i < 300 && refused == 0; i++) {
        refused += clarus_thread_start(&t, do_nothing, NULL, 0) != CLARUS_E_OK;
        clarus_thread_join(&t);
    }
    CHECK_EQ(refused, 0);

    /* Locks and condition variables are made and unmade as instances are. */
    for (int i = 0; i < 1000 && refused == 0; i++) {
        clarus_mutex m;
        clarus_cond  cv;
        refused += clarus_mutex_init(&m) != CLARUS_E_OK;
        refused += clarus_cond_init(&cv) != CLARUS_E_OK;
        clarus_mutex_lock(&m);
        clarus_cond_signal(&cv);
        clarus_mutex_unlock(&m);
        clarus_cond_destroy(&cv);
        clarus_mutex_destroy(&m);
    }
    CHECK_EQ(refused, 0);

    return clarus_test_end();
}
