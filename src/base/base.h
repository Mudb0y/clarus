/*
 * base/base.h -- what every module may assume: fixed-width types, the error convention, and the
 * arithmetic helpers that sample-exact code is written with.
 *
 * Layer 0. Includes the C library only.
 */
#ifndef CLARUS_BASE_H
#define CLARUS_BASE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* All supported targets are little-endian with 32-bit int and 8-bit bytes; compiled data relies
   on it. (The byte-order macros are the compiler's own: gcc and clang both define them.) */
_Static_assert(sizeof(int) == 4, "int must be 32 bits");
_Static_assert((unsigned char)-1 == 255, "a byte must be 8 bits");
#if defined(__BYTE_ORDER__) && defined(__ORDER_LITTLE_ENDIAN__)
_Static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "the target must be little-endian");
#endif

/* A function the compiler keeps out of its callers, so that its frame is its own and not added
   to theirs: where one caller would otherwise take in several such helpers and its frame grow
   past what the kernel allows (src/base/scratch.h), on an architecture whose calling convention
   makes frames larger (64-bit PowerPC's, LoongArch's). */
#if defined(__KERNEL__)
#  define CLARUS_NOINLINE noinline              /* linux/compiler_attributes.h */
#elif defined(__GNUC__) || defined(__clang__)
#  define CLARUS_NOINLINE __attribute__((__noinline__))
#elif defined(_MSC_VER)
#  define CLARUS_NOINLINE __declspec(noinline)
#else
#  define CLARUS_NOINLINE
#endif

/* Whole milliseconds on a stretch's clock. */
typedef int32_t clarus_ms;

/*
 * Errors. A core function that can fail returns int: 0 (CLARUS_E_OK) or a positive count on success, a
 * negative clarus_err on failure. There is no errno, no global error state, no longjmp, no abort and
 * no assert that survives into a release build. The ECI layer maps these to the published return
 * values and to nothing else.
 */
typedef enum clarus_err {
    CLARUS_E_OK          = 0,
    CLARUS_E_NOMEM     = -1,   /* allocation failed                                              */
    CLARUS_E_ARG       = -2,   /* an argument outside the function's stated domain               */
    CLARUS_E_STATE     = -3,   /* a call made in a state the contract forbids                    */
    CLARUS_E_DATA      = -4,   /* compiled data malformed, or built against another schema       */
    CLARUS_E_LIMIT     = -5,   /* a step budget or a hard size cap was exceeded                  */
    CLARUS_E_CANCELLED = -6,   /* a cancel request was noticed; the work in hand was dropped     */
    CLARUS_E_INTERNAL  = -7,   /* an invariant failed; the analysis unit in hand is abandoned    */
    CLARUS_E_NOSYS     = -8,   /* operation or feature not implemented                           */
    CLARUS_E_IO        = -9    /* a file could not be read or written (dictionary files, tools)  */
} clarus_err;

/* The enumerator's name ("CLARUS_E_ARG"), for diagnostics in tools and tests. Never NULL. */
const char *clarus_err_name(int err);

#define CLARUS_COUNT(a) (sizeof(a) / sizeof((a)[0]))

/*
 * Arithmetic. Everything behind the seam, and every quantity that reaches a level file, is a whole
 * number. Where exactness depends on 32-bit wrap-around the code says so with these helpers; the
 * build does not rely on -fwrapv. Signed integer division truncates toward zero in C11 (6.5.5);
 * the named helpers below ensure the product is formed in 64 bits first and make the rounding
 * and overflow contracts visible at call sites.
 */
static inline int32_t clarus_add32w(int32_t a, int32_t b) { return (int32_t)((uint32_t)a + (uint32_t)b); }
static inline int32_t clarus_sub32w(int32_t a, int32_t b) { return (int32_t)((uint32_t)a - (uint32_t)b); }
static inline int32_t clarus_mul32w(int32_t a, int32_t b) { return (int32_t)((uint32_t)a * (uint32_t)b); }

/* The low sixteen bits of v, wrapped and not clipped: how a 32-bit sample becomes a 16-bit one. */
static inline int16_t clarus_wrap16(int32_t v) { return (int16_t)(uint16_t)(uint32_t)v; }

/*
 * Division of 64-bit integers: n / d and n % d, d != 0, truncating toward zero as C's operators do
 * (a remainder has the sign of n). Every division or remainder whose operands are 64 bits wide
 * is written with these, never with / or %. A 32-bit processor has no instruction for it, and the
 * compiler calls its runtime instead (__divdi3, __udivdi3, __moddi3, __umoddi3; on ARM
 * __aeabi_ldivmod and __aeabi_uldivmod), which the Linux kernel does not have. There they are the
 * kernel's own division (linux/math64.h: div64_u64, div64_u64_rem, div64_s64), which on a 64-bit
 * kernel is the operator itself, and on a 32-bit one divides by a divisor of 32 bits as div_u64
 * does; everywhere else they are C's operators.
 */
#if defined(__KERNEL__)
#  include <linux/math64.h>
static inline uint64_t clarus_udiv64(uint64_t n, uint64_t d) { return div64_u64(n, d); }
static inline uint64_t clarus_umod64(uint64_t n, uint64_t d)
{
    uint64_t r;

    div64_u64_rem(n, d, &r);
    return r;
}
static inline int64_t clarus_sdiv64(int64_t n, int64_t d) { return div64_s64(n, d); }
/* math64.h has no signed 64-bit remainder: it is what the quotient leaves, as C defines it. */
static inline int64_t clarus_smod64(int64_t n, int64_t d) { return n - div64_s64(n, d) * d; }
#else
static inline uint64_t clarus_udiv64(uint64_t n, uint64_t d) { return n / d; }
static inline uint64_t clarus_umod64(uint64_t n, uint64_t d) { return n % d; }
static inline int64_t  clarus_sdiv64(int64_t n, int64_t d)   { return n / d; }
static inline int64_t  clarus_smod64(int64_t n, int64_t d)   { return n % d; }
#endif

/* trunc(a * b / c) with the product formed first in 64 bits; c must not be 0. Truncates toward
   zero, so a negative quotient rounds up (integer track-interpolation rule). */
static inline int32_t clarus_muldiv_trunc(int32_t a, int32_t b, int32_t c)
{
    return (int32_t)clarus_sdiv64((int64_t)a * (int64_t)b, c);
}

/* floor(x * pct / 100) for x >= 0 and pct >= 0: integer percentage speed scaling. */
static inline int32_t clarus_scale_pct(int32_t x, int32_t pct)
{
    return (int32_t)clarus_sdiv64((int64_t)x * (int64_t)pct, 100);
}

/* Avoid a CPU-specific popcount instruction or a runtime helper in
   freestanding builds. */
static inline unsigned clarus_count_ones(uint32_t x)
{
    x -= (x >> 1) & 0x55555555u;
    x = (x & 0x33333333u) + ((x >> 2) & 0x33333333u);
    x = (x + (x >> 4)) & 0x0f0f0f0fu;
    return (x * 0x01010101u) >> 24;
}

/* ASCII-only character tests; the core never calls a locale-dependent function. */
static inline bool clarus_is_digit(int c) { return c >= '0' && c <= '9'; }
static inline bool clarus_is_upper(int c) { return c >= 'A' && c <= 'Z'; }
static inline bool clarus_is_lower(int c) { return c >= 'a' && c <= 'z'; }
static inline bool clarus_is_alpha(int c) { return clarus_is_upper(c) || clarus_is_lower(c); }

#endif /* CLARUS_BASE_H */
