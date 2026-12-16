/*
 * scratch_kernel.c -- base/scratch.h's slot for the current scratch stack in the Linux kernel, which
 * has no thread-local storage. Clarus is called from one kernel thread at a time (the module's;
 * clarus_engine_cancel, which may come from elsewhere, takes no scratch stack), and after a panic
 * from the panicking CPU alone, the others stopped: so one slot is enough. A module that calls into
 * Clarus from two threads at once must keep a slot for each and give this function's place to its
 * own.
 */
#include "base/scratch.h"

static clarus_scratch *slot;

clarus_scratch **clarus_port_scratch_slot(void) { return &slot; }
