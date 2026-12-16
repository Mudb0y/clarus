/*
 * base/scratch.h -- the scratch stack: large temporaries off the machine stack.
 *
 * A function whose locals would make a large frame takes them from the scratch stack instead, so
 * that the engine runs within a small machine stack (a Linux kernel thread has 16 KiB in all). The
 * scratch stack is last in, first out, like the machine stack it stands in for:
 *
 *     size_t mark = clarus_scratch_mark();
 *     struct big *b = CLARUS_SCRATCH_NEW(struct big, 1);
 *     int rc = b != NULL ? work(..., b) : CLARUS_E_NOMEM;
 *     clarus_scratch_release(mark);
 *
 * Every allocation after a mark is given back by releasing that mark, and a function releases what
 * it marked before it returns. Nothing taken from the scratch stack outlives the call that took it.
 *
 * Whose stack. An engine owns one (engine/engine.c) and makes it the thread's current stack for the
 * length of each of its calls (clarus_scratch_enter / clarus_scratch_leave), so the engine's work
 * never allocates. Code that runs with no engine around it (the library's and the ECI layer's calls
 * on the caller's thread, the tools, the unit tests) finds no current stack: its first mark makes a
 * temporary one, and the release that gives back that first mark frees it again.
 *
 * Threads. The current stack is per thread: C11's _Thread_local, or a plain variable in a build
 * that defines CLARUS_SCRATCH_ONE_THREAD. UEFI and the Linux kernel have no thread-local storage, so
 * there the current stack lives in the slot clarus_port_scratch_slot gives: the Linux kernel port's
 * own (port/linux-kernel/scratch_kernel.c), and on UEFI the embedder's, beside the C library it
 * supplies.
 *
 * Layer 0.
 */
#ifndef CLARUS_SCRATCH_H
#define CLARUS_SCRATCH_H

#include "base/base.h"

typedef struct clarus_scratch clarus_scratch;

enum {
    /* The size of an engine's scratch stack and of a temporary one. The deepest use the corpus
       makes is measured by tests/unit/t_base_scratch.c, which holds it well below this. */
    CLARUS_SCRATCH_BYTES = 256 * 1024,
};

/* Makes a scratch stack of `bytes` bytes, in one block that is never grown. Returns 0 and the
   stack in *out, or CLARUS_E_NOMEM / CLARUS_E_ARG (out NULL, or bytes 0); *out is NULL after a
   failure. */
int  clarus_scratch_create(clarus_scratch **out, size_t bytes);

/* Frees the stack. NULL is allowed. It must not be the current stack of any thread. */
void clarus_scratch_destroy(clarus_scratch *s);

/* Makes s the calling thread's current stack and returns the one it replaces (NULL if none), to be
   given back to clarus_scratch_leave when the caller is done: calls nest, an engine's call inside
   another engine's included. s may be NULL, leaving the thread with no current stack. */
clarus_scratch *clarus_scratch_enter(clarus_scratch *s);
void clarus_scratch_leave(clarus_scratch *previous);

/* The current stack's position, to give back to clarus_scratch_release. With no current stack,
   makes a temporary one first; if that fails, the allocations until the matching release fail. */
size_t clarus_scratch_mark(void);

/* n bytes from the current stack, aligned to align (a power of two, at most 16). Not zero-filled.
   Returns NULL when the stack is full or there is none (a temporary one could not be made); the
   caller reports CLARUS_E_NOMEM. Valid until the release of a mark taken before it. */
void *clarus_scratch_alloc(size_t n, size_t align);

/* Gives back everything allocated since `mark` was taken, and frees a temporary stack when this
   is the release of its first mark. */
void clarus_scratch_release(size_t mark);

/* The most the stack has held at once since it was made. */
size_t clarus_scratch_peak(const clarus_scratch *s);

#if defined(__UEFI__) || defined(__KERNEL__)
/* Where the calling thread's current stack is kept, on a target without thread-local storage: a
   slot of its own for each thread of execution that may call into Clarus while another does (each
   task, and each processor outside any task, for a firmware program that runs code on several
   processors), all of them NULL at first. Supplied by port/linux-kernel in a kernel build, and by
   the embedder in a UEFI one. */
clarus_scratch **clarus_port_scratch_slot(void);
#endif

/* n objects of type T from the current stack, or NULL. */
#define CLARUS_SCRATCH_NEW(T, n) \
    ((T *)clarus_scratch_alloc(sizeof(T) * (size_t)(n), _Alignof(T) < 16 ? _Alignof(T) : 16))

#endif /* CLARUS_SCRATCH_H */
