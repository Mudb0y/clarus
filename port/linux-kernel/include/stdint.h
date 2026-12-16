/*
 * port/linux-kernel/include/stdint.h -- <stdint.h>: the kernel's exact-width types (linux/types.h
 * has intN_t, uintN_t, intptr_t and uintptr_t), and the limits and constant macros it lacks.
 * Clarus's kernel port is for 64-bit kernels (LP64), which the limits below assume.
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
#define INT64_MIN   (-9223372036854775807L - 1)
#define INT64_MAX   9223372036854775807L
#define UINT64_MAX  18446744073709551615UL
#endif
#ifndef INTPTR_MAX
#define INTPTR_MIN  INT64_MIN
#define INTPTR_MAX  INT64_MAX
#endif
#ifndef UINTPTR_MAX             /* vdso/limits.h has it in some kernels */
#define UINTPTR_MAX UINT64_MAX
#endif
#ifndef PTRDIFF_MAX
#define PTRDIFF_MIN INT64_MIN
#define PTRDIFF_MAX INT64_MAX
#endif
#ifndef INT32_C
#define INT8_C(v)   v
#define INT16_C(v)  v
#define INT32_C(v)  v
#define INT64_C(v)  v ## L
#define UINT8_C(v)  v
#define UINT16_C(v) v
#define UINT32_C(v) v ## U
#define UINT64_C(v) v ## UL
#endif

#endif /* CLARUS_K_STDINT_H */
