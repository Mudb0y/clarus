/*
 * base/low32.h -- memory whose address fits in 32 bits.
 *
 * The published callback takes an int as its third argument, and for three message kinds that int
 * is an address: the 24-byte phoneme record, and the name of a string or audio index mark.
 * On a 64-bit build those bytes therefore have to live below 4 GiB.
 *
 * One of the two pieces of mutable process-wide state in the library (the other is the published
 * defaults table). It is statically initialised and needs no constructor; the pool's own lock is
 * taken only by the three functions below.
 *
 * Layer 0.
 */
#ifndef CLARUS_LOW32_H
#define CLARUS_LOW32_H

#include "base/base.h"

/* Bytes in one slot: room for the phoneme record and for a mark name as long as an analysis unit
   can make it (names longer than a slot are cut, never overrun). */
#define CLARUS_LOW32_SLOT 1280

/*
 * Lends one slot of CLARUS_LOW32_SLOT zero-filled bytes whose address, converted to uintptr_t, is
 * below 2^32. Returns NULL if the platform will not give the process memory there; the caller then
 * does not send the three message kinds and everything else works. On a 64-bit Apple process that
 * is always so (__PAGEZERO covers the first 4 GiB), and the answer comes at once.
 *
 * The first call maps the pool's first page (address hints checked on return on ELF targets,
 * explicit addresses on Windows; on a 32-bit build, plain malloc). Slots are recycled, so making
 * and deleting thousands of instances does not grow the pool. Thread-safe.
 *
 * On ELF targets the pool looks for room below 2 GiB first and above it only when there is none:
 * callers recover the address by zero-extending the int, and below 2 GiB a
 * caller who sign-extends it gets the same address. A slot is aligned for any type of object.
 */
void *clarus_low32_get(void);

/* Returns a slot. NULL is allowed. Thread-safe. A slot is returned once, by whoever was lent it,
   and not touched afterwards: the pool keeps its own notes in a slot that is not lent. (A build
   with the address sanitiser reports a slot read or written after its return, and a slot
   returned twice, as a use of poisoned memory.) */
void  clarus_low32_put(void *slot);

/* Bytes of address space the pool has mapped so far. The pool grows only when every slot it
   holds is lent, and it never gives memory back, so this is its high-water mark: it does not
   change over any number of get and put while no more slots are out at once than before. 0 on a
   32-bit build, which has no pool. For tests and diagnostics. Thread-safe. */
size_t clarus_low32_mapped(void);

/* The value to pass as the callback's int: the slot address as a 32-bit quantity. */
static inline int clarus_low32_param(const void *slot_ptr)
{
    return (int)(uint32_t)(uintptr_t)slot_ptr;
}

#endif /* CLARUS_LOW32_H */
