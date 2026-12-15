/*
 * thread_win32.c -- base/thread.h over the Win32 primitives. Contract: src/base/thread.h, whose
 * own thread.c compiles to nothing on Windows.
 *
 * A worker thread holds a reference to this module for as long as it runs and gives it up as it
 * ends (FreeLibraryAndExitThread), so a program that unloads eci.dll while an instance is alive
 * finds the code still there; DllMain is not defined, avoiding loader-lock hazards.
 */
#include "base/thread.h"

#if defined(_WIN32)

#include <stdlib.h>

/* ---- locks ------------------------------------------------------------------------------------- */

int clarus_mutex_init(clarus_mutex *m)
{
    InitializeSRWLock(&m->m);
    return CLARUS_E_OK;
}

void clarus_mutex_destroy(clarus_mutex *m) { (void)m; }
void clarus_mutex_lock(clarus_mutex *m)    { AcquireSRWLockExclusive(&m->m); }
void clarus_mutex_unlock(clarus_mutex *m)  { ReleaseSRWLockExclusive(&m->m); }

int clarus_cond_init(clarus_cond *c)
{
    InitializeConditionVariable(&c->c);
    return CLARUS_E_OK;
}

void clarus_cond_destroy(clarus_cond *c) { (void)c; }

void clarus_cond_wait(clarus_cond *c, clarus_mutex *m)
{
    SleepConditionVariableSRW(&c->c, &m->m, INFINITE, 0);
}

/* The wait is measured by the system on its own clock, which does not move with the wall clock. */
bool clarus_cond_wait_ms(clarus_cond *c, clarus_mutex *m, int ms)
{
    DWORD wait = ms > 0 ? (DWORD)ms : 0;

    if (SleepConditionVariableSRW(&c->c, &m->m, wait, 0))
        return true;
    return GetLastError() != ERROR_TIMEOUT;
}

void clarus_cond_signal(clarus_cond *c)    { WakeConditionVariable(&c->c); }
void clarus_cond_broadcast(clarus_cond *c) { WakeAllConditionVariable(&c->c); }

/* ---- threads ----------------------------------------------------------------------------------- */

typedef struct clarus_thread_boot {
    void (*fn)(void *arg);
    void  *arg;
    HMODULE module;             /* the reference this thread holds, or NULL */
} clarus_thread_boot;

/* An address inside this module, to ask the system which module that is. */
static const char clarus_module_anchor = 0;

/* The least stack a thread is given, whatever was asked for (as on the other platforms). */
#define CLARUS_THREAD_STACK_LEAST ((size_t)64 * 1024)

static DWORD WINAPI clarus_thread_main(LPVOID p)
{
    clarus_thread_boot boot = *(clarus_thread_boot *)p;

    free(p);
    boot.fn(boot.arg);
    /* Nothing after this line is this module's code but the call itself. */
    if (boot.module != NULL)
        FreeLibraryAndExitThread(boot.module, 0);
    return 0;
}

int clarus_thread_start(clarus_thread *t, void (*fn)(void *arg), void *arg, size_t stack_bytes)
{
    clarus_thread_boot *boot;
    size_t stack;
    HANDLE h;

    t->h = NULL;
    t->started = false;
    if (fn == NULL)
        return CLARUS_E_ARG;
    stack = stack_bytes != 0 ? stack_bytes : CLARUS_THREAD_STACK;
    if (stack < CLARUS_THREAD_STACK_LEAST)
        stack = CLARUS_THREAD_STACK_LEAST;
    stack = (stack + 4095) / 4096 * 4096;

    boot = malloc(sizeof *boot);
    if (boot == NULL)
        return CLARUS_E_NOMEM;
    boot->fn = fn;
    boot->arg = arg;
    boot->module = NULL;
    /* A static library has no module of its own to hold; the call fails and the thread runs
       without the reference, which only matters to a program that unloads the library. */
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, (LPCWSTR)&clarus_module_anchor,
                            &boot->module))
        boot->module = NULL;

    h = CreateThread(NULL, stack, clarus_thread_main, boot, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
    if (h == NULL) {
        if (boot->module != NULL)
            FreeLibrary(boot->module);
        free(boot);
        return CLARUS_E_NOMEM;
    }
    t->h = h;
    t->started = true;
    return CLARUS_E_OK;
}

void clarus_thread_join(clarus_thread *t)
{
    if (t == NULL || !t->started)
        return;
    WaitForSingleObject(t->h, INFINITE);
    CloseHandle(t->h);
    t->h = NULL;
    t->started = false;
}

/* ---- the clock --------------------------------------------------------------------------------- */

int64_t clarus_clock_ms(void)
{
    LARGE_INTEGER freq, now;

    if (!QueryPerformanceFrequency(&freq) || freq.QuadPart <= 0 || !QueryPerformanceCounter(&now))
        return (int64_t)GetTickCount64();
    return (int64_t)(now.QuadPart / freq.QuadPart) * 1000
         + (int64_t)(now.QuadPart % freq.QuadPart) * 1000 / freq.QuadPart;
}

void clarus_sleep_ms(int ms)
{
    int64_t until;

    if (ms <= 0)
        return;
    /* Sleep may return a little early on a coarse timer: go on until the time has passed. */
    until = clarus_clock_ms() + ms;
    for (;;) {
        int64_t left = until - clarus_clock_ms();
        if (left <= 0)
            return;
        Sleep((DWORD)left);
    }
}

#else
typedef int clarus_thread_win32_c_is_for_windows_only;
#endif
