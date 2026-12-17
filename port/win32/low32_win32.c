/*
 * low32_win32.c -- the pool of slots below 4 GiB on Windows. Contract: src/base/low32.h, whose
 * own low32.c compiles to nothing here.
 *
 * A 32-bit build has nothing to do: every address fits. A 64-bit build asks for pages at
 * explicit addresses below 4 GiB, VirtualAlloc being the one allocator that takes an address and
 * gives it or fails, never mapping over what is there. It begins just under 2 GiB, so that a
 * caller who sign-extends the callback's int still gets the address (the ELF back end does the
 * same), going down a chunk at a time, steps over what is taken, and goes on in the upper half
 * of the 4 GiB when the lower one has no room.
 */
#include "base/low32.h"

#if defined(_WIN32)

#include <stdlib.h>
#include <string.h>

#if UINTPTR_MAX > 0xFFFFFFFFu

#include "base/thread.h"

#define LOW_CHUNK    ((size_t)64 * 1024)        /* one allocation granule                           */
#define LOW_PER      (LOW_CHUNK / CLARUS_LOW32_SLOT)
#define LOW_LOW_TOP  ((uintptr_t)0x7fff0000)
#define LOW_HIGH_TOP ((uintptr_t)0xffff0000)
#define LOW_HALF     ((uintptr_t)0x80000000)
#define LOW_FLOOR    ((uintptr_t)0x00100000)
#define LOW_STRIDE   ((uintptr_t)0x01000000)
#define LOW_TRIES    260

typedef struct low_link { struct low_link *next; } low_link;

static clarus_mutex  low_lock = CLARUS_MUTEX_INIT(low_lock);
static low_link  *low_free;
static size_t     low_bytes;
static uintptr_t  low_next;                     /* where the next chunk is asked for; 0 before the first */

static uintptr_t low_below(uintptr_t at, uintptr_t step)
{
    bool low = at < LOW_HALF;
    uintptr_t floor = low ? LOW_FLOOR : LOW_HALF;

    if (at >= floor + step)
        return at - step;
    return (low ? LOW_HIGH_TOP : LOW_LOW_TOP) - LOW_CHUNK;
}

/* One more chunk below 4 GiB, or NULL when a search of both halves found no room. Lock held. */
static uint8_t *low_map(void)
{
    uintptr_t want = low_next != 0 ? low_next : LOW_LOW_TOP - LOW_CHUNK;

    for (int tries = 0; tries < LOW_TRIES; tries++) {
        void *got = VirtualAlloc((void *)want, LOW_CHUNK, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        uintptr_t at = want;

        if (got != NULL) {
            low_next = low_below(at, LOW_CHUNK);
            return got;
        }
        want = low_below(want, LOW_STRIDE);
    }
    low_next = want;
    return NULL;
}

static void low_grow(void)
{
    uint8_t *chunk = low_map();

    if (chunk == NULL)
        return;
    low_bytes += LOW_CHUNK;
    for (size_t i = LOW_PER; i-- > 0; ) {
        low_link *slot = (low_link *)(void *)(chunk + i * CLARUS_LOW32_SLOT);
        slot->next = low_free;
        low_free = slot;
    }
}

void *clarus_low32_get(void)
{
    low_link *slot;

    clarus_mutex_lock(&low_lock);
    if (low_free == NULL)
        low_grow();
    slot = low_free;
    if (slot != NULL)
        low_free = slot->next;
    clarus_mutex_unlock(&low_lock);
    if (slot == NULL)
        return NULL;
    return memset(slot, 0, CLARUS_LOW32_SLOT);
}

void clarus_low32_put(void *slot)
{
    low_link *link = slot;

    if (slot == NULL)
        return;
    clarus_mutex_lock(&low_lock);
    link->next = low_free;
    low_free = link;
    clarus_mutex_unlock(&low_lock);
}

size_t clarus_low32_mapped(void)
{
    size_t bytes;

    clarus_mutex_lock(&low_lock);
    bytes = low_bytes;
    clarus_mutex_unlock(&low_lock);
    return bytes;
}

#else  /* a 32-bit build: every address fits */

void  *clarus_low32_get(void)       { return calloc(1, CLARUS_LOW32_SLOT); }
void   clarus_low32_put(void *slot) { free(slot); }
size_t clarus_low32_mapped(void)    { return 0; }

#endif

#else
typedef int clarus_low32_win32_c_is_for_windows_only;
#endif
