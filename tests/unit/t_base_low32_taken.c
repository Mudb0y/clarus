/*
 * base/low32.h when the address space below 4 GiB is occupied. An address is requested with a
 * hint, and if the kernel returns memory above 4 GiB the pool releases it and keeps searching,
 * returning NULL when no space below 4 GiB remains.
 *
 * The pool is process-wide and caches its chunk, so each case runs in its own forked child: the
 * child consumes low address space first and then requests slots.
 */
#define _DEFAULT_SOURCE 1       /* MAP_ANONYMOUS, MAP_NORESERVE */

#include <stdlib.h>

#include "base/low32.h"
#include "test.h"

#if UINTPTR_MAX > 0xFFFFFFFFu && defined(__linux__)

#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#define TWO_GIB  ((uintptr_t)1 << 31)
#define FOUR_GIB ((uintptr_t)1 << 32)

/* Where the address sanitiser keeps its shadow on x86-64 a program cannot map: there the upper
   half of the first 4 GiB is not to be had, and the pool is right to answer NULL for it. */
#if (defined(CLARUS_SANITIZE_ADDRESS) || defined(__SANITIZE_ADDRESS__)) && defined(__x86_64__)
#  define UPPER_HALF_IS_THE_SANITISERS 1
#else
#  define UPPER_HALF_IS_THE_SANITISERS 0
#endif
#if defined(CLARUS_SANITIZE_ADDRESS) || defined(CLARUS_SANITIZE_THREAD) || \
    defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#  define SANITISED 1
#else
#  define SANITISED 0
#endif

/* Takes [lo, hi) out of play: reserved, never touched, costing no memory. False if something
   was there already. */
static bool take(uintptr_t lo, uintptr_t hi)
{
    void *p = mmap((void *)lo, hi - lo, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (p == MAP_FAILED) return false;
    if ((uintptr_t)p == lo) return true;
    munmap(p, hi - lo);
    return false;
}

static bool below(const void *slot, uintptr_t limit)
{
    return (uintptr_t)slot + CLARUS_LOW32_SLOT <= limit;
}

/* Borrows `n` slots and returns them; counts those that are missing and those that are high. */
static void borrow(int n, int *missing, int *high, uintptr_t *lowest, uintptr_t *highest)
{
    static uint8_t *held[256];
    *missing = *high = 0;
    *lowest = UINTPTR_MAX;
    *highest = 0;
    for (int i = 0; i < n && i < 256; i++) {
        held[i] = clarus_low32_get();
        if (held[i] == NULL) { (*missing)++; continue; }
        if (!below(held[i], FOUR_GIB)) (*high)++;
        if ((uintptr_t)held[i] < *lowest) *lowest = (uintptr_t)held[i];
        if ((uintptr_t)held[i] > *highest) *highest = (uintptr_t)held[i];
        memset(held[i], 0xA5, CLARUS_LOW32_SLOT);      /* it is memory, all of it */
    }
    for (int i = 0; i < n && i < 256; i++) clarus_low32_put(held[i]);
}

/* The place the pool would have liked is taken, and a good deal beneath it: it looks further
   down and still gives a slot below 2 GiB. */
static int case_first_place_taken(void)
{
    CHECK(take(TWO_GIB / 2, TWO_GIB - 0x10000));
    int missing, high;
    uintptr_t lowest, highest;
    borrow(120, &missing, &high, &lowest, &highest);
    CHECK_EQ(missing, 0);
    CHECK_EQ(high, 0);
    CHECK(highest + CLARUS_LOW32_SLOT <= TWO_GIB / 2);
    CHECK(clarus_low32_mapped() >= (size_t)120 * CLARUS_LOW32_SLOT);
    return clarus_test_end();
}

/* Everything below 2 GiB is taken: the pool goes to the upper half, which is still below 4 GiB.
   The callback's int is then negative, and zero-extended it is the address all the same. */
static int case_lower_half_taken(void)
{
    CHECK(take(0x100000, TWO_GIB - 0x10000));
    int missing, high;
    uintptr_t lowest, highest;
    borrow(120, &missing, &high, &lowest, &highest);
    CHECK_EQ(high, 0);
    if (UPPER_HALF_IS_THE_SANITISERS) {
        CHECK(missing == 0 || missing == 120);
    } else {
        CHECK_EQ(missing, 0);
    }
    if (missing == 0) {
        CHECK(lowest >= TWO_GIB);
        void *slot = clarus_low32_get();
        CHECK(slot != NULL);
        int param = clarus_low32_param(slot);
        CHECK(param < 0);
        CHECK((void *)(uintptr_t)(uint32_t)param == slot);
        clarus_low32_put(slot);
    } else {
        CHECK_EQ(clarus_low32_mapped(), 0);
    }
    return clarus_test_end();
}

/* The size of this process's address space, in bytes; -1 if the system will not say. */
static long long address_space(void)
{
    long long pages = -1;
    FILE *f = fopen("/proc/self/statm", "r");
    if (f == NULL) return -1;
    if (fscanf(f, "%lld", &pages) != 1) pages = -1;
    fclose(f);
    return pages < 0 ? -1 : pages * sysconf(_SC_PAGESIZE);
}

/* Nothing below 4 GiB is to be had: the answer is NULL, every time, nothing is mapped, and the
   memory that came back from the wrong place while the pool was looking has all been given back
   (kept, one search alone would hold some sixteen megabytes of it). */
static int case_nothing_to_be_had(void)
{
    CHECK(take(0x100000, TWO_GIB - 0x10000));
    bool upper = take(TWO_GIB, FOUR_GIB - 0x10000);
    CHECK(upper || UPPER_HALF_IS_THE_SANITISERS);
    long long before = address_space();
    int not_null = 0;
    for (int i = 0; i < 5; i++) {
        void *slot = clarus_low32_get();
        if (slot != NULL) not_null++;
        clarus_low32_put(slot);
    }
    long long after = address_space();
    CHECK_EQ(not_null, 0);
    CHECK_EQ(clarus_low32_mapped(), 0);
    CHECK(before > 0 && after > 0);
    CHECK(after - before < 4 * 1024 * 1024);
    return clarus_test_end();
}

/* The system has no memory to give at all just now. That is NULL too, but it is no verdict on
   the addresses: when there is memory again there are slots again. (Not in a sanitised build,
   whose own run-time must not be starved of memory.) */
static int case_no_memory_for_a_while(void)
{
    if (SANITISED) return clarus_test_end();
    struct rlimit was, none;
    CHECK_EQ(getrlimit(RLIMIT_AS, &was), 0);
    none = was;
    none.rlim_cur = 1;
    int lowered = setrlimit(RLIMIT_AS, &none);
    CHECK_EQ(lowered, 0);
    if (lowered != 0) return clarus_test_end();
    /* Is the limit in force? An emulator of another processor's programs takes it and does not
       apply it; there this case has no way to starve the pool, and shows nothing. */
    void *page = mmap(NULL, 65536, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (page != MAP_FAILED) {
        munmap(page, 65536);
        setrlimit(RLIMIT_AS, &was);
        return clarus_test_end();
    }
    void *starved = clarus_low32_get();
    void *again = clarus_low32_get();
    setrlimit(RLIMIT_AS, &was);
    CHECK(starved == NULL);
    CHECK(again == NULL);
    CHECK_EQ(clarus_low32_mapped(), 0);
    void *slot = clarus_low32_get();
    CHECK(slot != NULL);
    CHECK(slot != NULL && below(slot, TWO_GIB));
    clarus_low32_put(slot);
    return clarus_test_end();
}

/* Runs one case in a child process and returns its exit status, or -1. */
static int in_a_process_of_its_own(int (*the_case)(void))
{
    fflush(NULL);
    pid_t child = fork();
    if (child < 0) return -1;
    if (child == 0) {
        clarus_test_checks = clarus_test_failures = 0;        /* the child answers for its own */
        exit(the_case());
    }
    int status = 0;
    if (waitpid(child, &status, 0) != child) return -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

int main(void)
{
    CHECK_EQ(in_a_process_of_its_own(case_first_place_taken), 0);
    CHECK_EQ(in_a_process_of_its_own(case_lower_half_taken), 0);
    CHECK_EQ(in_a_process_of_its_own(case_nothing_to_be_had), 0);
    CHECK_EQ(in_a_process_of_its_own(case_no_memory_for_a_while), 0);
    return clarus_test_end();
}

#else

/* A 32-bit build has no pool to crowd: every address it has fits. A 64-bit Apple process has
   nothing below 4 GiB to crowd (__PAGEZERO; t_base_low32.c), and the pool answers NULL. */
int main(void)
{
    void *slot = clarus_low32_get();
#if defined(__APPLE__) && UINTPTR_MAX > 0xFFFFFFFFu
    CHECK(slot == NULL);
#else
    CHECK(slot != NULL);
#endif
    clarus_low32_put(slot);
    return clarus_test_end();
}

#endif
