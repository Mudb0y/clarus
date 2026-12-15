/*
 * tests/unit/test.h -- the whole of the unit-test harness.
 *
 * A test is one C file with a main(). It returns clarus_test_end(): 0 when every check held, 1 when
 * one did not, 77 when the test skipped itself. tests/run.zig prints PASS, SKIP or FAIL for each.
 *
 * A test may skip only when the module under test, or one beneath it, is still a stub and
 * answered CLARUS_E_NOSYS (SKIP_IF_NOSYS; tests/run.zig reads the last line printed). A skip of this
 * kind is a promise, not a pass: the module makes the test live by implementing it, and `zig build
 * test` shows how many promises are outstanding.
 */
#ifndef CLARUS_TEST_H
#define CLARUS_TEST_H

#include <stdio.h>
#include <string.h>

#include "base/base.h"

static int clarus_test_failures;
static int clarus_test_checks;

#define CHECK(cond) do { \
        clarus_test_checks++; \
        if (!(cond)) { \
            clarus_test_failures++; \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #cond); \
        } \
    } while (0)

#define CHECK_EQ(got, want) do { \
        long long clarus_g = (long long)(got), clarus_w = (long long)(want); \
        clarus_test_checks++; \
        if (clarus_g != clarus_w) { \
            clarus_test_failures++; \
            fprintf(stderr, "%s:%d: %s is %lld, expected %lld\n", __FILE__, __LINE__, #got, clarus_g, clarus_w); \
        } \
    } while (0)

#define CHECK_STR(got, want) do { \
        const char *clarus_g = (got), *clarus_w = (want); \
        clarus_test_checks++; \
        if (clarus_g == NULL || strcmp(clarus_g, clarus_w) != 0) { \
            clarus_test_failures++; \
            fprintf(stderr, "%s:%d: %s is \"%s\", expected \"%s\"\n", __FILE__, __LINE__, #got, \
                    clarus_g ? clarus_g : "(null)", clarus_w); \
        } \
    } while (0)

/* Leaves the test with status 77 if `rc` says the module is not implemented yet. A check that
   has already failed is still a failure: a test may hold what needs no module before it skips. */
#define SKIP_IF_NOSYS(rc, what) do { \
        if ((rc) == CLARUS_E_NOSYS) { \
            if (clarus_test_failures != 0) { \
                fprintf(stderr, "%d of %d checks failed before %s was needed\n", \
                        clarus_test_failures, clarus_test_checks, (what)); \
                return 1; \
            } \
            printf("%s is not implemented yet\n", (what)); \
            return 77; \
        } \
    } while (0)

static inline int clarus_test_end(void)
{
    if (clarus_test_failures != 0) {
        fprintf(stderr, "%d of %d checks failed\n", clarus_test_failures, clarus_test_checks);
        return 1;
    }
    printf("%d checks\n", clarus_test_checks);
    return 0;
}

#endif /* CLARUS_TEST_H */
