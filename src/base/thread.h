/*
 * base/thread.h -- threads, locks and the monotonic clock.
 *
 * The only header behind which thread primitives differ by platform: POSIX threads on ELF targets
 * and Android, Win32 primitives on Windows (no winpthreads, so that eci.dll depends on system DLLs
 * only), and spin locks without threads in UEFI firmware (port/uefi/) and in the Linux kernel
 * (port/linux-kernel/). <stdatomic.h> is used
 * directly where atomics are wanted; C11 <threads.h> is not used.
 *
 * Only the ECI layer (src/eci) creates threads and takes locks, with one exception: a dictionary
 * set (text/dict.h) is internally locked because the caller edits it while the worker reads it.
 * The synchronous engine core has no locks and reads no clock.
 *
 * Layer 0.
 */
#ifndef CLARUS_THREAD_H
#define CLARUS_THREAD_H

#include "base/base.h"

#if defined(__UEFI__)
/* UEFI firmware has no threads: port/uefi/ defines the three types and CLARUS_MUTEX_INIT, the
   mutex as a spin lock. */
#  include "clarus_thread_uefi.h"
#elif defined(__KERNEL__)
/* The Linux kernel: port/linux-kernel/ defines them as UEFI's are, the engine being called from one
   kernel thread at a time (and, after a panic, from wherever the panic happened). */
#  include "clarus_thread_kernel.h"
#elif defined(_WIN32)
/* The Windows back end defines these three types and CLARUS_MUTEX_INIT over SRWLOCK,
   CONDITION_VARIABLE, and a thread handle in port/win32/. */
#  include "clarus_thread_win32.h"
#else
#  include <pthread.h>
typedef struct clarus_mutex  { pthread_mutex_t m; } clarus_mutex;
typedef struct clarus_cond   { pthread_cond_t  c; } clarus_cond;
typedef struct clarus_thread { pthread_t t; bool started; } clarus_thread;
#  define CLARUS_MUTEX_INIT(name) { PTHREAD_MUTEX_INITIALIZER }
#endif

/* A mutex that was not statically initialised with CLARUS_MUTEX_INIT(its own name) is initialised here. Returns 0
   or CLARUS_E_NOMEM. The mutex is not recursive: a thread that locks it twice waits for itself. */
int  clarus_mutex_init(clarus_mutex *m);
void clarus_mutex_destroy(clarus_mutex *m);
void clarus_mutex_lock(clarus_mutex *m);
void clarus_mutex_unlock(clarus_mutex *m);

/* Condition variables use the monotonic clock for timed waits, so a change of the wall clock
   neither cuts a wait short nor stretches it. There is no static initialiser: every condition
   variable goes through clarus_cond_init, which returns 0 or CLARUS_E_NOMEM.

   Both waits are called with the mutex held, give it up while they wait and hold it again when
   they return, and both may return with nothing signalled: the caller tests its own condition in
   a loop, as with any condition variable. clarus_cond_wait_ms waits at most ms milliseconds (none at
   all for ms <= 0) and returns false exactly when that time ran out. */
int  clarus_cond_init(clarus_cond *c);
void clarus_cond_destroy(clarus_cond *c);
void clarus_cond_wait(clarus_cond *c, clarus_mutex *m);
bool clarus_cond_wait_ms(clarus_cond *c, clarus_mutex *m, int ms);   /* false on timeout */
void clarus_cond_signal(clarus_cond *c);
void clarus_cond_broadcast(clarus_cond *c);

/* The stack of a thread started with stack_bytes == 0. */
#define CLARUS_THREAD_STACK ((size_t)256 * 1024)

/* Starts fn(arg) on a new thread with a stack of stack_bytes (0 for the default: 256 KiB, and
   four times that in a build with a sanitiser, which enlarges every frame). Everything below
   engine/engine.h runs on such a thread, so the default is a budget the whole core keeps
   (docs/DESIGN.md): no function has more than 8 KiB of automatic storage (the build
   warns: -Wframe-larger-than), nothing recurses without a depth limit of at most 32, and anything
   larger lives in the unit's arena. The new thread blocks every signal, so a host program's
   handlers always run on its own threads. Returns 0, CLARUS_E_NOMEM (the system would not make the
   thread) or CLARUS_E_ARG (fn is NULL); after a failure *t is a thread that was never started.

   A stack_bytes other than 0 is rounded up to whole pages and to no less than 64 KiB, and in a
   build with a sanitiser it too is multiplied by four: the caller sizes a stack for the frames
   of an ordinary build. */
int  clarus_thread_start(clarus_thread *t, void (*fn)(void *arg), void *arg, size_t stack_bytes);

/* Waits for the thread to end. A thread that was never started is ignored, and so is one that
   has been joined already. A thread must not join itself. */
void clarus_thread_join(clarus_thread *t);

/* Milliseconds on a monotonic clock with an arbitrary origin. Used by the ECI delivery pump only,
   for the 30 ms re-offer of an unanswered message. */
int64_t clarus_clock_ms(void);

/* Sleeps the calling thread for about ms milliseconds, and never less: a signal that interrupts
   the sleep does not shorten it. Returns at once for ms <= 0. ECI delivery pump only. */
void clarus_sleep_ms(int ms);

#endif /* CLARUS_THREAD_H */
