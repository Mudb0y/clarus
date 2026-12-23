/*
 * A "table/<name>" section's lookup (pack/schema.h, clarus_pk_table_find and clarus_pk_table_cell): the
 * one reader every language's code and the SSML reader's ipa callback share. The table is built
 * here by hand, in the layout the header gives, so the test needs no compiler of data files.
 */
#include <stdint.h>
#include <string.h>

#include "pack/schema.h"
#include "test.h"

/* A table of two columns: keys sorted bytewise, a shorter key before a longer one it begins. */
static const char *const rows[][2] = {
    { "",     "empty" },
    { "Dr",   "doctor" },
    { "Qv",   "quevin" },
    { "Qvs",  "quevns" },
    { "a",    "one" },
    { "ab",   "two" },
    { "b",    "three" },
    { "\xE9", "e acute" }       /* a high byte sorts after ASCII: bytes are unsigned */
};
enum { NROW = (int)(sizeof rows / sizeof rows[0]), NCOL = 2 };

static union { uint64_t align; uint8_t b[512]; } buf;
static size_t size;

static void build(void)
{
    clarus_pk_table t = { NROW, NCOL, (uint32_t)sizeof t, 0 };
    clarus_pk_cell cell[NROW * NCOL];
    uint32_t off = 0;

    t.pool = t.cells + (uint32_t)sizeof cell;
    for (int r = 0; r < NROW; r++)
        for (int c = 0; c < NCOL; c++) {
            uint32_t len = (uint32_t)strlen(rows[r][c]);
            cell[r * NCOL + c].off = off;
            cell[r * NCOL + c].len = len;
            memcpy(buf.b + t.pool + off, rows[r][c], len);
            off += len;
        }
    memcpy(buf.b, &t, sizeof t);
    memcpy(buf.b + t.cells, cell, sizeof cell);
    size = t.pool + off;
}

static void put16(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8u);
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8u);
    p[2] = (uint8_t)(v >> 16u);
    p[3] = (uint8_t)(v >> 24u);
}

static void test_v2(void)
{
    /* Build a v2 table with 20 rows across 2 blocks (block_shift = 4 => 16 rows/block) and 4 cols:
         col 0: BLOCKED keys ("k00".."k19", with empty key at row 0 and high byte 0xE9 at row 19)
         col 1: FIXED 2-byte values
         col 2: DICT 1-bit values (2 unique strings: "no", "yes")
         col 3: DICT 0-bit constant value (1 unique string: "const") */
    enum { R = 20, C = 4 };
    static const char *const keys[R] = {
        "", "a", "ab", "abc", "k04", "k05", "k06", "k07", "k08", "k09",
        "k10", "k11", "k12", "k13", "k14", "k15", "k16", "k17", "k18", "\xE9"
    };
    static union { uint64_t align; uint8_t b[1024]; } v2;
    clarus_pk_table *t = (clarus_pk_table *)(void *)v2.b;
    uint8_t *cd = v2.b + sizeof *t;
    size_t at = sizeof *t + C * sizeof(clarus_pk_col), sz;
    uint32_t c0_idx, c0_data, c0_len, c1_data, c2_idx, c2_off, c2_pool, c3_off, c3_pool;

    memset(v2.b, 0, sizeof v2.b);
    t->nrow = R;
    t->ncol = C;
    t->cells = CLARUS_PK_TABLE_V2;
    t->pool = (uint32_t)sizeof *t;

    /* col 0: BLOCKED (2 blocks of 16) */
    c0_idx = (uint32_t)at;
    at += 2 * 4;
    c0_data = (uint32_t)at;
    c0_len = 0;
    for (int r = 0; r < R; r++) {
        size_t kl = strlen(keys[r]);
        if ((r & 15) == 0)
            put32(v2.b + c0_idx + (size_t)(r >> 4) * 4u, c0_len);
        v2.b[c0_data + c0_len++] = (uint8_t)kl;
        if (kl > 0)
            memcpy(v2.b + c0_data + c0_len, keys[r], kl);
        c0_len += (uint32_t)kl;
    }
    at += c0_len;
    cd[0] = CLARUS_PK_COL_BLOCKED; cd[1] = 4; put16(cd + 2, 0);
    put32(cd + 4, c0_idx); put32(cd + 8, c0_data); put32(cd + 12, c0_len);

    /* col 1: FIXED 2 bytes */
    c1_data = (uint32_t)at;
    for (int r = 0; r < R; r++) {
        v2.b[at++] = (uint8_t)('0' + r / 10);
        v2.b[at++] = (uint8_t)('0' + r % 10);
    }
    cd += 16;
    cd[0] = CLARUS_PK_COL_FIXED; cd[1] = 0; put16(cd + 2, 2);
    put32(cd + 4, 0); put32(cd + 8, c1_data); put32(cd + 12, 0);

    /* col 2: DICT 1-bit ("no", "yes") */
    c2_idx = (uint32_t)at;
    for (int r = 0; r < R; r++)
        if (r & 1)
            v2.b[c2_idx + r / 8] |= (uint8_t)(1u << (r % 8));
    at += (R + 7) / 8;
    c2_off = (uint32_t)at;
    put32(v2.b + c2_off, 0); put32(v2.b + c2_off + 4, 2); put32(v2.b + c2_off + 8, 5);
    at += 3 * 4;
    c2_pool = (uint32_t)at;
    memcpy(v2.b + c2_pool, "noyes", 5);
    at += 5;
    cd += 16;
    cd[0] = CLARUS_PK_COL_DICT; cd[1] = 1; put16(cd + 2, 2);
    put32(cd + 4, c2_idx); put32(cd + 8, c2_off); put32(cd + 12, c2_pool);

    /* col 3: DICT 0-bit constant ("const") */
    c3_off = (uint32_t)at;
    put32(v2.b + c3_off, 0); put32(v2.b + c3_off + 4, 5);
    at += 2 * 4;
    c3_pool = (uint32_t)at;
    memcpy(v2.b + c3_pool, "const", 5);
    at += 5;
    cd += 16;
    cd[0] = CLARUS_PK_COL_DICT; cd[1] = 0; put16(cd + 2, 1);
    put32(cd + 4, 0); put32(cd + 8, c3_off); put32(cd + 12, c3_pool);
    sz = at;

    for (int r = 0; r < R; r++) {
        size_t len = 0;
        const uint8_t *p;
        CHECK_EQ(clarus_pk_table_find(t, sz, keys[r], strlen(keys[r])), r);
        p = clarus_pk_table_cell(t, sz, (uint32_t)r, 0, &len);
        CHECK(p != NULL && len == strlen(keys[r]) && memcmp(p, keys[r], len) == 0);
        p = clarus_pk_table_cell(t, sz, (uint32_t)r, 1, &len);
        CHECK(p != NULL && len == 2 && p[0] == '0' + r / 10 && p[1] == '0' + r % 10);
        p = clarus_pk_table_cell(t, sz, (uint32_t)r, 2, &len);
        CHECK(p != NULL && len == (size_t)((r & 1) ? 3 : 2) && memcmp(p, (r & 1) ? "yes" : "no", len) == 0);
        p = clarus_pk_table_cell(t, sz, (uint32_t)r, 3, &len);
        CHECK(p != NULL && len == 5 && memcmp(p, "const", 5) == 0);
    }
    CHECK_EQ(clarus_pk_table_find(t, sz, "k15a", 4), -1);
    CHECK_EQ(clarus_pk_table_find(t, sz, "k16a", 4), -1);
    CHECK_EQ(clarus_pk_table_find(t, sz, "z", 1), -1);
    CHECK_EQ(clarus_pk_table_find(t, sz, "\xFF", 1), -1);

    /* Truncating anywhere never faults and yields miss or valid row. */
    for (size_t cut = 0; cut < sz; cut++) {
        int got = clarus_pk_table_find(t, cut, "k17", 3);
        CHECK(got == -1 || got == 17);
        (void)clarus_pk_table_cell(t, cut, 17, 2, NULL);
    }
}

static void test_front(void)
{
    /* a, aa, a一, a丁, cats, catsup, z. Consecutive Chinese letters
       share a high byte, but their whole code points differ. */
    static const uint8_t words[] = {
        1, 0, 'a', 0x12, 0, 'a', 0x12, 0x4e, 0, 0x12, 0x4e, 1,
        4, 0, 'c', 0, 'a', 0, 't', 0, 's', 255, 4, 6, 0, 'u', 0, 'p', 1, 0, 'z'
    };
    static const char *const keys[] = { "a", "aa", "a一", "a丁", "cats", "catsup", "z" };
    union { uint32_t align; uint8_t b[40 + sizeof words]; } data = { .b = { 0 } };
    const clarus_pk_table *t = (const clarus_pk_table *)(const void *)data.b;
    size_t sz = sizeof data.b;
    put32(data.b, CLARUS_COUNT(keys));
    put32(data.b + 4, 1);
    put32(data.b + 8, CLARUS_PK_TABLE_V2);
    put32(data.b + 12, 16);
    data.b[16] = CLARUS_PK_COL_FRONT;
    data.b[17] = 2;
    put32(data.b + 20, 32);
    put32(data.b + 24, 40);
    put32(data.b + 28, sizeof words);
    put32(data.b + 36, 12);
    memcpy(data.b + 40, words, sizeof words);
    bool prefix;
    for (unsigned r = 0; r < CLARUS_COUNT(keys); r++) {
        CHECK_EQ(clarus_pk_table_prefix(t, sz, keys[r], strlen(keys[r]), &prefix), (int)r);
        CHECK(prefix);
        CHECK(clarus_pk_table_cell(t, sz, r, 0, NULL) == NULL);
    }
    CHECK_EQ(clarus_pk_table_prefix(t, sz, "cat", 3, &prefix), -1);
    CHECK(prefix);
    CHECK_EQ(clarus_pk_table_prefix(t, sz, "catsu", 5, &prefix), -1);
    CHECK(prefix);
    CHECK_EQ(clarus_pk_table_prefix(t, sz, "catsux", 6, &prefix), -1);
    CHECK(!prefix);
    CHECK_EQ(clarus_pk_table_prefix(t, sz, "b", 1, &prefix), -1);
    CHECK(!prefix);
    CHECK_EQ(clarus_pk_table_find(t, sz, "\xff", 1), -1);
    for (size_t cut = 0; cut < sz; cut++)
        CHECK_EQ(clarus_pk_table_find(t, cut, "z", 1), -1);
    data.b[43] = 0x23;         /* prefix longer than the previous spelling */
    CHECK_EQ(clarus_pk_table_find(t, sz, "aa", 2), -1);
    put32(data.b + 36, sizeof words);
    CHECK_EQ(clarus_pk_table_find(t, sz, "z", 1), -1);
}

static void test_hex(void)
{
    /* Includes the top bit, an entire empty group, and a final gap. */
    union { uint32_t align; uint8_t b[50]; } table = { .b = { 0 } };
    const clarus_pk_table *t = (const clarus_pk_table *)(const void *)table.b;
    uint8_t *b = table.b;
    size_t sz = sizeof table.b;
    put32(b, 4);
    put32(b + 4, 1);
    put32(b + 8, CLARUS_PK_TABLE_V2);
    put32(b + 12, 16);
    b[16] = CLARUS_PK_COL_HEX;
    b[17] = 4;
    put16(b + 18, 3);
    put32(b + 20, 32);
    put32(b + 24, 38);
    put16(b + 34, 3);
    put16(b + 36, 3);
    put32(b + 38, 0x80000005u);
    put32(b + 46, 1u << 10);
    bool prefix;
    CHECK_EQ(clarus_pk_table_find(t, sz, "0000", 4), 0);
    CHECK_EQ(clarus_pk_table_find(t, sz, "0002", 4), 1);
    CHECK_EQ(clarus_pk_table_find(t, sz, "001F", 4), 2);
    CHECK_EQ(clarus_pk_table_prefix(t, sz, "004A", 4, &prefix), 3);
    CHECK(prefix);
    CHECK_EQ(clarus_pk_table_prefix(t, sz, "004", 3, &prefix), -1);
    CHECK(prefix);
    CHECK_EQ(clarus_pk_table_prefix(t, sz, NULL, 0, &prefix), -1);
    CHECK(prefix);
    static const char *const miss[] = { "0001", "002", "004a", "004A0", "005", "FFFF", "GGGG" };
    for (unsigned j = 0; j < CLARUS_COUNT(miss); j++) {
        CHECK_EQ(clarus_pk_table_prefix(t, sz, miss[j], strlen(miss[j]), &prefix), -1);
        CHECK(!prefix);
    }
    for (size_t cut = 0; cut < sz; cut++)
        CHECK_EQ(clarus_pk_table_find(t, cut, "004A", 4), -1);
    CHECK(clarus_pk_table_cell(t, sz, 0, 0, NULL) == NULL);
    put16(b + 36, 4);
    CHECK_EQ(clarus_pk_table_find(t, sz, "004A", 4), -1);
    b[17] = 255;
    CHECK_EQ(clarus_pk_table_find(t, sz, "0000", 4), -1);
}

static void test_paired(void)
{
    /* A score above 255 shares the second byte with the tag. */
    enum { SCORE = 50, POOL = SCORE + 4 * 258, TAG = POOL + 1, SIZE = TAG + 13 };
    union { uint32_t align; uint8_t b[SIZE]; } table = { .b = { 0 } };
    uint8_t *b = table.b;
    const clarus_pk_table *t = (const clarus_pk_table *)(const void *)b;
    put32(b, 1);
    put32(b + 4, 2);
    put32(b + 8, CLARUS_PK_TABLE_V2);
    put32(b + 12, 16);
    b[16] = b[32] = CLARUS_PK_COL_PAIRED;
    b[33] = CLARUS_PK_SCORE_BITS;
    put16(b + 18, 257);
    put16(b + 34, 2);
    put32(b + 20, 48);
    put32(b + 36, 48);
    put32(b + 24, SCORE);
    put32(b + 28, POOL);
    put32(b + 40, TAG);
    put32(b + 44, TAG + 12);
    put16(b + 48, 256 | (1u << CLARUS_PK_SCORE_BITS));
    put32(b + POOL - 4, 1);
    b[POOL] = '7';
    put32(b + TAG + 8, 1);
    b[TAG + 12] = 'v';
    size_t n;
    const uint8_t *p = clarus_pk_table_cell(t, SIZE, 0, 0, &n);
    CHECK(p && n == 1 && *p == '7');
    p = clarus_pk_table_cell(t, SIZE, 0, 1, &n);
    CHECK(p && n == 1 && *p == 'v');
    b[33] = 8;
    CHECK(clarus_pk_table_cell(t, SIZE, 0, 1, NULL) == NULL);
    b[48] = 1;
    CHECK(clarus_pk_table_cell(t, SIZE, 0, 0, NULL) == NULL);
}

int main(void)
{
    const clarus_pk_table *t = (const clarus_pk_table *)(const void *)buf.b;
    size_t len = 0;
    const uint8_t *p;

    build();

    /* Every key is found at its own row, and its second field is what was put there. */
    for (int r = 0; r < NROW; r++) {
        int got = clarus_pk_table_find(t, size, rows[r][0], strlen(rows[r][0]));
        CHECK_EQ(got, r);
        p = clarus_pk_table_cell(t, size, (uint32_t)r, 1, &len);
        CHECK(p != NULL && len == strlen(rows[r][1]) && memcmp(p, rows[r][1], len) == 0);
    }

    /* What is not a key is not found: a prefix of one, an extension of one, another case, a key
       before the first and one after the last. */
    CHECK_EQ(clarus_pk_table_find(t, size, "M", 1), -1);
    CHECK_EQ(clarus_pk_table_find(t, size, "Mrs.", 4), -1);
    CHECK_EQ(clarus_pk_table_find(t, size, "dr", 2), -1);
    CHECK_EQ(clarus_pk_table_find(t, size, "A", 1), -1);
    CHECK_EQ(clarus_pk_table_find(t, size, "\xFF", 1), -1);
    CHECK_EQ(clarus_pk_table_find(t, size, "abc", 3), -1);

    /* A cell that is not there. */
    CHECK(clarus_pk_table_cell(t, size, NROW, 0, &len) == NULL);
    CHECK(clarus_pk_table_cell(t, size, 0, NCOL, &len) == NULL);

    /* A section cut short is a miss, never a read outside it. */
    CHECK_EQ(clarus_pk_table_find(t, sizeof(clarus_pk_table) + 8, "Mr", 2), -1);
    CHECK_EQ(clarus_pk_table_find(t, 4, "Mr", 2), -1);
    CHECK_EQ(clarus_pk_table_find(NULL, size, "Mr", 2), -1);
    CHECK(clarus_pk_table_cell(t, sizeof(clarus_pk_table), 0, 0, &len) == NULL);
    {
        /* a cell that points beyond the section's end */
        clarus_pk_cell bad = { 0, 0x7FFFFFFFu };
        memcpy(buf.b + t->cells + 2 * sizeof bad, &bad, sizeof bad);   /* row 1, column 0 */
        CHECK_EQ(clarus_pk_table_find(t, size, "Dr", 2), -1);
        CHECK(clarus_pk_table_cell(t, size, 1, 0, &len) == NULL);
    }
    test_v2();
    test_front();
    test_hex();
    test_paired();
    return clarus_test_end();
}
