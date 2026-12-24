/*
 * port/linux-kernel/include/stdio.h -- <stdio.h> for the Linux kernel: snprintf and vsnprintf, the
 * kernel's (linux/sprintf.h), which format as the C library's do for everything Clarus formats (no
 * floating point). The kernel has no files: a kernel build has no dictionary files
 * (port/linux-kernel/dict_file_kernel.c), and the language modules' trace output is not compiled in.
 */
#ifndef CLARUS_K_STDIO_H
#define CLARUS_K_STDIO_H

#include <linux/types.h>
#include <linux/version.h>
#include <stdarg.h>                     /* some linux/sprintf.h versions expect va_list */
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 4, 0)
#include <linux/sprintf.h>              /* split out of linux/kernel.h in 6.4 */
#else
#include <linux/kernel.h>
#endif

#endif /* CLARUS_K_STDIO_H */
