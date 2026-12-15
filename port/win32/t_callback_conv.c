/*
 * t_callback_conv.c -- tests 32-bit Windows builds with callbacks of both calling conventions:
 * the same sentence is spoken twice, once with a __cdecl callback (for callers built against a
 * classic ECI header without an explicit convention) and once with a __stdcall callback (for
 * callers built with __stdcall or WINFUNCTYPE), verifying identical sample output. Built and run
 * by `zig build test -Dtarget=x86-windows-gnu -Deci` when the ECI layer uses CLARUS_CALL_CALLBACK.
 * Exit 0 on a pass, 77 when the first language is not implemented yet.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "eci.h"

#define NBUF 1024

typedef struct { short buf[NBUF]; uint32_t hash; long n; int calls; short *data_seen; } run;

static void take(run *r, long param)
{
    r->calls++;
    for (long i = 0; i < param; i++)
        r->hash = (r->hash ^ (uint16_t)r->buf[i]) * 16777619u;
    r->n += param;
}

static ECICallbackReturn __attribute__((cdecl)) on_cdecl(ECIHand h, ECIMessage m, long p, void *d)
{
    (void)h;
    if (m == eciWaveformBuffer)
        take(d, p);
    return eciDataProcessed;
}

static int __attribute__((stdcall)) on_stdcall(ECIHand h, ECIMessage m, long p, void *d)
{
    (void)h;
    if (m == eciWaveformBuffer)
        take(d, p);
    return eciDataProcessed;
}

static int speak(void *callback, run *r)
{
    ECIHand h = eciNew();

    memset(r, 0, sizeof *r);
    r->hash = 2166136261u;
    if (h == NULL_ECI_HAND)
        return -1;
    eciRegisterCallback(h, (ECICallback)callback, r);
    eciSetOutputBuffer(h, NBUF, r->buf);
    eciAddText(h, "Two callbacks of two conventions say the same sentence.");
    eciSynthesize(h);
    eciSynchronize(h);
    eciDelete(h);
    return 0;
}

int main(void)
{
    run a, b;
    int rc;

    rc = speak((void *)on_cdecl, &a);
    if (rc < 0) {
        printf("the engine for the build's first language is not implemented yet\n");
        return 77;
    }
    speak((void *)on_stdcall, &b);
    if (a.n == 0 || a.n != b.n || a.hash != b.hash || a.calls != b.calls) {
        fprintf(stderr, "cdecl: %ld samples, hash %08x, %d calls; stdcall: %ld, %08x, %d\n",
                a.n, a.hash, a.calls, b.n, b.hash, b.calls);
        return 1;
    }
    printf("a __cdecl callback and a __stdcall one hear the same %ld samples\n", a.n);
    return 0;
}
