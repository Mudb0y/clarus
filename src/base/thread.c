/*
 * base/thread.c -- threads, locks and the monotonic clock over POSIX threads. Contract:
 * base/thread.h. On Windows this file compiles to nothing and port/win32 supplies the functions
 * over the Win32 primitives.
 */

/* pthread_cond_timedwait_relative_np is Apple's own, hidden under _POSIX_C_SOURCE alone, and so
   is glibc's dl_iterate_phdr (clarus_thread_tls_size). */
#define _DARWIN_C_SOURCE 1
#if defined(__ELF__) && !defined(_GNU_SOURCE)
#  define _GNU_SOURCE 1
#endif

#include "base/thread.h"

#if !defined(_WIN32)

#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#if defined(__ELF__)
#  include <link.h>
#endif

/* A sanitiser enlarges every frame, so a sanitised build gets four times the stack it is asked
   for. build.zig says which build this is (CLARUS_SANITIZE_THREAD for -Dsanitize=thread); the
   compiler's own macros are read as well, for a build that asked for a sanitiser otherwise. */
#if defined(CLARUS_SANITIZE_ADDRESS) || defined(CLARUS_SANITIZE_THREAD) || \
    defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#  define CLARUS_STACK_SCALE 4
#else
#  define CLARUS_STACK_SCALE 1
#endif

/* ---- locks ------------------------------------------------------------------------------------- */

int clarus_mutex_init(clarus_mutex *m)
{
    return pthread_mutex_init(&m->m, NULL) == 0 ? CLARUS_E_OK : CLARUS_E_NOMEM;
}

void clarus_mutex_destroy(clarus_mutex *m) { pthread_mutex_destroy(&m->m); }
void clarus_mutex_lock(clarus_mutex *m)    { pthread_mutex_lock(&m->m); }
void clarus_mutex_unlock(clarus_mutex *m)  { pthread_mutex_unlock(&m->m); }

int clarus_cond_init(clarus_cond *c)
{
    pthread_condattr_t at;
    if (pthread_condattr_init(&at) != 0) return CLARUS_E_NOMEM;
#if defined(__APPLE__)
    /* Apple's threads have no clock attribute; timed waits there are relative (below), which
       is what a monotonic clock gives. */
    int rc = pthread_cond_init(&c->c, &at);
#else
    int rc = pthread_condattr_setclock(&at, CLOCK_MONOTONIC);
    if (rc == 0) rc = pthread_cond_init(&c->c, &at);
#endif
    pthread_condattr_destroy(&at);
    return rc == 0 ? CLARUS_E_OK : CLARUS_E_NOMEM;
}

void clarus_cond_destroy(clarus_cond *c)             { pthread_cond_destroy(&c->c); }
void clarus_cond_wait(clarus_cond *c, clarus_mutex *m)  { pthread_cond_wait(&c->c, &m->m); }
void clarus_cond_signal(clarus_cond *c)              { pthread_cond_signal(&c->c); }
void clarus_cond_broadcast(clarus_cond *c)           { pthread_cond_broadcast(&c->c); }

bool clarus_cond_wait_ms(clarus_cond *c, clarus_mutex *m, int ms)
{
#if defined(__APPLE__)
    /* A relative wait, measured by the system on a clock the wall clock does not move. */
    struct timespec rel = { 0, 0 };
    if (ms > 0) { rel.tv_sec = ms / 1000; rel.tv_nsec = (long)(ms % 1000) * 1000000L; }
    return pthread_cond_timedwait_relative_np(&c->c, &m->m, &rel) != ETIMEDOUT;
#else
    struct timespec until;
    if (clock_gettime(CLOCK_MONOTONIC, &until) != 0) return false;
    if (ms > 0) {
        until.tv_sec  += ms / 1000;
        until.tv_nsec += (long)(ms % 1000) * 1000000L;
        if (until.tv_nsec >= 1000000000L) { until.tv_sec += 1; until.tv_nsec -= 1000000000L; }
    }
    /* With the time already past (ms <= 0) this gives the mutex up, takes it again and reports
       the timeout, which is what the contract says of a wait of no length. */
    return pthread_cond_timedwait(&c->c, &m->m, &until) != ETIMEDOUT;
#endif
}

/* ---- threads ----------------------------------------------------------------------------------- */

/* What a new thread is to run. It is on the heap and the thread frees it, so that nothing of the
   starter's has to outlive clarus_thread_start. */
typedef struct clarus_thread_boot {
    void (*fn)(void *arg);
    void  *arg;
} clarus_thread_boot;

static void *clarus_thread_main(void *p)
{
    clarus_thread_boot boot = *(clarus_thread_boot *)p;
    free(p);
    boot.fn(boot.arg);
    return NULL;
}

/* The least stack a thread is given, whatever was asked for. The platform's own minimum does not
   count what the C library and a signal's frame take from the stack, and a thread made with it
   may be refused or may not get as far as its function. */
#define CLARUS_THREAD_STACK_LEAST ((size_t)64 * 1024)

#if defined(__ELF__)
static int clarus_thread_add_tls(struct dl_phdr_info *info, size_t size, void *bytes)
{
    (void)size;
    for (size_t i = 0; i < info->dlpi_phnum; i++)
        if (info->dlpi_phdr[i].p_type == PT_TLS)
            *(size_t *)bytes += info->dlpi_phdr[i].p_memsz + info->dlpi_phdr[i].p_align;
    return 0;
}
#endif

/* The thread-local storage of every object loaded, which the threads library of an ELF system
   (glibc, musl, Bionic, the BSDs') takes from the stack of each thread it starts: a stack of the
   size asked for alone may then be refused (EINVAL) or leave the thread little. It is large in a
   debug build, whose sanitiser runtime keeps a 256 KiB signal stack in thread-local storage. */
static size_t clarus_thread_tls_size(void)
{
    size_t bytes = 0;
#if defined(__ELF__)
    dl_iterate_phdr(clarus_thread_add_tls, &bytes);
#endif
    return bytes;
}

/* The stack to ask the system for: at least the least, scaled for a sanitiser, with room for the
   thread-local storage, in whole pages (some systems refuse a size that is not). 0 for a size
   nobody has. */
static size_t clarus_thread_stack_size(size_t stack_bytes)
{
    size_t size = stack_bytes != 0 ? stack_bytes : CLARUS_THREAD_STACK;
    size_t tls = clarus_thread_tls_size();
    if (size < CLARUS_THREAD_STACK_LEAST) size = CLARUS_THREAD_STACK_LEAST;
    if (size > SIZE_MAX / (2 * CLARUS_STACK_SCALE)) return 0;
    size *= CLARUS_STACK_SCALE;
    if (tls > SIZE_MAX / 2 - size) return 0;
    size += tls;
#if defined(PTHREAD_STACK_MIN)
    if (size < (size_t)PTHREAD_STACK_MIN) size = (size_t)PTHREAD_STACK_MIN;
#endif
    long page = sysconf(_SC_PAGESIZE);
    size_t pg = page > 0 ? (size_t)page : 4096;
    return (size + (pg - 1)) / pg * pg;
}

int clarus_thread_start(clarus_thread *t, void (*fn)(void *arg), void *arg, size_t stack_bytes)
{
    t->started = false;
    if (fn == NULL) return CLARUS_E_ARG;
    size_t stack = clarus_thread_stack_size(stack_bytes);
    if (stack == 0) return CLARUS_E_NOMEM;

    clarus_thread_boot *boot = malloc(sizeof *boot);
    if (boot == NULL) return CLARUS_E_NOMEM;
    boot->fn  = fn;
    boot->arg = arg;

    pthread_attr_t at;
    if (pthread_attr_init(&at) != 0) { free(boot); return CLARUS_E_NOMEM; }
    int rc = pthread_attr_setstacksize(&at, stack);
    if (rc == 0) {
        /* A thread starts with its creator's signal mask. Every signal is blocked here for the
           moment of creation, so the new thread has them blocked from its first instruction and
           there is no window in which a host program's handler could run on it. */
        sigset_t all, old;
        sigfillset(&all);
        pthread_sigmask(SIG_SETMASK, &all, &old);
        rc = pthread_create(&t->t, &at, clarus_thread_main, boot);
        pthread_sigmask(SIG_SETMASK, &old, NULL);
    }
    pthread_attr_destroy(&at);
    if (rc != 0) { free(boot); return CLARUS_E_NOMEM; }
    t->started = true;
    return CLARUS_E_OK;
}

void clarus_thread_join(clarus_thread *t)
{
    if (t == NULL || !t->started) return;
    pthread_join(t->t, NULL);
    t->started = false;
}

/* ---- the clock --------------------------------------------------------------------------------- */

int64_t clarus_clock_ms(void)
{
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) return 0;
    return (int64_t)now.tv_sec * 1000 + (int64_t)(now.tv_nsec / 1000000L);
}

void clarus_sleep_ms(int ms)
{
    if (ms <= 0) return;
    struct timespec left = { .tv_sec = ms / 1000, .tv_nsec = (long)(ms % 1000) * 1000000L };
    /* nanosleep writes what is left of the time when a signal cuts it short. */
    while (nanosleep(&left, &left) != 0 && errno == EINTR) { }
}

#else  /* _WIN32 */

/* ISO C forbids an empty translation unit. */
typedef int clarus_thread_c_is_not_for_windows;

#endif
