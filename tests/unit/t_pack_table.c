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
    return clarus_test_end();
}
