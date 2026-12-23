/*
 * tools/datac/dc_kana.h -- assign dictionary readings to characters
 * at build time. The runtime sees only exact fragments and their order.
 */
#ifndef CLARUS_DC_KANA_H
#define CLARUS_DC_KANA_H

#include <stdlib.h>
#include <string.h>
#include "datac_int.h"
#include "pack/filter.h"

typedef struct kana_option {
    const uint8_t *text;
    uint32_t count;
    unsigned len, cost;
} kana_option;

typedef struct kana_row {
    kana_option *option;
    unsigned n;
} kana_row;

typedef struct kana_book {
    kana_row rows[65536];
} kana_book;

static void kana_free(kana_book *book)
{
    if (book) {
        for (unsigned i = 0; i < 65536; i++)
            free(book->rows[i].option);
        free(book);
    }
}

static unsigned kana_find(const kana_row *r, const uint8_t *text, unsigned n)
{
    for (unsigned j = 0; j < r->n; j++)
        if (r->option[j].len == n && !memcmp(r->option[j].text, text, n))
            return j;
    return r->n;
}

static void kana_record(kana_row *r, const uint8_t *text, unsigned n)
{
    unsigned j = kana_find(r, text, n);
    if (j == r->n) {
        r->n++;
        r->option = dc_grow(r->option, (size_t)r->n * sizeof *r->option);
        r->option[j] = (kana_option){ text, 0, n, 0 };
    }
    r->option[j].count++;
}

static int kana_order(const void *pa, const void *pb)
{
    const kana_option *a = pa, *b = pb;
    if (a->count != b->count)
        return a->count > b->count ? -1 : 1;
    if (a->len != b->len)
        return a->len < b->len ? -1 : 1;
    return memcmp(a->text, b->text, a->len);
}

/* Approximate a binary digit in quarter steps to give frequent
   readings a lower alignment cost. Only the relative order matters. */
static unsigned kana_log(uint64_t n)
{
    static const unsigned quarter[] = { 0, 0, 4, 6, 8, 9, 10, 11 };
    unsigned bits = 0;
    while (n >= 8) {
        n >>= 1;
        bits += 4;
    }
    return bits + quarter[n];
}

static void kana_order_book(kana_book *book)
{
    for (unsigned i = 0; i < 65536; i++) {
        kana_row *r = book->rows + i;
        if (!r->n)
            continue;
        qsort(r->option, r->n, sizeof *r->option, kana_order);
        uint64_t total = 2;
        for (unsigned j = 0; j < r->n; j++)
            total += r->option[j].count;
        for (unsigned j = 0; j < r->n; j++)
            r->option[j].cost = kana_log(total) - kana_log(r->option[j].count);
    }
}

/* A single kanji between matching written kana has an unambiguous
   remainder. For example, 食べる and タベル supply 食 -> タ. */
static void kana_seed(kana_book *book, const uint16_t *word, unsigned len,
                      const uint8_t *reading, unsigned n)
{
    if (n < len)
        return;
    unsigned left = 0, right = len;
    while (left < len && clarus_field_kana(word[left]) == reading[left])
        left++;
    while (right > left && clarus_field_kana(word[right - 1]) == reading[n - 1 - (len - right)])
        right--;
    if (right == left + 1 && !clarus_field_kana(word[left]))
        kana_record(book->rows + word[left], reading + left, n - len + 1);
}

/* Kana normally read themselves. In particular, written ウ can
   realize the long-vowel mark ー. Prefer to keep small kana,
   moraic ン and ー with their preceding sound inside a compound. */
static unsigned kana_score(const kana_row *r, unsigned kana, const uint8_t *p, unsigned n)
{
    if (kana) {
        if (n == 1)
            return p[0] == kana ? 0 : p[0] == 124 ? 4 : 13;
        return n ? 32 : 18;
    }
    static const unsigned unknown[] = { 60, 35, 34, 41, 50, 59 };
    unsigned j = kana_find(r, p, n);
    unsigned cost = j < r->n ? r->option[j].cost : unknown[n];
    if (n) {
        unsigned c = *p;
        if (c == 124 || c == 67 || c == 99 || c == 103 || c == 101 || c == 115 ||
            (c >= 33 && c <= 41 && (c & 1)))
            cost += 20;
    }
    return cost;
}

/* Find the cheapest contiguous partition of this reading into the
   written characters. A literal remains available for any entry. */
static bool kana_partition(const kana_book *book, const uint16_t *word, unsigned len,
                           const uint8_t *reading, unsigned n, uint8_t *ends)
{
    enum { UNREACHED = 10000 };
    uint8_t back[SORTED_MAX][32];
    unsigned cost[32];
    ends[0] = 0;
    if (len == 1) {
        ends[1] = (uint8_t)n;
        return true;
    }
    if (!len || n > 5 * len)
        return false;
    cost[0] = 0;
    for (unsigned j = 1; j <= n; j++)
        cost[j] = UNREACHED;
    for (unsigned i = 0; i < len; i++) {
        const kana_row *r = &book->rows[word[i]];
        unsigned kana = clarus_field_kana(word[i]), limit = kana ? 2 : 5;
        /* Descend so all predecessor costs still belong to the last row. */
        for (unsigned end = n + 1; end-- > 0;) {
            unsigned best = UNREACHED;
            for (unsigned start = end > limit ? end - limit : 0; start <= end; start++) {
                if (cost[start] >= best)
                    continue;
                unsigned score = cost[start] + kana_score(r, kana, reading + start, end - start);
                if (score < best) {
                    best = score;
                    back[i][end] = (uint8_t)start;
                }
            }
            cost[end] = best;
        }
    }
    if (cost[n] == UNREACHED)
        return false;
    for (unsigned i = len; i; i--) {
        ends[i] = (uint8_t)n;
        n = back[i - 1][n];
    }
    return n == 0;
}

#endif
