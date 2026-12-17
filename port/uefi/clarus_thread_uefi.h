/*
 * clarus_thread_uefi.h -- the UEFI half of base/thread.h: the three types and the static mutex
 * initialiser, for firmware, which has no threads of its own. Found through the include path that
 * build.zig gives a UEFI build.
 *
 * A boot-services driver or application runs the engine on whatever the firmware calls it on, or on
 * application processors it starts itself through the MP Services protocol, which may call no boot
 * service; nothing the firmware provides can wait for a lock on such a processor. So the mutex is a
 * spin lock over an atomic flag, correct on any number of processors and needing nothing from the
 * firmware. It is held only briefly (opening a language's pack, a dictionary edit), and an embedder
 * that switches between its own cooperative tasks must not switch while a task holds it.
 *
 * Only the ECI layer starts threads or waits on condition variables, and a UEFI build has no ECI
 * layer: port/uefi/thread_uefi.c refuses both.
 *
 * The embedder supplies, beside the C library, clarus_port_scratch_slot (src/base/scratch.h): the
 * slot of the calling task or processor, since firmware has no thread-local storage.
 */
#ifndef CLARUS_THREAD_UEFI_H
#define CLARUS_THREAD_UEFI_H

#include <stdatomic.h>
#include <stdbool.h>

typedef struct clarus_mutex  { atomic_flag held; } clarus_mutex;
typedef struct clarus_cond   { int unused; } clarus_cond;
typedef struct clarus_thread { bool started; } clarus_thread;
#define CLARUS_MUTEX_INIT(name) { ATOMIC_FLAG_INIT }

#endif /* CLARUS_THREAD_UEFI_H */
