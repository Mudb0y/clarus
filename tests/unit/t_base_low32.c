/*
 * base/low32.h: memory whose address fits in the callback's int parameter (three ECI message
 * kinds pass a pointer as int, which a 64-bit library must therefore keep below 4 GiB, while
 * supporting thousands of create/delete cycles without unbounded growth).
 */
#include "base/low32.h"
#include "base/thread.h"
#include "test.h"

#define FOUR_GIB ((uint64_t)1 << 32)

static bool is_low(const void *slot)
{
    return (uint64_t)(uintptr_t)slot + CLARUS_LOW32_SLOT <= FOUR_GIB;
}

static bool all_bytes(const uint8_t *p, uint8_t value)
{
    for (size_t i = 0; i < CLARUS_LOW32_SLOT; i++) if (p[i] != value) return false;
    return true;
}

/* Many threads borrowing and returning at once: nobody is lent a slot somebody else holds. */
enum { THREADS = 8, CYCLES = 2000 };

typedef struct borrower {
    uint8_t id;
    int     bad;        /* slots that were not low, not clean, or changed under this thread */
} borrower;

static void borrow(void *arg)
{
    borrower *b = arg;
    for (int i = 0; i < CYCLES; i++) {
        uint8_t *one = clarus_low32_get();
        uint8_t *two = clarus_low32_get();
        if (one == NULL || two == NULL || one == two || !is_low(one) || !is_low(two)
            || !all_bytes(one, 0) || !all_bytes(two, 0)) {
            b->bad++;
        } else {
            memset(one, b->id, CLARUS_LOW32_SLOT);
            memset(two, (uint8_t)~b->id, CLARUS_LOW32_SLOT);
            if (!all_bytes(one, b->id) || !all_bytes(two, (uint8_t)~b->id)) b->bad++;
        }
        clarus_low32_put(two);
        clarus_low32_put(one);
    }
}

int main(void)
{
    /* Nothing is mapped until somebody asks: loading the library costs no memory down there. */
    CHECK_EQ(clarus_low32_mapped(), 0);

    uint8_t *slot = clarus_low32_get();
#if defined(__APPLE__) && UINTPTR_MAX > 0xFFFFFFFFu
    /* A 64-bit Apple process has its bottom 4 GiB reserved (__PAGEZERO), and on arm64 the kernel
       will not run one linked otherwise: there is no memory down there, and the pool says so at
       once and every time, having mapped nothing. */
    CHECK(slot == NULL);
    for (int i = 0; i < 1000; i++) CHECK(clarus_low32_get() == NULL);
    CHECK_EQ(clarus_low32_mapped(), 0);
    return clarus_test_end();
#endif
    CHECK(slot != NULL);        /* the other platforms we build for do have memory below 4 GiB */
    if (slot == NULL) return clarus_test_end();

    /* The address fits in 32 bits, to the slot's last byte, and is recovered from the
       callback's int parameter by zero-extension. */
    CHECK(is_low(slot));
    CHECK((uint64_t)(uintptr_t)slot < FOUR_GIB);
    int param = clarus_low32_param(slot);
    CHECK((void *)(uintptr_t)(uint32_t)param == (void *)slot);
    CHECK_EQ((uintptr_t)slot % 8, 0);
    if (sizeof(void *) > 4) {
        CHECK(clarus_low32_mapped() >= CLARUS_LOW32_SLOT);
        /* Below 2 GiB the int is not negative, and a caller who sign-extends it is right too. */
        CHECK(param > 0);
        CHECK((void *)(intptr_t)param == (void *)slot);
    }

    /* A slot is lent zero-filled, whoever had it before and whatever they left in it. */
    CHECK(all_bytes(slot, 0));
    memset(slot, 0xEE, CLARUS_LOW32_SLOT);
    clarus_low32_put(slot);
    slot = clarus_low32_get();
    CHECK(slot != NULL && all_bytes(slot, 0));
    clarus_low32_put(slot);
    clarus_low32_put(NULL);

    /* Many at once: all low, all distinct, none overlapping another. */
    enum { MANY = 200 };
    static uint8_t *held[MANY];
    int missing = 0, high = 0, dirty = 0, overlapping = 0, damaged = 0;
    for (int i = 0; i < MANY; i++) {
        held[i] = clarus_low32_get();
        if (held[i] == NULL) { missing++; continue; }
        if (!is_low(held[i])) high++;
        if (!all_bytes(held[i], 0)) dirty++;
        memset(held[i], (uint8_t)(i + 1), CLARUS_LOW32_SLOT);
    }
    CHECK_EQ(missing, 0);
    CHECK_EQ(high, 0);
    CHECK_EQ(dirty, 0);
    if (missing != 0) return clarus_test_end();
    for (int i = 0; i < MANY; i++) {
        for (int k = i + 1; k < MANY; k++) {
            uintptr_t a = (uintptr_t)held[i], b = (uintptr_t)held[k];
            if ((a > b ? a - b : b - a) < CLARUS_LOW32_SLOT) overlapping++;
        }
        if (!all_bytes(held[i], (uint8_t)(i + 1))) damaged++;
    }
    CHECK_EQ(overlapping, 0);
    CHECK_EQ(damaged, 0);

    /* The pool holds what was asked of it and not much more, and where nothing is in its way it
       is one run of memory, not pieces scattered over the address space. */
    size_t peak = clarus_low32_mapped();
    if (sizeof(void *) > 4) {
        uintptr_t lowest = UINTPTR_MAX, highest = 0;
        for (int i = 0; i < MANY; i++) {
            if ((uintptr_t)held[i] < lowest) lowest = (uintptr_t)held[i];
            if ((uintptr_t)held[i] > highest) highest = (uintptr_t)held[i];
        }
        CHECK(peak >= (size_t)MANY * CLARUS_LOW32_SLOT);
        CHECK(peak <= (size_t)2 * MANY * CLARUS_LOW32_SLOT);
        CHECK(highest + CLARUS_LOW32_SLOT - lowest <= peak);
    }
    for (int i = 0; i < MANY; i++) clarus_low32_put(held[i]);

    /* Slots are recycled: ten thousand instances made and deleted do not grow the pool, one at
       a time or a few at once. */
    int bad = 0;
    for (int i = 0; i < 10000; i++) {
        uint8_t *p = clarus_low32_get();
        if (p == NULL || !is_low(p) || !all_bytes(p, 0)) { bad++; continue; }
        p[0] = 1;
        p[CLARUS_LOW32_SLOT - 1] = 2;
        clarus_low32_put(p);
    }
    CHECK_EQ(bad, 0);
    CHECK_EQ(clarus_low32_mapped(), peak);
    for (int round = 0; round < 1000; round++) {
        uint8_t *p[10];
        for (int k = 0; k < 10; k++) {
            p[k] = clarus_low32_get();
            if (p[k] == NULL || !all_bytes(p[k], 0)) bad++; else memset(p[k], 0x55, CLARUS_LOW32_SLOT);
        }
        for (int k = 0; k < 10; k++) clarus_low32_put(p[(k * 7) % 10]);    /* in another order */
    }
    CHECK_EQ(bad, 0);
    CHECK_EQ(clarus_low32_mapped(), peak);
    /* As many as were ever out may be out again, and the pool is what it was. */
    for (int i = 0; i < MANY; i++) held[i] = clarus_low32_get();
    CHECK_EQ(clarus_low32_mapped(), peak);
    for (int i = 0; i < MANY; i++) clarus_low32_put(held[i]);

    /* From many threads at once. */
    clarus_thread th[THREADS];
    borrower who[THREADS];
    int started = 0;
    for (int i = 0; i < THREADS; i++) {
        who[i].id = (uint8_t)(i + 1);
        who[i].bad = 0;
        if (clarus_thread_start(&th[i], borrow, &who[i], 0) == CLARUS_E_OK) started++;
        else memset(&th[i], 0, sizeof th[i]);
    }
    CHECK_EQ(started, THREADS);
    for (int i = 0; i < THREADS; i++) {
        clarus_thread_join(&th[i]);
        bad += who[i].bad;
    }
    CHECK_EQ(bad, 0);
    CHECK_EQ(clarus_low32_mapped(), peak);     /* sixteen out at once is fewer than two hundred */

    return clarus_test_end();
}
