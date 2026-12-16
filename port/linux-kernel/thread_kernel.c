/*
 * thread_kernel.c -- base/thread.h for the Linux kernel. Contract: src/base/thread.h, whose own
 * thread.c is left out of a kernel build. The mutex is the kernel's (port/linux-kernel/
 * clarus_thread_kernel.h says why); threads, condition variables and the clock are the ECI layer's, which a kernel
 * build does not have, and are refused as in UEFI (port/uefi/thread_uefi.c).
 */
#include "base/thread.h"

/* ---- locks ------------------------------------------------------------------------------------- */

int clarus_mutex_init(clarus_mutex *m)
{
    mutex_init(&m->m);
    return CLARUS_E_OK;
}

void clarus_mutex_destroy(clarus_mutex *m) { mutex_destroy(&m->m); }
void clarus_mutex_lock(clarus_mutex *m)    { mutex_lock(&m->m); }
void clarus_mutex_unlock(clarus_mutex *m)  { mutex_unlock(&m->m); }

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
