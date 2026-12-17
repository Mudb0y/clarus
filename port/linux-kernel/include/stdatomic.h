/*
 * port/linux-kernel/include/stdatomic.h -- the part of C11 <stdatomic.h> Clarus uses, onto the
 * kernel's atomic_t and its ordered operations (Documentation/atomic_t.txt), which is what kernel
 * code uses for atomics: an atomic_int or atomic_uint is an atomic_t, and each operation is the
 * kernel's operation of the order asked for. The orders are constants at every use, so each
 * choice below is made at compile time.
 *
 *   load:     relaxed atomic_read, acquire atomic_read_acquire, seq_cst a fully ordered
 *             atomic_fetch_add(0) (the kernel has no sequentially consistent plain load)
 *   store:    relaxed atomic_set, release atomic_set_release, seq_cst a fully ordered atomic_xchg
 *   exchange, compare-exchange, fetch-add and fetch-sub: the fully ordered atomic_xchg,
 *             atomic_try_cmpxchg, atomic_fetch_add and atomic_fetch_sub (stronger than or as strong
 *             as any order asked for), the _relaxed one when relaxed is asked for.
 */
#ifndef CLARUS_K_STDATOMIC_H
#define CLARUS_K_STDATOMIC_H

#include <linux/atomic.h>

typedef enum memory_order {
    memory_order_relaxed, memory_order_consume, memory_order_acquire,
    memory_order_release, memory_order_acq_rel, memory_order_seq_cst
} memory_order;

typedef atomic_t atomic_int;
typedef atomic_t atomic_uint;

#define atomic_init(p, val) atomic_set(p, (int)(val))

#define atomic_load_explicit(p, mo)                                                          \
    ((mo) == memory_order_relaxed ? atomic_read(p) :                                         \
     (mo) == memory_order_seq_cst ? atomic_fetch_add(0, p) : atomic_read_acquire(p))
#define atomic_load(p) atomic_load_explicit(p, memory_order_seq_cst)

#define atomic_store_explicit(p, val, mo)                                                    \
    do {                                                                                     \
        if ((mo) == memory_order_relaxed)                                                    \
            atomic_set(p, (int)(val));                                                       \
        else if ((mo) == memory_order_seq_cst)                                               \
            (void)atomic_xchg(p, (int)(val));                                                \
        else                                                                                 \
            atomic_set_release(p, (int)(val));                                               \
    } while (0)
#define atomic_store(p, val) atomic_store_explicit(p, val, memory_order_seq_cst)

#define atomic_exchange_explicit(p, val, mo) \
    ((mo) == memory_order_relaxed ? atomic_xchg_relaxed(p, (int)(val)) : atomic_xchg(p, (int)(val)))
#define atomic_exchange(p, val) atomic_xchg(p, (int)(val))

#define atomic_fetch_add_explicit(p, val, mo) \
    ((mo) == memory_order_relaxed ? atomic_fetch_add_relaxed((int)(val), p) : atomic_fetch_add((int)(val), p))
#define atomic_fetch_sub_explicit(p, val, mo) \
    ((mo) == memory_order_relaxed ? atomic_fetch_sub_relaxed((int)(val), p) : atomic_fetch_sub((int)(val), p))

/* atomic_try_cmpxchg writes the value found to *expected when it fails, as C11's does */
#define atomic_compare_exchange_strong_explicit(p, expected, desired, s, f) \
    atomic_try_cmpxchg(p, expected, (int)(desired))

#endif /* CLARUS_K_STDATOMIC_H */
