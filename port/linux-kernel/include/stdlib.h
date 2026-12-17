/*
 * port/linux-kernel/include/stdlib.h -- <stdlib.h> for the Linux kernel: the memory functions are
 * port/linux-kernel/libc_kernel.c's, which are the kernel's kvmalloc family with GFP_KERNEL (a large
 * block, a language's unpacked data, may come from vmalloc), or, while a caller that cannot sleep has
 * switched one on, a pool it set aside beforehand (clarus_kernel.h). The C library's names are macros
 * onto clarus_k_* functions, so that a kernel with Clarus built in has no global symbol named malloc.
 *
 * getenv and strtol have no kernel equivalent; the language modules' debugging switches that call
 * them are not compiled into a kernel build.
 */
#ifndef CLARUS_K_STDLIB_H
#define CLARUS_K_STDLIB_H

#include <linux/types.h>

#include "libc_kernel.h"

#define malloc(n)       clarus_k_malloc(n)
#define calloc(n, size) clarus_k_calloc(n, size)
#define realloc(p, n)   clarus_k_realloc(p, n)
#define free(p)         clarus_k_free(p)

#endif /* CLARUS_K_STDLIB_H */
