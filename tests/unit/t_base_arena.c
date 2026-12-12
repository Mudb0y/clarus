/*
 * base/arena.h: the bump allocator: one arena per engine, reset when the stretch has been spoken;
 * a hard cap returns CLARUS_E_LIMIT beyond it. CONFIG=asan adds what no check here can see: that
 * nothing is leaked by a reset or a destroy, and that no block is touched outside its bounds.
 */
#include "base/arena.h"
#include "test.h"

static bool all_zero(const uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; i++) if (p[i] != 0) return false;
    return true;
}

static bool aligned(const void *p, size_t align)
{
    return ((uintptr_t)p & (align - 1)) == 0;
}

int main(void)
{
    clarus_arena *a = NULL;
    int rc = clarus_arena_create(&a, 4096, 1u << 20);
    SKIP_IF_NOSYS(rc, "base/arena.c");
    CHECK_EQ(rc, CLARUS_E_OK);
    CHECK(a != NULL);
    if (a == NULL) return clarus_test_end();
    CHECK_EQ(clarus_arena_used(a), 0);
    CHECK(!clarus_arena_capped(a));

    /* Every alignment a request may have; memory comes zero-filled and stays what was written. */
    uint8_t *prev = NULL;
    size_t total = 0;
    for (size_t align = 1; align <= 16; align *= 2) {
        for (size_t n = 1; n <= 41; n += 8) {
            uint8_t *p = clarus_arena_alloc(a, n, align);
            CHECK(p != NULL);
            if (p == NULL) return clarus_test_end();
            CHECK(aligned(p, align));
            CHECK(all_zero(p, n));
            for (size_t i = 0; i < n; i++) p[i] = (uint8_t)(0xA0 + align);
            if (prev != NULL) CHECK(p != prev);
            prev = p;
            total += n;
            CHECK_EQ(clarus_arena_used(a), total);
        }
    }

    /* Allocations do not overlap: a pattern written to each survives all the later ones. */
    enum { N = 200 };
    uint8_t *ptr[N];
    for (int i = 0; i < N; i++) {
        size_t n = (size_t)(1 + (i * 37) % 300);
        ptr[i] = clarus_arena_alloc(a, n, (size_t)1 << (i % 5));
        CHECK(ptr[i] != NULL);
        if (ptr[i] == NULL) return clarus_test_end();
        for (size_t k = 0; k < n; k++) ptr[i][k] = (uint8_t)i;
    }
    for (int i = 0; i < N; i++) {
        size_t n = (size_t)(1 + (i * 37) % 300);
        bool intact = true;
        for (size_t k = 0; k < n; k++) if (ptr[i][k] != (uint8_t)i) intact = false;
        CHECK(intact);
    }
    CHECK(clarus_arena_used(a) > 4096);        /* so the arena went past its first block and grew */

    /* A reset forgets everything, and what is handed out afterwards is zero-filled again although
       the first block is reused and was written all over. */
    clarus_arena_reset(a);
    CHECK_EQ(clarus_arena_used(a), 0);
    uint8_t *again = clarus_arena_alloc(a, 4096, 16);
    CHECK(again != NULL);
    if (again != NULL) CHECK(all_zero(again, 4096));
    CHECK_EQ(clarus_arena_used(a), 4096);

    /* A request for no bytes succeeds, hands out nothing, and is aligned. */
    void *none = clarus_arena_alloc(a, 0, 16);
    CHECK(none != NULL);
    CHECK(aligned(none, 16));
    CHECK_EQ(clarus_arena_used(a), 4096);

    /* An alignment that is not a power of two up to 16 is refused, and not as the cap. */
    CHECK(clarus_arena_alloc(a, 8, 0) == NULL);
    CHECK(clarus_arena_alloc(a, 8, 3) == NULL);
    CHECK(clarus_arena_alloc(a, 8, 32) == NULL);
    CHECK(!clarus_arena_capped(a));
    CHECK_EQ(clarus_arena_used(a), 4096);
    clarus_arena_destroy(a);

    /* The hard cap. An arena whose first block is its cap holds exactly that much. */
    rc = clarus_arena_create(&a, 1024, 1024);
    CHECK_EQ(rc, CLARUS_E_OK);
    if (a == NULL) return clarus_test_end();
    CHECK(clarus_arena_alloc(a, 1000, 1) != NULL);
    CHECK(clarus_arena_alloc(a, 24, 1) != NULL);
    CHECK(!clarus_arena_capped(a));
    CHECK(clarus_arena_alloc(a, 1, 1) == NULL);
    CHECK(clarus_arena_capped(a));
    CHECK_EQ(clarus_arena_used(a), 1024);
    /* A failure leaves the arena usable, and a reset gives the room back. */
    clarus_arena_reset(a);
    CHECK(clarus_arena_alloc(a, 1024, 16) != NULL);
    CHECK(clarus_arena_alloc(a, 1, 1) == NULL);
    CHECK(clarus_arena_capped(a));
    /* A bad alignment after a capped failure is the later failure, and it was not the cap. */
    CHECK(clarus_arena_alloc(a, 1, 5) == NULL);
    CHECK(!clarus_arena_capped(a));
    clarus_arena_destroy(a);

    /* The cap counts what the arena holds: a second block may be had, a third may not, and a
       reset gives the second back, so that the same may be had again. */
    rc = clarus_arena_create(&a, 1000, 3000);
    CHECK_EQ(rc, CLARUS_E_OK);
    if (a == NULL) return clarus_test_end();
    for (int round = 0; round < 3; round++) {
        CHECK(clarus_arena_alloc(a, 1000, 1) != NULL);     /* the first block, whole           */
        CHECK(clarus_arena_alloc(a, 2000, 1) != NULL);     /* a second block: the cap is met   */
        CHECK(clarus_arena_alloc(a, 1, 1) == NULL);
        CHECK(clarus_arena_capped(a));
        CHECK_EQ(clarus_arena_used(a), 3000);
        clarus_arena_reset(a);
        CHECK_EQ(clarus_arena_used(a), 0);
    }
    /* A request larger than everything the cap allows fails as the cap, whatever its size. */
    CHECK(clarus_arena_alloc(a, 3001, 1) == NULL);
    CHECK(clarus_arena_capped(a));
    CHECK(clarus_arena_alloc(a, SIZE_MAX, 1) == NULL);
    CHECK(clarus_arena_capped(a));
    CHECK(clarus_arena_alloc(a, SIZE_MAX - 8, 16) == NULL);
    CHECK(clarus_arena_capped(a));
    CHECK_EQ(clarus_arena_used(a), 0);
    clarus_arena_destroy(a);

    /* An arena with no first block holds nothing until it is asked, and still obeys its cap. */
    rc = clarus_arena_create(&a, 0, 100);
    CHECK_EQ(rc, CLARUS_E_OK);
    if (a == NULL) return clarus_test_end();
    CHECK(clarus_arena_alloc(a, 0, 1) != NULL);
    uint8_t *small = clarus_arena_alloc(a, 60, 8);
    CHECK(small != NULL);
    if (small != NULL) CHECK(all_zero(small, 60));
    CHECK(clarus_arena_alloc(a, 40, 1) != NULL);
    CHECK(clarus_arena_alloc(a, 1, 1) == NULL);
    CHECK(clarus_arena_capped(a));
    clarus_arena_reset(a);
    CHECK(clarus_arena_alloc(a, 100, 1) != NULL);
    clarus_arena_destroy(a);

    /* Arguments. A refused create leaves NULL where the arena would have been. */
    clarus_arena *other = NULL;
    CHECK_EQ(clarus_arena_create(&other, 16, 16), CLARUS_E_OK);
    a = other;
    CHECK_EQ(clarus_arena_create(&a, 2, 1), CLARUS_E_ARG);
    CHECK(a == NULL);
    clarus_arena_destroy(other);
    CHECK_EQ(clarus_arena_create(NULL, 1, 2), CLARUS_E_ARG);
    clarus_arena_destroy(NULL);
    clarus_arena_reset(NULL);
    CHECK_EQ(clarus_arena_used(NULL), 0);
    CHECK(!clarus_arena_capped(NULL));
    CHECK(clarus_arena_alloc(NULL, 1, 1) == NULL);

    /* Many units, one arena: use, reset, use again. Memory does not grow from unit to unit (the
       cap would stop it here if it did). */
    rc = clarus_arena_create(&a, 8192, 64 * 1024);
    CHECK_EQ(rc, CLARUS_E_OK);
    if (a == NULL) return clarus_test_end();
    int failed = 0;
    for (int unit = 0; unit < 2000; unit++) {
        for (int i = 0; i < 20; i++)
            if (clarus_arena_alloc(a, (size_t)(100 + (unit + i) % 1900), 8) == NULL) failed++;
        clarus_arena_reset(a);
    }
    CHECK_EQ(failed, 0);
    clarus_arena_destroy(a);

    return clarus_test_end();
}
