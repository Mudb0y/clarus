/*
 * base/arena.c -- the unit's bump allocator and the growable byte buffer. Contract: base/arena.h.
 */
#include "base/arena.h"

#include <stdlib.h>
#include <string.h>

/* ---- the arena --------------------------------------------------------------------------------- */

#define CLARUS_ARENA_ALIGN  ((size_t)16)       /* the strictest alignment a request may have           */
#define CLARUS_ARENA_GROW   ((size_t)4096)     /* the first block of an arena made with first_block 0  */

/* One block from the system: this record, then room to put `mem` on a 16-byte boundary whatever
   malloc returned, then `size` bytes. */
typedef struct clarus_arena_block {
    struct clarus_arena_block *older;          /* the block taken before this one                      */
    uint8_t                *mem;            /* `size` bytes, aligned to CLARUS_ARENA_ALIGN             */
    size_t                  size;
    size_t                  pos;            /* bytes of mem handed out or skipped for alignment     */
} clarus_arena_block;

struct clarus_arena {
    clarus_arena_block *newest;                /* the block being filled; NULL while there is none     */
    clarus_arena_block *first;                 /* the block a reset keeps; NULL if first_block was 0   */
    size_t           cap;                   /* the hard cap on `held`                               */
    size_t           held;                  /* the sizes of all blocks together                     */
    size_t           used;                  /* bytes handed out since the last reset                */
    size_t           grow0;                 /* the size the growth schedule starts from             */
    size_t           grow;                  /* the size of the next block, the cap allowing         */
    bool             capped;                /* why the last failed allocation failed                */
};

/* What a request for no bytes points at: never read, never written, aligned for anything. */
static const _Alignas(16) uint8_t clarus_arena_nothing[16] = { 0 };

static clarus_arena_block *clarus_arena_block_new(size_t size)
{
    const size_t head = sizeof(clarus_arena_block) + (CLARUS_ARENA_ALIGN - 1);
    if (size > SIZE_MAX - head) return NULL;
    clarus_arena_block *b = malloc(head + size);
    if (b == NULL) return NULL;
    uintptr_t at = (uintptr_t)(b + 1);
    size_t skip = (size_t)((CLARUS_ARENA_ALIGN - (at & (CLARUS_ARENA_ALIGN - 1))) & (CLARUS_ARENA_ALIGN - 1));
    b->older = NULL;
    b->mem   = (uint8_t *)(b + 1) + skip;
    b->size  = size;
    b->pos   = 0;
    return b;
}

int clarus_arena_create(clarus_arena **out, size_t first_block, size_t hard_cap)
{
    if (out == NULL) return CLARUS_E_ARG;
    *out = NULL;
    if (hard_cap < first_block) return CLARUS_E_ARG;
    clarus_arena *a = malloc(sizeof *a);
    if (a == NULL) return CLARUS_E_NOMEM;
    a->newest = a->first = NULL;
    a->cap    = hard_cap;
    a->held   = 0;
    a->used   = 0;
    a->grow0  = first_block != 0 ? first_block : CLARUS_ARENA_GROW;
    a->grow   = a->grow0;
    a->capped = false;
    if (first_block != 0) {
        a->first = clarus_arena_block_new(first_block);
        if (a->first == NULL) { free(a); return CLARUS_E_NOMEM; }
        a->newest = a->first;
        a->held   = first_block;
    }
    *out = a;
    return CLARUS_E_OK;
}

/* Frees the blocks newer than `keep` (all of them if keep is NULL). */
static void clarus_arena_release(clarus_arena *a, clarus_arena_block *keep)
{
    while (a->newest != keep) {
        clarus_arena_block *b = a->newest;
        a->newest = b->older;
        a->held  -= b->size;
        free(b);
    }
}

void clarus_arena_destroy(clarus_arena *a)
{
    if (a == NULL) return;
    clarus_arena_release(a, NULL);
    free(a);
}

void clarus_arena_reset(clarus_arena *a)
{
    if (a == NULL) return;
    clarus_arena_release(a, a->first);         /* the first block is the oldest, so it is what is left */
    if (a->first != NULL) a->first->pos = 0;
    a->used = 0;
    a->grow = a->grow0;
}

void *clarus_arena_alloc(clarus_arena *a, size_t n, size_t align)
{
    if (a == NULL) return NULL;
    if (align == 0 || align > CLARUS_ARENA_ALIGN || (align & (align - 1)) != 0) {
        a->capped = false;
        return NULL;
    }
    if (n == 0) return (void *)(uintptr_t)clarus_arena_nothing;

    clarus_arena_block *b = a->newest;
    if (b != NULL) {
        /* pos <= size, and a block's size is far enough below SIZE_MAX for this not to wrap. */
        size_t at = (b->pos + (align - 1)) & ~(align - 1);
        if (at <= b->size && n <= b->size - at) {
            b->pos   = at + n;
            a->used += n;
            return memset(b->mem + at, 0, n);
        }
    }

    /* Another block: what the growth schedule says, at least the request, at most what the cap
       leaves. A block begins on the strictest boundary, so the request needs exactly n of it. */
    size_t room = a->cap - a->held;
    if (n > room) { a->capped = true; return NULL; }
    size_t size = a->grow > n ? a->grow : n;
    if (size > room) size = room;
    b = clarus_arena_block_new(size);
    if (b == NULL && size > n) {            /* the system may still have what is actually asked for */
        size = n;
        b = clarus_arena_block_new(size);
    }
    if (b == NULL) { a->capped = false; return NULL; }
    b->older  = a->newest;
    a->newest = b;
    a->held  += size;
    if (a->grow <= SIZE_MAX / 2) a->grow *= 2;
    b->pos   = n;
    a->used += n;
    return memset(b->mem, 0, n);
}

bool clarus_arena_capped(const clarus_arena *a)
{
    return a != NULL && a->capped;
}

size_t clarus_arena_used(const clarus_arena *a)
{
    return a != NULL ? a->used : 0;
}

/* ---- the byte buffer --------------------------------------------------------------------------- */

#define CLARUS_BUF_FIRST ((size_t)64)          /* the storage a buffer starts with */

int clarus_buf_reserve(clarus_buf *b, size_t extra)
{
    if (b == NULL) return CLARUS_E_ARG;
    /* Storage for the contents, `extra` more bytes, and the zero byte that follows them. */
    if (extra > SIZE_MAX - 1 - b->len) return CLARUS_E_NOMEM;
    size_t need = b->len + extra + 1;
    if (b->p != NULL && need <= b->cap) return CLARUS_E_OK;
    size_t cap = b->p != NULL && b->cap > CLARUS_BUF_FIRST ? b->cap : CLARUS_BUF_FIRST;
    while (cap < need) {
        if (cap > SIZE_MAX / 2) { cap = need; break; }
        cap *= 2;
    }
    uint8_t *p = realloc(b->p, cap);
    if (p == NULL) return CLARUS_E_NOMEM;      /* realloc left the old storage as it was */
    b->p   = p;
    b->cap = cap;
    p[b->len] = 0;
    return CLARUS_E_OK;
}

int clarus_buf_append(clarus_buf *b, const void *bytes, size_t n)
{
    if (b == NULL || (bytes == NULL && n != 0)) return CLARUS_E_ARG;
    if (n == 0) return CLARUS_E_OK;
    /* The bytes may lie in the buffer's own storage, which reserve may move: remember where.
       (Anywhere in the storage, the zero byte after the contents included.) */
    uintptr_t src = (uintptr_t)bytes, own = (uintptr_t)b->p;
    bool inside = b->p != NULL && src >= own && src - own < b->cap;
    size_t off = inside ? (size_t)(src - own) : 0;
    int rc = clarus_buf_reserve(b, n);
    if (rc != CLARUS_E_OK) return rc;
    memmove(b->p + b->len, inside ? b->p + off : (const uint8_t *)bytes, n);
    b->len += n;
    b->p[b->len] = 0;
    return CLARUS_E_OK;
}

int clarus_buf_putc(clarus_buf *b, int byte)
{
    uint8_t c = (uint8_t)byte;
    return clarus_buf_append(b, &c, 1);
}

void clarus_buf_clear(clarus_buf *b)
{
    if (b == NULL) return;
    b->len = 0;
    if (b->p != NULL) b->p[0] = 0;
}

void clarus_buf_free(clarus_buf *b)
{
    if (b == NULL) return;
    free(b->p);
    b->p   = NULL;
    b->len = 0;
    b->cap = 0;
}
