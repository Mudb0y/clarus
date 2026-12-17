/*
 * base/scratch.c -- the scratch stack. Contract: base/scratch.h.
 */
#include <stdlib.h>

#include "base/scratch.h"

struct clarus_scratch {
    size_t   cap;        /* bytes at data                                                    */
    size_t   top;        /* bytes in use                                                     */
    size_t   peak;       /* the most top has been                                            */
    bool     temporary;  /* made by clarus_scratch_mark for code with no engine around it    */
    unsigned char *data;
};

/* The calling thread's current stack: C11's thread-local storage where there is some; on UEFI and
   in the Linux kernel, the slot the port or the embedder keeps (base/scratch.h). */
#if defined(__UEFI__) || defined(__KERNEL__)
#define now (*clarus_port_scratch_slot())
#elif defined(CLARUS_SCRATCH_ONE_THREAD)
static clarus_scratch *now;
#else
static _Thread_local clarus_scratch *now;
#endif

/* The mark of a temporary stack's first allocation, which no other mark can equal: positions are
   below the stack's size. Releasing it frees the stack. */
#define TEMPORARY_BASE ((size_t)-1)

int clarus_scratch_create(clarus_scratch **out, size_t bytes)
{
    if (out == NULL)
        return CLARUS_E_ARG;
    *out = NULL;
    if (bytes == 0)
        return CLARUS_E_ARG;
    clarus_scratch *s = malloc(sizeof *s);
    if (s == NULL)
        return CLARUS_E_NOMEM;
    s->data = malloc(bytes);
    if (s->data == NULL) {
        free(s);
        return CLARUS_E_NOMEM;
    }
    s->cap = bytes;
    s->top = 0;
    s->peak = 0;
    s->temporary = false;
    *out = s;
    return 0;
}

void clarus_scratch_destroy(clarus_scratch *s)
{
    if (s == NULL)
        return;
    free(s->data);
    free(s);
}

clarus_scratch *clarus_scratch_enter(clarus_scratch *s)
{
    clarus_scratch *previous = now;

    now = s;
    return previous;
}

void clarus_scratch_leave(clarus_scratch *previous) { now = previous; }

size_t clarus_scratch_mark(void)
{
    if (now != NULL)
        return now->top;
    /* No engine around this code: a temporary stack, freed by the release of this mark. If it
       cannot be made, now stays NULL, every allocation fails, and the release is a no-op. */
    if (clarus_scratch_create(&now, CLARUS_SCRATCH_BYTES) == 0)
        now->temporary = true;
    return TEMPORARY_BASE;
}

void *clarus_scratch_alloc(size_t n, size_t align)
{
    clarus_scratch *s = now;

    if (s == NULL || align == 0 || align > 16 || (align & (align - 1)) != 0)
        return NULL;
    /* aligned by address: malloc's block is only 8-aligned on some 32-bit systems */
    size_t skip = (size_t)(-(uintptr_t)(s->data + s->top) & (uintptr_t)(align - 1));
    if (skip > s->cap - s->top || n > s->cap - s->top - skip)
        return NULL;
    size_t at = s->top + skip;
    s->top = at + n;
    if (s->top > s->peak)
        s->peak = s->top;
    return s->data + at;            /* for n == 0, a pointer that must not be read or written */
}

void clarus_scratch_release(size_t mark)
{
    clarus_scratch *s = now;

    if (mark == TEMPORARY_BASE) {
        if (s != NULL && s->temporary) {
            now = NULL;
            clarus_scratch_destroy(s);
        }
        return;
    }
    if (s != NULL && mark <= s->top)
        s->top = mark;
}

size_t clarus_scratch_peak(const clarus_scratch *s) { return s != NULL ? s->peak : 0; }
