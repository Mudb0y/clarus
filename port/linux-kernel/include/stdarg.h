/* port/linux-kernel/include/stdarg.h -- <stdarg.h>: the kernel's va_list and va_* macros. */
#ifndef CLARUS_K_STDARG_H
#define CLARUS_K_STDARG_H

#include <linux/version.h>
#if LINUX_VERSION_CODE >= KERNEL_VERSION(5, 15, 0)
#include <linux/stdarg.h>
#else
#include_next <stdarg.h>		/* the compiler's, which kernels before 5.15 use */
#endif

#endif /* CLARUS_K_STDARG_H */
