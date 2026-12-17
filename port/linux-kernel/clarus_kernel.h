/*
 * clarus_kernel.h -- what the Linux kernel port offers a module beside include/clarus.h.
 *
 * A pool for where nothing may sleep. Clarus allocates as it speaks (the unit arena's later blocks, a
 * buffer that grows), through kvmalloc, which may sleep. A caller that must speak where it cannot
 * (a panic notifier: interrupts off, the other CPUs stopped) sets memory aside beforehand, and
 * switches it on around its calls: while it is on, every allocation comes from it, in order, and is
 * never given back (what is freed of it stays used); a block allocated before is freed as ever, but
 * a block that grows gets new memory from the pool. When the pool is spent, allocations fail as they
 * would for want of memory, and the engine reports CLARUS_ERR_OUT_OF_MEMORY. One pool at a time; it
 * is not for two threads at once.
 *
 * Unloading: clarus_kernel_release.
 */
#ifndef CLARUS_KERNEL_H
#define CLARUS_KERNEL_H

#include <linux/types.h>

void clarus_kernel_pool_begin(void *memory, size_t bytes);
void clarus_kernel_pool_end(void);

/* Lets go of what Clarus keeps for as long as it is loaded: the languages' unpacked data (megabytes
   each), which a program's end would free and a module's unloading does not. A module calls it as
   it goes, and as its init fails, once its every engine is freed; nothing of Clarus may be called
   after it but to make a new engine, which opens the data again. */
void clarus_kernel_release(void);

#endif /* CLARUS_KERNEL_H */
