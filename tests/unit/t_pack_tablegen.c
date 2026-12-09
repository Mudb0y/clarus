/*
 * clarus_pk_table_find (pack/schema.h) against a naive search, on generated tables: keys of every
 * length from nought, over a small alphabet so that one key is often the beginning of another,
 * with high bytes among them, in tables of every size from none to a few hundred rows. For
 * every key of a table and for many strings that are not keys, the binary search must answer
 * what a walk over all the rows answers.
 *
 * t_pack_table.c holds the same function to a table written out by hand.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "pack/schema.h"
#include "test.h"

enum { ROWS_MAX = 300, KEY_MAX = 6, NCOL = 3 };

static uint32_t rng_state = 7u;

static uint32_t rng(void)
{
    rng_state = rng_state * 1664525u + 1013904223u;     /* unsigned: wraps by definition */
    return rng_state >> 8;
}

typedef struct key { uint8_t b[KEY_MAX]; size_t n; } key;

static void random_key(key *k)
{
    static const uint8_t alphabet[] = { 'a', 'b', 'c', 0x00, 0x7F, 0x80, 0xFF };

    k->n = rng() % (KEY_MAX + 1);
    for (size_t i = 0; i < k->n; i++)
        k->b[i] = alphabet[rng() % sizeof alphabet];
}

/* Bytewise, a shorter key before a longer one it begins: the order the header gives. */
static int key_cmp(const void *x, const void *y)
{
    const key *a = x, *b = y;
    size_t m = a->n < b->n ? a->n : b->n;
    int c = m > 0 ? memcmp(a->b, b->b, m) : 0;

    if (c != 0)
        return c;
    return a->n < b->n ? -1 : a->n > b->n;
}

static key keys[ROWS_MAX];
static union { uint64_t align; uint8_t b[sizeof(clarus_pk_table) + ROWS_MAX * NCOL * sizeof(clarus_pk_cell) + ROWS_MAX * (KEY_MAX + 4)]; } buf;

/* Lays out a table of nrow rows whose first fields are keys[0..nrow), sorted and distinct, and
   whose other fields say which row they are in. Returns the section's size. */
static size_t build(uint32_t nrow)
{
    clarus_pk_table t;
    clarus_pk_cell *cell = (clarus_pk_cell *)(void *)(buf.b + sizeof t);
    uint32_t off = 0;

    memset(buf.b, 0, sizeof buf.b);
    t.nrow = nrow;
    t.ncol = NCOL;
    t.cells = (uint32_t)sizeof t;
    t.pool = t.cells + nrow * NCOL * (uint32_t)sizeof *cell;
    for (uint32_t r = 0; r < nrow; r++) {
        cell[r * NCOL].off = off;
        cell[r * NCOL].len = (uint32_t)keys[r].n;
        memcpy(buf.b + t.pool + off, keys[r].b, keys[r].n);
        off += (uint32_t)keys[r].n;
        for (uint32_t c = 1; c < NCOL; c++) {
            cell[r * NCOL + c].off = off;
            cell[r * NCOL + c].len = 2;
            buf.b[t.pool + off] = (uint8_t)(r & 0xFF);
            buf.b[t.pool + off + 1] = (uint8_t)(r >> 8);
            off += 2;
        }
    }
    memcpy(buf.b, &t, sizeof t);
    return t.pool + off;
}

static int naive(uint32_t nrow, const key *k)
{
    for (uint32_t r = 0; r < nrow; r++)
        if (keys[r].n == k->n && (k->n == 0 || memcmp(keys[r].b, k->b, k->n) == 0))
            return (int)r;
    return -1;
}

int main(void)
{
    const clarus_pk_table *t = (const clarus_pk_table *)(const void *)buf.b;
    long probes = 0, hits = 0;

    for (int round = 0; round < 400; round++) {
        uint32_t want = round < 8 ? (uint32_t)round : rng() % (ROWS_MAX + 1), nrow = 0;
        size_t size;

        /* distinct keys, sorted */
        for (uint32_t i = 0; i < want; i++)
            random_key(&keys[i]);
        qsort(keys, want, sizeof keys[0], key_cmp);
        for (uint32_t i = 0; i < want; i++)
            if (nrow == 0 || key_cmp(&keys[nrow - 1], &keys[i]) != 0)
                keys[nrow++] = keys[i];
        size = build(nrow);

        /* every key is found at its own row, and the row holds what was put there */
        for (uint32_t r = 0; r < nrow; r++) {
            size_t len = 0;
            const uint8_t *p;
            int got = clarus_pk_table_find(t, size, keys[r].b, keys[r].n);

            if (got != (int)r)
                CHECK_EQ(got, (int)r);
            p = clarus_pk_table_cell(t, size, r, NCOL - 1, &len);
            if (p == NULL || len != 2 || p[0] != (uint8_t)(r & 0xFF) || p[1] != (uint8_t)(r >> 8))
                CHECK(p != NULL && len == 2 && p[0] == (uint8_t)(r & 0xFF) && p[1] == (uint8_t)(r >> 8));
            probes++;
            hits++;
        }
        /* any string at all is found exactly where a walk over the rows finds it */
        for (int i = 0; i < 400; i++) {
            key k;
            int want_row, got;

            random_key(&k);
            want_row = naive(nrow, &k);
            got = clarus_pk_table_find(t, size, k.b, k.n);
            if (got != want_row)
                CHECK_EQ(got, want_row);
            probes++;
            hits += got >= 0;
        }
        /* a section cut anywhere is a miss or the right answer, never a read outside it */
        for (int i = 0; i < 8 && nrow > 0; i++) {
            size_t cut = rng() % size;
            const key *k = &keys[rng() % nrow];
            int got = clarus_pk_table_find(t, cut, k->b, k->n);

            if (got != -1 && got != naive(nrow, k))
                CHECK(got == -1 || got == naive(nrow, k));
        }
    }
    /* Both kinds of probe happened, in number: a generator that made only misses, or only one
       table, would prove little. */
    CHECK(probes > 100000);
    CHECK(hits > 20000 && hits < probes);
    return clarus_test_end();
}
