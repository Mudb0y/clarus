/*
 * Verify that sanitiser builds abort on signed-integer undefined behaviour (-Dsanitize=undefined,
 * which defines CLARUS_SANITIZE_UNDEFINED, so that undefined behaviour fails a test instead of
 * only printing a diagnostic). Each fault below is executed in a forked child process that must
 * die of it. In a non-sanitiser build the faults are skipped, while the wrapping helpers are
 * tested everywhere to confirm they wrap without triggering sanitiser faults.
 *
 * tests/run.zig turns the abnormal exit of a test into FAIL (checked by tests/vectors/base/t_runner.zig).
 */
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

#include "base/base.h"
#include "base/low32.h"
#include "base/thread.h"
#include "test.h"

/* Runs fault() in a child process. True if the child ended as a program does when nothing is
   wrong; false if it died, or ended with any status but 0. What a sanitiser prints as it stops
   the child is not this test's output and is thrown away. */
static bool survives(void (*fault)(void))
{
    fflush(NULL);
    pid_t child = fork();
    if (child < 0) return false;
    if (child == 0) {
        int nowhere = open("/dev/null", O_WRONLY);
        if (nowhere >= 0) dup2(nowhere, 2);
        fault();
        _exit(0);
    }
    int status = 0;
    if (waitpid(child, &status, 0) != child) return false;
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

static void nothing_wrong(void) { }
static void leave_with_three(void) { _exit(3); }

/* What sample-exact code does where 32-bit arithmetic must wrap: no fault in any build. */
static void wrap_as_said(void)
{
    volatile int32_t big = INT32_MAX, one = 1, least = INT32_MIN, wide = 65536;
    volatile int32_t sum = clarus_add32w(big, one);
    volatile int32_t dif = clarus_sub32w(least, one);
    volatile int32_t pro = clarus_mul32w(wide, wide);
    volatile int16_t low = clarus_wrap16(big);
    if (sum != INT32_MIN || dif != INT32_MAX || pro != 0 || low != -1) _exit(4);
}

#if defined(CLARUS_SANITIZE_UNDEFINED)
/* The same three written plainly, which is what a missing helper looks like. (The operands are
   volatile so that the compiler computes nothing ahead of time and warns of nothing.) */
static void add_past_the_end(void)   { volatile int a = INT_MAX, b = 1;  volatile int c = a + b; (void)c; }
static void sub_past_the_end(void)   { volatile int a = INT_MIN, b = 1;  volatile int c = a - b; (void)c; }
static void mul_past_the_end(void)   { volatile int a = 65536, b = 65536; volatile int c = a * b; (void)c; }
#endif

#if defined(CLARUS_SANITIZE_ADDRESS)
static void write_past_a_block(void)
{
    volatile size_t n = 16;
    volatile uint8_t *p = malloc(n);
    if (p == NULL) return;
    p[n] = 1;
}

/* base/low32.h: "a build with the address sanitiser reports a slot read or written after its
   return, and a slot returned twice". A child that is lent no slot dies of nothing, and the check
   that expects its death then fails, as it should: the claim was not shown. */
static void write_a_returned_slot(void)
{
    volatile uint8_t *slot = clarus_low32_get();
    if (slot == NULL) return;
    clarus_low32_put((void *)(uintptr_t)slot);
    slot[100] = 1;
}

static void read_a_returned_slot(void)
{
    volatile uint8_t *slot = clarus_low32_get();
    if (slot == NULL) return;
    clarus_low32_put((void *)(uintptr_t)slot);
    volatile uint8_t seen = slot[CLARUS_LOW32_SLOT - 1];
    (void)seen;
}

/* The first slot a process is lent is the lowest of the pool's first chunk, and the one above it
   has been lent to nobody: a caller that runs past the end of its own slot is in memory the
   pool never gave out. (Eight bytes past, because the pool keeps a note of its own in the first
   bytes of a slot that is not lent.) */
static void write_past_a_slot(void)
{
    volatile uint8_t *slot = clarus_low32_get();
    if (slot == NULL) return;
    slot[CLARUS_LOW32_SLOT + 8] = 1;
}

static void return_a_slot_twice(void)
{
    void *slot = clarus_low32_get();
    if (slot == NULL) return;
    clarus_low32_put(slot);
    clarus_low32_put(slot);
}

static void use_a_slot_as_lent(void)
{
    uint8_t *slot = clarus_low32_get();
    if (slot == NULL) _exit(5);
    memset(slot, 0x5A, CLARUS_LOW32_SLOT);
    clarus_low32_put(slot);
    slot = clarus_low32_get();                 /* the same slot again, most likely: lent, so usable */
    if (slot == NULL) _exit(5);
    memset(slot, 0xA5, CLARUS_LOW32_SLOT);
    clarus_low32_put(slot);
}
#endif

#if defined(CLARUS_SANITIZE_THREAD)
/* Two threads and one counter with no lock: what a mutex that is not a mutex would look like. */
static long unguarded;

static void count_unguarded(void *arg)
{
    (void)arg;
    for (int i = 0; i < 20000; i++) unguarded++;
}

static void race(void)
{
    clarus_thread a, b;
    if (clarus_thread_start(&a, count_unguarded, NULL, 0) != CLARUS_E_OK) return;
    if (clarus_thread_start(&b, count_unguarded, NULL, 0) != CLARUS_E_OK) { clarus_thread_join(&a); return; }
    clarus_thread_join(&a);
    clarus_thread_join(&b);
    exit(0);        /* not _exit: the sanitiser says what it saw, by its status, as the program ends */
}

static clarus_mutex guard = CLARUS_MUTEX_INIT(guard);
static long guarded;

static void count_guarded(void *arg)
{
    (void)arg;
    for (int i = 0; i < 20000; i++) {
        clarus_mutex_lock(&guard);
        guarded++;
        clarus_mutex_unlock(&guard);
    }
}

static void no_race(void)
{
    clarus_thread a, b;
    if (clarus_thread_start(&a, count_guarded, NULL, 0) != CLARUS_E_OK) _exit(5);
    if (clarus_thread_start(&b, count_guarded, NULL, 0) != CLARUS_E_OK) _exit(5);
    clarus_thread_join(&a);
    clarus_thread_join(&b);
    exit(guarded == 40000 ? 0 : 6);
}
#endif

int main(void)
{
    /* The instrument first: it tells a child that ends well from one that does not. */
    CHECK(survives(nothing_wrong));
    CHECK(!survives(leave_with_three));

    CHECK(survives(wrap_as_said));

#if defined(CLARUS_SANITIZE_UNDEFINED)
    CHECK(!survives(add_past_the_end));
    CHECK(!survives(sub_past_the_end));
    CHECK(!survives(mul_past_the_end));
#endif

#if defined(CLARUS_SANITIZE_ADDRESS)
    CHECK(!survives(write_past_a_block));
    CHECK(survives(use_a_slot_as_lent));
    /* (On a 32-bit build a slot is a block of the heap, and the same three hold of it.) */
    CHECK(!survives(write_a_returned_slot));
    CHECK(!survives(read_a_returned_slot));
    CHECK(!survives(return_a_slot_twice));
    CHECK(!survives(write_past_a_slot));
#endif

#if defined(CLARUS_SANITIZE_THREAD)
    CHECK(survives(no_race));
    CHECK(!survives(race));
#endif

    return clarus_test_end();
}
