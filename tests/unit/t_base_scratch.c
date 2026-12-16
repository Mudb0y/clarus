/*
 * base/scratch.h: last in, first out; alignment; the full stack; nesting of current stacks; the
 * temporary stack of code with no engine around it, made by its first mark and freed by its release.
 */
#include <stdint.h>

#include "base/scratch.h"
#include "test.h"

int main(void)
{
    clarus_scratch *s = NULL, *t = NULL;

    CHECK_EQ(clarus_scratch_create(NULL, 64), CLARUS_E_ARG);
    CHECK_EQ(clarus_scratch_create(&s, 0), CLARUS_E_ARG);
    CHECK(s == NULL);
    CHECK_EQ(clarus_scratch_create(&s, 1024), 0);
    CHECK_EQ(clarus_scratch_create(&t, 256), 0);

    /* ---- last in, first out ---------------------------------------------------------------------- */
    CHECK(clarus_scratch_enter(s) == NULL);
    size_t m0 = clarus_scratch_mark();
    CHECK_EQ(m0, 0);
    unsigned char *a = clarus_scratch_alloc(3, 1);
    CHECK(a != NULL);
    uint32_t *b = CLARUS_SCRATCH_NEW(uint32_t, 4);
    CHECK(b != NULL && ((uintptr_t)b & 3) == 0);
    void *c = clarus_scratch_alloc(8, 16);
    CHECK(c != NULL && ((uintptr_t)c & 15) == 0);
    size_t m1 = clarus_scratch_mark();
    CHECK(clarus_scratch_alloc(2000, 1) == NULL);               /* more than is left            */
    CHECK(clarus_scratch_alloc(4, 3) == NULL);                  /* not a power of two           */
    CHECK(clarus_scratch_alloc(4, 32) == NULL);                 /* beyond 16                    */
    CHECK(clarus_scratch_alloc(0, 1) != NULL);                  /* nothing: not NULL            */
    clarus_scratch_release(m1);
    CHECK_EQ(clarus_scratch_mark(), m1);
    clarus_scratch_release(m0);
    CHECK(clarus_scratch_alloc(1024, 1) == a);                  /* the whole of it, given back  */
    CHECK(clarus_scratch_alloc(1, 1) == NULL);
    clarus_scratch_release(m0);
    CHECK_EQ(clarus_scratch_peak(s), 1024);

    /* ---- nesting --------------------------------------------------------------------------------- */
    CHECK(clarus_scratch_enter(t) == s);
    CHECK(clarus_scratch_alloc(300, 1) == NULL);                /* t's size, not s's            */
    void *in_t = clarus_scratch_alloc(200, 1);
    CHECK(in_t != NULL);
    clarus_scratch_release(0);
    clarus_scratch_leave(s);
    CHECK(clarus_scratch_alloc(1, 1) == a);                     /* s again, as it was            */
    clarus_scratch_release(0);
    clarus_scratch_leave(NULL);

    /* ---- no current stack: a temporary one ---------------------------------------------------- */
    CHECK(clarus_scratch_alloc(1, 1) == NULL);                  /* no mark taken: no stack       */
    size_t mt = clarus_scratch_mark();
    unsigned char *big = clarus_scratch_alloc(CLARUS_SCRATCH_BYTES / 2, 16);
    CHECK(big != NULL);
    size_t inner = clarus_scratch_mark();                       /* nested within the temporary   */
    CHECK(clarus_scratch_alloc(CLARUS_SCRATCH_BYTES / 4, 1) != NULL);
    clarus_scratch_release(inner);
    clarus_scratch_release(mt);                                 /* frees it                      */
    CHECK(clarus_scratch_alloc(1, 1) == NULL);
    clarus_scratch_release(mt);                                 /* twice: nothing to free        */

    clarus_scratch_destroy(t);
    clarus_scratch_destroy(s);
    clarus_scratch_destroy(NULL);
    return clarus_test_end();
}
