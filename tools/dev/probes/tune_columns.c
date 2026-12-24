/*
 * Reproduce the fixed rank coefficients using a native static build.
 * See docs/LAYOUTS.md. This probe can suggest values for a future
 * encoding. Existing streams always need their original constants.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "clarus.h"

static void observe_rank(unsigned pattern, unsigned group, int shared,
                         int recent, int parent, int balance, unsigned value);

/* Observe exactly the counts used to decode this build's packs. */
#define CLARUS_OBSERVE_RANK observe_rank
#include "pack/tree.c"

typedef struct sample {
    int16_t term[4];
    uint8_t bit;
} sample;

typedef struct bucket {
    size_t size, capacity;
    sample *data;
} bucket;

static bucket ranks[8][8];
static guard_history tables;
static uint32_t cost[SCALE];

static void observe_rank(unsigned pattern, unsigned group, int shared,
                         int recent, int parent, int balance, unsigned value)
{
    bucket *b = &ranks[pattern][group];
    if (b->size == b->capacity) {
        size_t n = b->capacity ? 2 * b->capacity : 256;
        if (n <= b->capacity || n > SIZE_MAX / sizeof(sample))
            exit(EXIT_FAILURE);
        sample *data = realloc(b->data, n * sizeof(sample));
        if (!data) {
            perror("recording answer ranks");
            exit(EXIT_FAILURE);
        }
        b->capacity = n;
        b->data = data;
    }
    b->data[b->size++] = (sample) {
        { (int16_t)shared, (int16_t)recent, (int16_t)parent, (int16_t)balance },
        (uint8_t)value
    };
}

/* Sum the code lengths in 2^-20 bits. Use the same frequency
   rounding as rANS, including the minimum frequency of one. */
static uint64_t length(const bucket *b, const int w[5])
{
    uint64_t sum = 0;
    for (size_t i = 0; i < b->size; i++) {
        const sample *s = &b->data[i];
        int score = w[4] * UNIT;
        for (unsigned j = 0; j < 4; j++)
            score += w[j] * s->term[j];
        unsigned split = from_odds(tables.split, score);
        sum += cost[s->bit ? SCALE - split : split];
    }
    return sum;
}

/* Coordinate descent from equal weights. Change one coefficient
   at a time and keep only strict improvements, trying decreases first. */
static void fit(const bucket *b, int w[5])
{
    uint64_t best = length(b, w);
    for (int step = 4; step; step /= 2) {
        bool changed;
        do {
            changed = false;
            for (unsigned i = 0; i < 5; i++) {
                int start = w[i], keep = start;
                for (int d = -step; d <= step; d += 2 * step) {
                    if (abs(start + d) > 127)
                        continue;
                    w[i] = start + d;
                    uint64_t trial = length(b, w);
                    if (trial < best) {
                        best = trial;
                        keep = w[i];
                        changed = true;
                    }
                }
                w[i] = keep;
            }
        } while (changed);
    }
}

int main(void)
{
    start_history(&tables);
    for (unsigned i = 1; i < SCALE; i++)
        cost[i] = (uint32_t)round(1048576 * log2((double)SCALE / i));
    for (size_t i = 0; i < clarus_language_count(); i++) {
        const clarus_language *lang = clarus_language_get(i);
        clarus_engine *engine = NULL;
        if (!lang || clarus_engine_new(lang->tag, &engine) != CLARUS_OK) {
            fprintf(stderr, "Cannot open language %zu\n", i);
            return EXIT_FAILURE;
        }
        clarus_engine_free(engine);
    }

    size_t samples = 0;
    unsigned mismatches = 0;
    for (unsigned h = 0; h < 8; h++) {
        for (unsigned k = 0; k < 8; k++) {
            bucket *b = &ranks[h][k];
            int w[5] = { 4, 4, 4, 4, 0 };
            fit(b, w);
            printf("%u %u %8zu", h, k, b->size);
            bool match = b->size != 0;
            for (unsigned j = 0; j < 5; j++) {
                printf(" %3d", w[j]);
                if (rank_weights[h][k][j] != w[j])
                    match = false;
            }
            puts(match ? "" : " *");
            mismatches += !match;
            samples += b->size;
            free(b->data);
        }
    }
    printf("%zu coded bits, %u of 64 rows differ\n", samples, mismatches);
    return mismatches ? EXIT_FAILURE : EXIT_SUCCESS;
}
