/*
 * port/linux-kernel/include/string.h -- <string.h> for the Linux kernel: the kernel's own string
 * and memory functions, which have the C library's names and meanings. Kbuild compiles with
 * -nostdinc, and this directory stands in for the C library's headers (port/linux-kernel/README).
 */
#ifndef CLARUS_K_STRING_H
#define CLARUS_K_STRING_H

/* linux/string.h's strscpy_pad (Clarus's strncpy, under __KERNEL__) checks its array with
   __must_be_array, whose BUILD_BUG_ON_ZERO linux/string.h does not itself include in every kernel
   (6.12 without FORTIFY_SOURCE, for one): include what that use needs. */
#include <linux/build_bug.h>
#include <linux/string.h>


#endif /* CLARUS_K_STRING_H */
