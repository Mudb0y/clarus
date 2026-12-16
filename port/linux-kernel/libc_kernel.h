/*
 * libc_kernel.h -- C's memory functions for the Linux kernel (port/linux-kernel/libc_kernel.c),
 * declared without the C library's headers, for that file, which is compiled against the kernel's.
 */
#ifndef CLARUS_LIBC_KERNEL_H
#define CLARUS_LIBC_KERNEL_H

#include <linux/types.h>

void *clarus_k_malloc(size_t n);
void *clarus_k_calloc(size_t n, size_t size);
void *clarus_k_realloc(void *p, size_t n);
void  clarus_k_free(void *p);

#endif /* CLARUS_LIBC_KERNEL_H */
