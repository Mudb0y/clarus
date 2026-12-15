/*
 * t_thunk.c -- the call to the caller's callback on 32-bit Windows (clarus_callback_win32.h,
 * callback_win32.c), held by itself: the four arguments arrive in order, the answer comes back,
 * and the stack is the caller's own afterwards whether the callback took its arguments off the
 * stack (__stdcall) or left them (__cdecl). Built and run by `zig build test -Dtarget=x86-windows-gnu`.
 * Exit 0 on a pass.
 */
#include <stdio.h>

#include "clarus_callback_win32.h"

static int fails;
static void *got_h, *got_d;
static int got_m;
static long got_p;

static int __attribute__((cdecl)) cb_cdecl(void *h, int m, long p, void *d)
{
    got_h = h; got_m = m; got_p = p; got_d = d;
    return 11;
}

static int __attribute__((stdcall)) cb_stdcall(void *h, int m, long p, void *d)
{
    got_h = h; got_m = m; got_p = p; got_d = d;
    return 22;
}

#define CHECK(c) do { if (!(c)) { fails++; fprintf(stderr, "t_thunk.c:%d: failed: %s\n", __LINE__, #c); } } while (0)

/* Locals that live across the call: a callback that left the stack wrong would show in them or
   in the return that follows. */
static __attribute__((noinline)) int once(void *fn, int want, int msg, long param)
{
    volatile int canary_a = 0x1234abcd, canary_b = 0x5a5a5a5a;
    char here, there;
    int got;

    got_h = got_d = NULL; got_m = -1; got_p = 0;
    got = CLARUS_CALL_CALLBACK(fn, &here, msg, param, &there);
    CHECK(got == want);
    CHECK(got_h == &here && got_d == &there);
    CHECK(got_m == msg && got_p == param);
    CHECK(canary_a == 0x1234abcd && canary_b == 0x5a5a5a5a);
    return got;
}

int main(void)
{
    for (int i = 0; i < 1000; i++) {
        once((void *)cb_cdecl, 11, 3, -7L);
        once((void *)cb_stdcall, 22, 2, 123456L);
        once((void *)cb_stdcall, 22, 6, (long)0x7ffffff0);
        once((void *)cb_cdecl, 11, 0, 0L);
    }
    if (fails != 0)
        return 1;
    puts("the callback call keeps the stack for a __cdecl callback and a __stdcall one");
    return 0;
}
