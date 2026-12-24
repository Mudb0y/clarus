/*
 * Reproduce the fixed column coefficients using a native static build.
 * See docs/LAYOUTS.md. This probe can suggest values for a future
 * encoding. Existing streams always need their original constants.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "clarus.h"

static void observe_rank(unsigned pattern, unsigned group, int shared,
                         int recent, int parent, int balance, unsigned value);

static void observe_guard(unsigned prefix, unsigned tick, int shared, int depth, int parent,
                          int outer, int all, int available, unsigned value);

static void observe_letter(unsigned group, unsigned level, int shared, int a,
                           int b, int c, int d, unsigned value);

static void observe_word(unsigned part, int a, int b, int c, int d, unsigned value);
static void observe_tag(unsigned group, unsigned level, int a, int b, int c, int d, unsigned value);

/* Observe exactly the counts used to decode this build's packs. */
#define CLARUS_OBSERVE_RANK observe_rank
#define CLARUS_OBSERVE_GUARD observe_guard
#define CLARUS_OBSERVE_LETTER observe_letter
#define CLARUS_OBSERVE_WORD observe_word
#define CLARUS_OBSERVE_TAG observe_tag
#include "pack/tree.c"

typedef struct sample {
    int16_t term[6];
    uint8_t bit, reset;
} sample;

typedef struct bucket {
    size_t size, capacity, section;
    sample *data;
} bucket;

static bucket ranks[8][8], guards[128], letters[5][LETTER_LEVELS], words[WORD_PARTS];
static bucket tags[LENGTH_GROUPS][TAG_LEVELS];
static guard_history tables;
static uint32_t cost[SCALE];

static void append(bucket *b, sample row)
{
    if (b->size == b->capacity) {
        size_t n = b->capacity ? 2 * b->capacity : 256;
        if (n <= b->capacity || n > SIZE_MAX / sizeof(sample))
            exit(EXIT_FAILURE);
        sample *data = realloc(b->data, n * sizeof(sample));
        if (!data) {
            perror("recording column bits");
            exit(EXIT_FAILURE);
        }
        b->capacity = n;
        b->data = data;
    }
    b->data[b->size++] = row;
}

static void observe_rank(unsigned pattern, unsigned group, int shared,
                         int recent, int parent, int balance, unsigned value)
{
    append(&ranks[pattern][group], (sample) {
        { (int16_t)shared, (int16_t)recent, (int16_t)parent, (int16_t)balance },
        (uint8_t)value, 0
    });
}

static void observe_letter(unsigned group, unsigned level, int shared, int a,
                           int b, int c, int d, unsigned value)
{
    append(&letters[group][level], (sample) {
        { (int16_t)shared, (int16_t)a, (int16_t)b, (int16_t)c, (int16_t)d },
        (uint8_t)value, 0
    });
}

static void observe_word(unsigned part, int a, int b, int c, int d, unsigned value)
{
    append(&words[part], (sample) {
        { (int16_t)a, (int16_t)b, (int16_t)c, (int16_t)d },
        (uint8_t)value, 0
    });
}

static void observe_tag(unsigned group, unsigned level, int a, int b, int c, int d, unsigned value)
{
    append(&tags[group][level], (sample) {
        { (int16_t)a, (int16_t)b, (int16_t)c, (int16_t)d },
        (uint8_t)value, 0
    });
}

static void observe_guard(unsigned prefix, unsigned tick, int shared, int depth, int parent,
                          int outer, int all, int available, unsigned value)
{
    /* The clock is zero only before the first opcode of a section.
       Each prefix restarts its own correction at that boundary. */
    static size_t section;
    if (prefix == 1 && !tick)
        section++;
    bucket *b = &guards[prefix];
    append(b, (sample) {
        { (int16_t)shared, (int16_t)depth, (int16_t)parent, (int16_t)outer,
          (int16_t)all, (int16_t)available },
        (uint8_t)value, b->section != section
    });
    b->section = section;
}

/* Sum the code lengths in 2^-20 bits. Use the same frequency
   rounding as rANS, including the minimum frequency of one. */
static uint64_t length(const bucket *b, const int *w, unsigned terms)
{
    uint64_t sum = 0;
    unsigned offset = SCALE * 512u;
    for (size_t i = 0; i < b->size; i++) {
        const sample *s = &b->data[i];
        int score = w[terms] * UNIT;
        if (terms == 6) {
            if (s->reset)
                offset = SCALE * 512u;
            score += (int)(offset >> 8) - 2 * SCALE;
        }
        for (unsigned j = 0; j < terms; j++)
            score += w[j] * s->term[j];
        unsigned split = from_odds(tables.split, score);
        sum += cost[s->bit ? SCALE - split : split];
        if (terms == 6)
            offset = offset - (offset >> 9) + (2u - s->bit) * SCALE - split;
    }
    return sum;
}

/* Coordinate descent. Change one coefficient
   at a time and keep only strict improvements, trying decreases first. */
static bool fit(bucket *b, const int8_t *expected, int *w, unsigned terms)
{
    uint64_t best = length(b, w, terms);
    for (int step = 4; step; step /= 2) {
        bool changed;
        do {
            changed = false;
            for (unsigned i = 0; i <= terms; i++) {
                int start = w[i], keep = start;
                for (int d = -step; d <= step; d += 2 * step) {
                    if (abs(start + d) > 127)
                        continue;
                    w[i] = start + d;
                    uint64_t trial = length(b, w, terms);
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
    printf(" %8zu", b->size);
    bool match = b->size != 0;
    for (unsigned j = 0; j <= terms; j++) {
        printf(" %3d", w[j]);
        if (expected[j] != w[j])
            match = false;
    }
    puts(match ? "" : " *");
    free(b->data);
    return match;
}

int main(void)
{
    start_history(&tables, false);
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

    size_t rank_bits = 0, guard_bits_seen = 0;
    unsigned mismatches = 0;
    for (unsigned h = 0; h < 8; h++) {
        for (unsigned k = 0; k < 8; k++) {
            bucket *b = &ranks[h][k];
            int w[5] = { 4, 4, 4, 4, 0 };
            printf("rank %u %u", h, k);
            rank_bits += b->size;
            mismatches += !fit(b, rank_weights[h][k], w, 4);
        }
    }
    for (unsigned i = 1; i < 128; i++) {
        int w[7] = { 4, 4, 4, 4, -4, 12, 0 };
        printf("guard %3u", i);
        guard_bits_seen += guards[i].size;
        mismatches += !fit(&guards[i], guard_weights[i], w, 6);
    }
    size_t letter_bits = 0;
    for (unsigned group = 0; group < 5; group++) {
        for (unsigned level = 0; level < LETTER_LEVELS; level++) {
            bucket *b = &letters[group][level];
            int w[6] = { 4, 4, 4, 4, 4, 0 };
            printf("letter %u %u", group, level);
            letter_bits += b->size;
            mismatches += !fit(b, letter_weights[group][level], w, 5);
        }
    }
    size_t word_bits_seen = 0;
    for (unsigned part = 0; part < WORD_PARTS; part++) {
        int w[5] = { 4, 4, 4, 4, 0 };
        printf("word %u", part);
        word_bits_seen += words[part].size;
        mismatches += !fit(&words[part], word_weights[part], w, 4);
    }
    size_t tag_bits = 0;
    for (unsigned group = 0; group < LENGTH_GROUPS; group++) {
        for (unsigned level = 0; level < TAG_LEVELS; level++) {
            bucket *b = &tags[group][level];
            int w[5] = { 4, 4, 4, 4, 0 };
            printf("tag %u %u", group, level);
            tag_bits += b->size;
            mismatches += !fit(b, tag_weights[group][level], w, 4);
        }
    }
    printf("%zu rank bits, %zu guard bits, %zu letter bits, %zu word bits, %zu tag bits, "
           "%u of %u rows differ\n", rank_bits, guard_bits_seen, letter_bits, word_bits_seen, tag_bits,
           mismatches, 191u + 5 * LETTER_LEVELS + WORD_PARTS + LENGTH_GROUPS * TAG_LEVELS);
    return mismatches ? EXIT_FAILURE : EXIT_SUCCESS;
}
