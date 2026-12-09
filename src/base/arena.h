/*
 * base/arena.h -- the unit-lifetime allocator, and a growable byte buffer.
 *
 * Memory in the core has three lifetimes and no others: process (compiled language data, const),
 * instance (malloc at creation or at an explicit caller action, freed at delete) and unit (one
 * arena per engine, reset when a stretch has been spoken). Nothing allocates per frame or sample.
 *
 * Layer 0.
 */
#ifndef CLARUS_ARENA_H
#define CLARUS_ARENA_H

#include "base/base.h"

/* A bump allocator. Not thread-safe: an arena belongs to one engine and so to one thread. */
typedef struct clarus_arena clarus_arena;

/* Makes an arena whose first block is first_block bytes and which never holds more than hard_cap
   bytes in all. Returns 0 and the arena in *out, or CLARUS_E_NOMEM / CLARUS_E_ARG (hard_cap < first_block,
   or out is NULL); *out is NULL after a failure.

   What the cap counts is the memory the arena holds for its allocations, not what it has handed
   out: when a request does not fit in what is left of the newest block the arena takes another
   block from the system, at least as large as the request and never so large that the blocks
   together pass hard_cap, and what was left of the older block is not used again before the next
   reset. An arena whose first block is as large as its cap therefore never takes a second one.
   first_block may be 0: the arena then holds nothing until the first allocation. */
int   clarus_arena_create(clarus_arena **out, size_t first_block, size_t hard_cap);

/* Frees every block and the arena itself. NULL is allowed. */
void  clarus_arena_destroy(clarus_arena *a);

/* n bytes aligned to align (a power of two, at most 16), zero-filled. Returns NULL when the request
   would pass the hard cap or the system has no memory; the caller reports CLARUS_E_LIMIT or
   CLARUS_E_NOMEM (clarus_arena_capped tells which). Pointers stay valid until the next reset.

   A request for no bytes succeeds: it returns a pointer that is not NULL, is aligned, and must
   not be read or written, so that "NULL means failure" holds for an array of no elements too.
   An align that is not a power of two between 1 and 16 is the caller's mistake and returns NULL
   with clarus_arena_capped false. */
void *clarus_arena_alloc(clarus_arena *a, size_t n, size_t align);

/* True if the last failed allocation failed because of the hard cap. (False before any failure;
   a successful allocation does not change it.) */
bool  clarus_arena_capped(const clarus_arena *a);

/* Forgets everything allocated; keeps the first block so that the next unit costs no malloc, and
   gives every later block back to the system. NULL is allowed. */
void  clarus_arena_reset(clarus_arena *a);

/* Bytes handed out since the last reset: the sum of the n of every successful clarus_arena_alloc,
   without what alignment skipped. */
size_t clarus_arena_used(const clarus_arena *a);

/*
 * A growable byte buffer with instance lifetime (malloc/realloc). Text inside the core is held as
 * (pointer, length); no function below engine.h relies on a terminating zero. clarus_buf keeps one
 * zero byte after its contents for the convenience of the ECI layer, which must hand out C strings.
 */
typedef struct clarus_buf {
    uint8_t *p;      /* contents; p[len] == 0 whenever p is not NULL */
    size_t   len;
    size_t   cap;    /* bytes of storage at p, the zero byte's place included: len < cap */
} clarus_buf;

#define CLARUS_BUF_INIT { NULL, 0, 0 }

/* The three that can fail return 0 or CLARUS_E_NOMEM (CLARUS_E_ARG for a NULL buffer, or for NULL
   bytes of a length that is not 0) and leave the contents unchanged when they fail. */

/* Room for extra more bytes. After a success p is not NULL, even for extra == 0: an empty buffer
   is then the empty C string. */
int  clarus_buf_reserve(clarus_buf *b, size_t extra);
/* Appends n bytes. They may be part of the buffer's own contents. Appending no bytes changes
   nothing and leaves p as it was, NULL included. */
int  clarus_buf_append(clarus_buf *b, const void *bytes, size_t n);
/* Appends the one byte (unsigned char)byte. */
int  clarus_buf_putc(clarus_buf *b, int byte);
void clarus_buf_clear(clarus_buf *b);                                 /* len = 0; keeps the storage */
void clarus_buf_free(clarus_buf *b);                                  /* frees the storage; b is CLARUS_BUF_INIT again */

#endif /* CLARUS_ARENA_H */
