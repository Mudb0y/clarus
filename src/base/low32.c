/*
 * base/low32.c -- the pool of slots below 4 GiB, on ELF targets. Contract: base/low32.h. On
 * Windows this file compiles to nothing and port/win32 supplies the functions with addresses it
 * names outright.
 */

/* MAP_ANONYMOUS is not POSIX: the C libraries show it for this, which has to be said before the
   first header is read. */
#define _DEFAULT_SOURCE 1
#define _DARWIN_C_SOURCE 1

#include "base/low32.h"

#if !defined(_WIN32)

#include <stdlib.h>
#include <string.h>

#if UINTPTR_MAX > 0xFFFFFFFFu

/* ---- a 64-bit build: memory asked for at addresses of our choosing ----------------------------- */

#include <sys/mman.h>

#include "base/thread.h"

#if !defined(MAP_ANONYMOUS) && defined(MAP_ANON)
#  define MAP_ANONYMOUS MAP_ANON
#endif

/* On Apple platforms the main executable's __PAGEZERO segment reserves the bottom of the address
   space, and on a 64-bit process it is 4 GiB unless the program was linked otherwise (on arm64
   the kernel refuses to run one that was). Where it covers every place a chunk could go, the pool
   has nothing to search and says so at once rather than mapping and unmapping on every call. */
#if defined(__APPLE__)
#  include <mach-o/dyld.h>
#  include <mach-o/loader.h>
static bool clarus_low32_pagezero_covers(void)
{
    /* Image 0 is the main executable; its load commands follow its header. */
    const struct mach_header_64 *mh = (const struct mach_header_64 *)(const void *)_dyld_get_image_header(0);
    if (mh == NULL || mh->magic != MH_MAGIC_64) return false;
    const uint8_t *lc = (const uint8_t *)(mh + 1);
    for (uint32_t i = 0; i < mh->ncmds; i++) {
        const struct load_command *cmd = (const struct load_command *)(const void *)lc;
        if (cmd->cmd == LC_SEGMENT_64) {
            const struct segment_command_64 *seg = (const struct segment_command_64 *)(const void *)lc;
            if (strncmp(seg->segname, "__PAGEZERO", sizeof seg->segname) == 0)
                return seg->vmaddr + seg->vmsize > (((uint64_t)1 << 32) - 0x10000);
        }
        lc += cmd->cmdsize;
    }
    return false;
}
#else
#  define clarus_low32_pagezero_covers() false
#endif

/* In a build with the address sanitiser a slot that is not lent is poisoned, all but the link
   the pool keeps in it, so that a caller who goes on using a slot it has returned is reported. */
#if defined(__SANITIZE_ADDRESS__)
#  include <sanitizer/asan_interface.h>
#  define CLARUS_LOW32_POISON(p, n)   __asan_poison_memory_region((p), (n))
#  define CLARUS_LOW32_UNPOISON(p, n) __asan_unpoison_memory_region((p), (n))
#else
#  define CLARUS_LOW32_POISON(p, n)   ((void)(p), (void)(n))
#  define CLARUS_LOW32_UNPOISON(p, n) ((void)(p), (void)(n))
#endif

/*
 * The pool grows a chunk at a time and a chunk is cut into slots. Nothing but a hint can be given
 * to the system without the risk of mapping over something that is already there, and a hint is
 * only a hint: where the place is taken the mapping comes back somewhere else, which on a 64-bit
 * system is far above 4 GiB. So the address is looked at on return and a chunk that came back
 * high is given back.
 *
 * Places are tried downwards from just under 2 GiB, each chunk directly below the last, so that
 * the pool is one run of memory far from where a program's heap grows. Under 2 GiB first because
 * the address then survives a caller who sign-extends the callback's int, and because that is
 * where a program built with the address sanitiser may still map (its shadow begins at
 * 0x7fff8000 on x86-64). Past a place that is taken the search steps down 16 MiB at a time; from
 * the bottom of the lower half it goes on in the upper one, which is still below 4 GiB and so
 * still what the published interface asks for, and from there back to the top of the lower.
 */
#define CLARUS_LOW32_CHUNK    ((size_t)64 * 1024)      /* whole pages, whether a page is 4, 16 or 64 KiB */
#define CLARUS_LOW32_PER      (CLARUS_LOW32_CHUNK / CLARUS_LOW32_SLOT)
#define CLARUS_LOW32_LOW_TOP  ((uintptr_t)0x7fff0000)
#define CLARUS_LOW32_HIGH_TOP ((uintptr_t)0xffff0000)
#define CLARUS_LOW32_HALF     ((uintptr_t)0x80000000)
#define CLARUS_LOW32_FLOOR    ((uintptr_t)0x00100000)  /* nothing is asked for in the first megabyte     */
#define CLARUS_LOW32_STRIDE   ((uintptr_t)0x01000000)
#define CLARUS_LOW32_TRIES    260                      /* both halves once, a stride at a time           */

typedef struct clarus_low32_link { struct clarus_low32_link *next; } clarus_low32_link;

static clarus_mutex       clarus_low32_lock = CLARUS_MUTEX_INIT(clarus_low32_lock);
static clarus_low32_link *clarus_low32_free;      /* the slots not lent                                      */
static size_t          clarus_low32_bytes;     /* mapped so far                                           */
static uintptr_t       clarus_low32_next;      /* where the next chunk is asked for; 0 before the first   */

/* The place `step` below `at`, or the top of the other half when this one has no room for it. */
static uintptr_t clarus_low32_below(uintptr_t at, uintptr_t step)
{
    bool low = at < CLARUS_LOW32_HALF;
    uintptr_t floor = low ? CLARUS_LOW32_FLOOR : CLARUS_LOW32_HALF;
    if (at >= floor + step) return at - step;
    return (low ? CLARUS_LOW32_HIGH_TOP : CLARUS_LOW32_LOW_TOP) - CLARUS_LOW32_CHUNK;
}

/* One more chunk below 4 GiB, or NULL when a search of both halves found no place for one: the
   next call searches again, from where this one stopped. Called with the lock held. */
static uint8_t *clarus_low32_map(void)
{
    static int covered = -1;
    if (covered < 0) covered = clarus_low32_pagezero_covers();
    if (covered) return NULL;
    uintptr_t want = clarus_low32_next != 0 ? clarus_low32_next : CLARUS_LOW32_LOW_TOP - CLARUS_LOW32_CHUNK;
    for (int tries = 0; tries < CLARUS_LOW32_TRIES; tries++) {
        void *got = mmap((void *)want, CLARUS_LOW32_CHUNK, PROT_READ | PROT_WRITE,
                         MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (got == MAP_FAILED) {
            /* The system has no memory to give just now, wherever it is asked for: that is not
               a verdict on the address, and the next call begins here again. */
            clarus_low32_next = want;
            return NULL;
        }
        bool hit = (uintptr_t)got == want;
        want = clarus_low32_below(want, hit ? CLARUS_LOW32_CHUNK : CLARUS_LOW32_STRIDE);
        if ((uintptr_t)got <= ((uintptr_t)1 << 32) - CLARUS_LOW32_CHUNK) {
            clarus_low32_next = want;
            return got;                     /* where it was asked for, or low all the same */
        }
        munmap(got, CLARUS_LOW32_CHUNK);
    }
    clarus_low32_next = want;
    return NULL;
}

/* Adds a chunk's slots to the free list, the lowest address on top. Called with the lock held. */
static void clarus_low32_grow(void)
{
    uint8_t *chunk = clarus_low32_map();
    if (chunk == NULL) return;
    clarus_low32_bytes += CLARUS_LOW32_CHUNK;
    for (size_t i = CLARUS_LOW32_PER; i-- > 0; ) {
        clarus_low32_link *slot = (clarus_low32_link *)(void *)(chunk + i * CLARUS_LOW32_SLOT);
        slot->next = clarus_low32_free;
        clarus_low32_free = slot;
        CLARUS_LOW32_POISON((uint8_t *)slot + sizeof *slot, CLARUS_LOW32_SLOT - sizeof *slot);
    }
}

void *clarus_low32_get(void)
{
    clarus_mutex_lock(&clarus_low32_lock);
    if (clarus_low32_free == NULL) clarus_low32_grow();
    clarus_low32_link *slot = clarus_low32_free;
    if (slot != NULL) clarus_low32_free = slot->next;
    clarus_mutex_unlock(&clarus_low32_lock);
    if (slot == NULL) return NULL;
    CLARUS_LOW32_UNPOISON(slot, CLARUS_LOW32_SLOT);
    return memset(slot, 0, CLARUS_LOW32_SLOT);
}

void clarus_low32_put(void *slot)
{
    if (slot == NULL) return;
    /* The slot is the pool's from here on. In a build with the address sanitiser this store is
       also the check that it was not the pool's already: a slot returned twice is poisoned, and
       the store is reported. */
    ((uint8_t *)slot)[CLARUS_LOW32_SLOT - 1] = 0;
    clarus_low32_link *link = slot;
    clarus_mutex_lock(&clarus_low32_lock);
    link->next = clarus_low32_free;
    clarus_low32_free = link;
    /* Poisoned before the lock is given up: after that the slot may be lent again at once. */
    CLARUS_LOW32_POISON((uint8_t *)slot + sizeof *link, CLARUS_LOW32_SLOT - sizeof *link);
    clarus_mutex_unlock(&clarus_low32_lock);
}

size_t clarus_low32_mapped(void)
{
    clarus_mutex_lock(&clarus_low32_lock);
    size_t bytes = clarus_low32_bytes;
    clarus_mutex_unlock(&clarus_low32_lock);
    return bytes;
}

#else

/* ---- a 32-bit build: every address fits ---------------------------------------------------- */

void  *clarus_low32_get(void)        { return calloc(1, CLARUS_LOW32_SLOT); }
void   clarus_low32_put(void *slot)  { free(slot); }
size_t clarus_low32_mapped(void)     { return 0; }

#endif

#else  /* _WIN32 */

/* ISO C forbids an empty translation unit. */
typedef int clarus_low32_c_is_not_for_windows;

#endif
