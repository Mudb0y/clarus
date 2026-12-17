/*
 * port/linux-kernel/include/stdint.h -- <stdint.h>: the kernel's exact-width types (linux/types.h
 * has intN_t, uintN_t, intptr_t and uintptr_t), and the limits and constant macros it lacks.
 * Every kernel architecture, 32-bit or 64-bit, has int64_t as long long (asm-generic/int-ll64.h),
 * so a 64-bit constant is written with LL; a pointer, intptr_t and size_t are as wide as a long
 * (vdso/limits.h and linux/limits.h give UINTPTR_MAX and SIZE_MAX from that), and ptrdiff_t as
 * wide as size_t.
 */
#ifndef CLARUS_K_STDINT_H
#define CLARUS_K_STDINT_H

#include <linux/types.h>
#include <linux/limits.h>

#ifndef INT8_MAX
#define INT8_MIN    (-128)
#define INT8_MAX    127
#define UINT8_MAX   255
#define INT16_MIN   (-32767 - 1)
#define INT16_MAX   32767
#define UINT16_MAX  65535
#define INT32_MIN   (-2147483647 - 1)
#define INT32_MAX   2147483647
#define UINT32_MAX  4294967295U
#define INT64_MIN   (-9223372036854775807LL - 1)
#define INT64_MAX   9223372036854775807LL
#define UINT64_MAX  18446744073709551615ULL
#endif
#ifndef INTPTR_MAX
#define INTPTR_MIN  LONG_MIN
#define INTPTR_MAX  LONG_MAX
#endif
#ifndef UINTPTR_MAX             /* vdso/limits.h has it in some kernels */
#define UINTPTR_MAX ULONG_MAX
#endif
#ifndef PTRDIFF_MAX
#define PTRDIFF_MAX ((ptrdiff_t)(SIZE_MAX >> 1))
#define PTRDIFF_MIN (-PTRDIFF_MAX - 1)
#endif
#ifndef INT32_C
#define INT8_C(v)   v
#define INT16_C(v)  v
#define INT32_C(v)  v
#define INT64_C(v)  v ## LL
#define UINT8_C(v)  v
#define UINT16_C(v) v
#define UINT32_C(v) v ## U
#define UINT64_C(v) v ## ULL
#endif

#endif /* CLARUS_K_STDINT_H */
