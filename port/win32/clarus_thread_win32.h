/*
 * clarus_thread_win32.h -- the Windows half of base/thread.h: the three types and the static mutex
 * initialiser, over the system's own primitives (slim reader/writer lock, condition variable,
 * thread handle). No winpthreads and no mcfgthread: eci.dll depends on system DLLs only.
 * Found through the include path that mk/target-mingw-common.mk gives a Windows build.
 */
#ifndef CLARUS_THREAD_WIN32_H
#define CLARUS_THREAD_WIN32_H

#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN 1
#endif
#ifndef _WIN32_WINNT
#  define _WIN32_WINNT 0x0600     /* Vista: slim locks and condition variables */
#endif
#include <windows.h>
#include <stdbool.h>

/* An SRW lock is not recursive and is not owned by a thread, which is what base/thread.h says
   of the mutex: a thread that locks it twice waits for itself. */
typedef struct clarus_mutex  { SRWLOCK m; } clarus_mutex;
typedef struct clarus_cond   { CONDITION_VARIABLE c; } clarus_cond;
typedef struct clarus_thread { HANDLE h; bool started; } clarus_thread;
#define CLARUS_MUTEX_INIT { SRWLOCK_INIT }

#endif /* CLARUS_THREAD_WIN32_H */
