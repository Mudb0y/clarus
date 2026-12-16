/*
 * clarus_thread_kernel.h -- the Linux kernel half of base/thread.h: the three types and the static
 * mutex initialiser. Found through the include path the kernel build gives (Kbuild.clarus).
 *
 * The mutex is the kernel's struct mutex. A lock is held to open a language's pack, which
 * decompresses it and allocates (sleeping is allowed, and a spin lock would hold off the scheduler
 * for the better part of a second), and to edit a dictionary set: process context, the module's
 * kernel thread. Code that may run where nothing can sleep (after a panic) must not need either: the
 * packs it uses are opened beforehand, and their later opens take no lock (src/pack/pack.c).
 *
 * Only the ECI layer starts threads or waits on condition variables, and a kernel build has no ECI
 * layer: port/linux-kernel/thread_kernel.c refuses both.
 */
#ifndef CLARUS_THREAD_KERNEL_H
#define CLARUS_THREAD_KERNEL_H

#include <linux/mutex.h>
#include <linux/types.h>

typedef struct clarus_mutex  { struct mutex m; } clarus_mutex;
typedef struct clarus_cond   { int unused; } clarus_cond;
typedef struct clarus_thread { bool started; } clarus_thread;
#define CLARUS_MUTEX_INIT(name) { __MUTEX_INITIALIZER(name.m) }

#endif /* CLARUS_THREAD_KERNEL_H */
