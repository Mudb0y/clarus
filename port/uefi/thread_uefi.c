/*
 * thread_uefi.c -- base/thread.h for UEFI firmware, which has no threads. Contract:
 * src/base/thread.h, whose own thread.c is left out of a UEFI build (build.zig).
 *
 * The mutex is a spin lock (port/uefi/clarus_thread_uefi.h says why). Threads and condition
 * variables are for the ECI layer only, which a UEFI build does not have: starting a thread fails as
 * a system that would not make one does, a condition variable cannot be made, and there is no clock
 * to sleep on.
 */
#include "base/thread.h"

/* ---- locks ------------------------------------------------------------------------------------- */

int clarus_mutex_init(clarus_mutex *m)
{
    atomic_flag_clear_explicit(&m->held, memory_order_relaxed);
    return CLARUS_E_OK;
}

void clarus_mutex_destroy(clarus_mutex *m) { (void)m; }

void clarus_mutex_lock(clarus_mutex *m)
{
    while (atomic_flag_test_and_set_explicit(&m->held, memory_order_acquire)) {
        /* the processor's own spin-wait hint, where it has one; a plain retry otherwise */
#if defined(__x86_64__) || defined(__i386__)
        __builtin_ia32_pause();
#elif defined(__aarch64__) || defined(__arm__)
        __asm__ __volatile__("yield");
#elif defined(__riscv)
        __asm__ __volatile__(".insn i 0x0F, 0, x0, x0, 0x010"); /* pause (Zihintpause), a no-op without it */
#elif defined(__loongarch__)
        __asm__ __volatile__("dbar 0x700");
#endif
    }
}

void clarus_mutex_unlock(clarus_mutex *m)
{
    atomic_flag_clear_explicit(&m->held, memory_order_release);
}

/* ---- what only the ECI layer uses ---------------------------------------------------------------- */

int clarus_cond_init(clarus_cond *c)
{
    c->unused = 0;
    return CLARUS_E_NOMEM;
}

void clarus_cond_destroy(clarus_cond *c) { (void)c; }
void clarus_cond_wait(clarus_cond *c, clarus_mutex *m) { (void)c; (void)m; }

bool clarus_cond_wait_ms(clarus_cond *c, clarus_mutex *m, int ms)
{
    (void)c; (void)m; (void)ms;
    return false;
}

void clarus_cond_signal(clarus_cond *c)    { (void)c; }
void clarus_cond_broadcast(clarus_cond *c) { (void)c; }

int clarus_thread_start(clarus_thread *t, void (*fn)(void *arg), void *arg, size_t stack_bytes)
{
    (void)arg; (void)stack_bytes;
    t->started = false;
    return fn == NULL ? CLARUS_E_ARG : CLARUS_E_NOMEM;
}

void clarus_thread_join(clarus_thread *t) { (void)t; }

int64_t clarus_clock_ms(void) { return 0; }
void clarus_sleep_ms(int ms) { (void)ms; }
