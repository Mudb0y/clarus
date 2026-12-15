/*
 * base/arena.h: the growable byte buffer. Contents are (pointer, length) with one zero byte kept
 * after them, so that the ECI layer can hand the same bytes out as a C string.
 */
#include <stdlib.h>

#include "base/arena.h"
#include "test.h"

/* The invariant of the header: p[len] == 0 whenever p is not NULL, and len < cap. */
static bool sound(const clarus_buf *b)
{
    if (b->p == NULL) return b->len == 0 && b->cap == 0;
    return b->len < b->cap && b->p[b->len] == 0;
}

int main(void)
{
    clarus_buf b = CLARUS_BUF_INIT;
    CHECK(b.p == NULL && b.len == 0 && b.cap == 0);

    int rc = clarus_buf_append(&b, "hello", 5);
    SKIP_IF_NOSYS(rc, "base/arena.c");
    CHECK_EQ(rc, CLARUS_E_OK);
    CHECK_EQ(b.len, 5);
    CHECK(sound(&b));
    CHECK_STR((const char *)b.p, "hello");

    CHECK_EQ(clarus_buf_putc(&b, ','), CLARUS_E_OK);
    CHECK_EQ(clarus_buf_putc(&b, ' '), CLARUS_E_OK);
    CHECK_EQ(clarus_buf_append(&b, "world", 5), CLARUS_E_OK);
    CHECK_EQ(b.len, 12);
    CHECK(sound(&b));
    CHECK_STR((const char *)b.p, "hello, world");

    /* Appending nothing changes nothing, with or without a pointer to nothing. */
    CHECK_EQ(clarus_buf_append(&b, NULL, 0), CLARUS_E_OK);
    CHECK_EQ(clarus_buf_append(&b, "x", 0), CLARUS_E_OK);
    CHECK_EQ(b.len, 12);
    CHECK_STR((const char *)b.p, "hello, world");

    /* A byte is a byte: zero and 0xFF are contents like any other, and putc takes the low eight
       bits of what it is given. */
    clarus_buf_clear(&b);
    CHECK_EQ(b.len, 0);
    CHECK(b.p != NULL);                     /* the storage is kept */
    CHECK(sound(&b));
    CHECK_STR((const char *)b.p, "");
    CHECK_EQ(clarus_buf_putc(&b, 0), CLARUS_E_OK);
    CHECK_EQ(clarus_buf_putc(&b, 0xFF), CLARUS_E_OK);
    CHECK_EQ(clarus_buf_putc(&b, 0x141), CLARUS_E_OK);
    CHECK_EQ(clarus_buf_putc(&b, -1), CLARUS_E_OK);
    CHECK_EQ(b.len, 4);
    CHECK(sound(&b));
    CHECK_EQ(b.p[0], 0);
    CHECK_EQ(b.p[1], 0xFF);
    CHECK_EQ(b.p[2], 0x41);
    CHECK_EQ(b.p[3], 0xFF);

    /* Growth: a hundred thousand bytes one at a time and in runs, every one where it was put. */
    clarus_buf_clear(&b);
    int refused = 0, grew = 0;
    for (int i = 0; i < 50000 && refused == 0; i++) {
        size_t cap = b.cap;
        refused += clarus_buf_putc(&b, i * 7) != CLARUS_E_OK;
        grew += b.cap != cap;
    }
    CHECK(grew <= 12);                      /* storage grows by doubling: a byte is cheap on average */
    uint8_t run[97];
    for (int i = 0; i < 97; i++) run[i] = (uint8_t)(200 - i);
    for (int i = 0; i < 500 && refused == 0; i++) refused += clarus_buf_append(&b, run, sizeof run) != CLARUS_E_OK;
    CHECK_EQ(refused, 0);
    CHECK_EQ(b.len, 50000 + 500 * 97);
    CHECK(sound(&b));
    bool same = b.len == 50000 + 500 * 97;
    for (int i = 0; same && i < 50000; i++) if (b.p[i] != (uint8_t)(i * 7)) same = false;
    for (int i = 0; same && i < 500 * 97; i++) if (b.p[50000 + i] != (uint8_t)(200 - i % 97)) same = false;
    CHECK(same);

    /* Reserve makes room without changing the contents, and what it promised needs no more. */
    clarus_buf_clear(&b);
    CHECK_EQ(clarus_buf_append(&b, "abc", 3), CLARUS_E_OK);
    CHECK_EQ(clarus_buf_reserve(&b, 1000000), CLARUS_E_OK);
    CHECK_EQ(b.len, 3);
    CHECK(b.cap > 1000003);
    CHECK(sound(&b));
    CHECK_STR((const char *)b.p, "abc");
    const uint8_t *before = b.p;
    for (int i = 0; i < 1000000 && refused == 0; i++) refused += clarus_buf_putc(&b, 'z') != CLARUS_E_OK;
    CHECK_EQ(refused, 0);
    CHECK(b.p == before);                   /* the storage did not have to move */
    CHECK_EQ(b.len, 1000003);
    CHECK(sound(&b));

    /* More than a size can say cannot be had; the buffer is as it was. (Sizes the allocator
       itself would have to refuse are not tried: a sanitiser's allocator stops the program.) */
    CHECK_EQ(clarus_buf_reserve(&b, SIZE_MAX), CLARUS_E_NOMEM);
    CHECK_EQ(clarus_buf_reserve(&b, SIZE_MAX - b.len), CLARUS_E_NOMEM);
    CHECK_EQ(clarus_buf_append(&b, run, SIZE_MAX - 5), CLARUS_E_NOMEM);
    CHECK(b.p == before);
    CHECK_EQ(b.len, 1000003);
    CHECK(sound(&b));

    clarus_buf_free(&b);
    CHECK(b.p == NULL && b.len == 0 && b.cap == 0);
    clarus_buf_free(&b);                       /* twice is once */
    clarus_buf_clear(&b);                      /* and an empty buffer clears to an empty buffer */
    CHECK(b.p == NULL && b.len == 0 && b.cap == 0);

    /* Reserving nothing in a new buffer makes it the empty C string. */
    CHECK_EQ(clarus_buf_reserve(&b, 0), CLARUS_E_OK);
    CHECK(b.p != NULL);
    CHECK_EQ(b.len, 0);
    CHECK(sound(&b));
    clarus_buf_free(&b);

    /* A buffer may be appended to itself, in whole or in part, across the moves of its storage. */
    CHECK_EQ(clarus_buf_append(&b, "0123456789", 10), CLARUS_E_OK);
    for (int i = 0; i < 12 && refused == 0; i++) refused += clarus_buf_append(&b, b.p, b.len) != CLARUS_E_OK;
    CHECK_EQ(refused, 0);
    CHECK_EQ(b.len, 10 * 4096);
    CHECK(sound(&b));
    same = b.len == 10 * 4096;
    for (size_t i = 0; same && i < b.len; i++) if (b.p[i] != (uint8_t)('0' + i % 10)) same = false;
    CHECK(same);
    clarus_buf_clear(&b);
    CHECK_EQ(clarus_buf_append(&b, "abcdef", 6), CLARUS_E_OK);
    CHECK_EQ(clarus_buf_append(&b, b.p + 2, 3), CLARUS_E_OK);
    CHECK_STR((const char *)b.p, "abcdefcde");
    clarus_buf_free(&b);
    /* The zero byte the buffer keeps after its contents is the buffer's too: appended from where
       it stands, when the storage is full and has to move, it is still that byte. */
    CHECK_EQ(clarus_buf_reserve(&b, 0), CLARUS_E_OK);
    while (b.len + 1 < b.cap && refused == 0) refused += clarus_buf_putc(&b, 'q') != CLARUS_E_OK;
    CHECK_EQ(refused, 0);
    size_t full = b.len;
    CHECK_EQ(clarus_buf_append(&b, b.p + b.len, 1), CLARUS_E_OK);
    CHECK_EQ(b.len, full + 1);
    CHECK(b.cap > full + 1);                /* the storage grew, and so may have moved */
    CHECK_EQ(b.p[full], 0);
    CHECK_EQ(b.p[full - 1], 'q');
    CHECK(sound(&b));
    clarus_buf_free(&b);

    /* Arguments. */
    CHECK_EQ(clarus_buf_append(&b, NULL, 3), CLARUS_E_ARG);
    CHECK(b.p == NULL && b.len == 0);
    CHECK_EQ(clarus_buf_reserve(NULL, 1), CLARUS_E_ARG);
    CHECK_EQ(clarus_buf_append(NULL, "x", 1), CLARUS_E_ARG);
    CHECK_EQ(clarus_buf_putc(NULL, 'x'), CLARUS_E_ARG);
    clarus_buf_clear(NULL);
    clarus_buf_free(NULL);

    return clarus_test_end();
}
