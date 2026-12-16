/*
 * release_kernel.c -- clarus_kernel_release (clarus_kernel.h): what Clarus keeps for as long as it is
 * loaded, let go of as a kernel module is unloaded.
 */
#include "clarus_kernel.h"
#include "engine/engine.h"

void clarus_kernel_release(void)
{
	clarus_core_release();
}
