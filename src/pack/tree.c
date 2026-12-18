/*
 * pack/tree.c -- context coding for pre-order decision trees.
 *
 * A test tends to predict which feature its children will test. The feature
 * in turn predicts the distribution of thresholds, categories or set IDs.
 * Nearby leaves often select the same few records, even with large record
 * IDs. Keep those in a move-to-front list, separately from test arguments.
 * Both ends learn from the same prefix. No frequencies, language-specific
 * rules or floating point computations enter the bundle.
 */
#include <stdlib.h>
#include <string.h>

#include "pack/tree.h"

enum {
    DEPTH = 256, RECENT = 16,
    /* One binary decision tree per byte context. High features share a
       predictor with low ones. The actual feature byte is always retained. */
    OP = 0, EXT = OP + 96, ARG = EXT + 3, MORE = ARG + 3 * 128,
    RANK = MORE + 3, FIRST = RANK + 6, TAIL = FIRST + 1, CONTEXTS = TAIL + 128
};

/* Binary rANS with 12-bit frequencies. Each context remembers two
   six-bit counts, halved before their sum reaches 64. Precompute every
   possible split once per model to keep division out of the decoder. */
enum { SCALE = 4096, BASE = 1u << 23 };
typedef uint16_t counts;

typedef struct prediction {
    uint16_t split[64 * 64];
    counts shape[256];              /* last eight leaf/test decisions */
    counts byte[CONTEXTS][256];     /* indexed by the prefix including a leading 1 */
    uint8_t parent[DEPTH];
    uint8_t recent[RECENT][5];      /* longest CLM leaf is five bytes */
} prediction;

typedef struct coder {
    uint32_t state;
    const uint8_t *src;
    size_t pos, size;
    const uint16_t *split;
    bool failed;
#ifdef CLARUS_HOST_TOOL
    uint16_t *steps;
#endif
} coder;

static prediction *new_model(coder *c)
{
    prediction *p = calloc(1, sizeof *p);

    if (p) {
        for (unsigned i = 0; i < 64 * 64; i++) {
            uint32_t a = 3u * (i & 63u) + 1u, b = 3u * (i >> 6) + 1u;

            p->split[i] = (uint16_t)(a * SCALE / (a + b));
        }
        c->split = p->split;
    }
    return p;
}

static inline unsigned bit(coder *c, counts *p, unsigned value)
{
    unsigned v = *p;
    uint32_t split = c->split[v];

#ifdef CLARUS_HOST_TOOL
    if (!c->src) {
        if (c->pos == c->size) {
            c->failed = true;
            return 0;
        }
        c->steps[c->pos++] = (uint16_t)(split + value * SCALE);
    } else
#endif
    {
        uint32_t x = c->state, slot = x % SCALE;

        value = slot >= split;
        uint32_t freq = value ? SCALE - split : split;
        x = freq * (x / SCALE) + slot - (value ? split : 0);
        while (x < BASE) {
            if (c->pos == c->size) {
                c->failed = true;
                return 0;
            }
            x = (x << 8) | c->src[c->pos++];
        }
        c->state = x;
    }
    /* Halve before incrementing so neither six-bit count overflows. */
    if ((v & 63u) + (v >> 6) == 63)
        v = (v >> 1) & 0x7dfu;
    *p = (uint16_t)(v + (value ? 64u : 1u));
    return value;
}

static uint8_t symbol(coder *c, counts *p, unsigned width, unsigned value)
{
    unsigned prefix = 1;

    for (unsigned i = width; i-- > 0;)
        prefix = prefix * 2u + bit(c, &p[prefix], (value >> i) & 1u);
    return (uint8_t)(prefix - (1u << width));
}

static bool field(coder *c, counts *p, clarus_tree_streams *s, unsigned id, uint8_t *out)
{
    if (!s->size[id])
        return false;
    uint8_t *v = s->data[id]++;

    s->size[id]--;
    *out = symbol(c, p, 8, c->src ? 0 : *v);
    if (c->src)
        *v = *out;
    return !c->failed;
}

static unsigned leaf_size(uint8_t tag)
{
    return tag < 48 ? 1 : tag < 125 ? 2 : tag < 127 ? 3 : 5;
}

static bool leaf(coder *c, prediction *p, clarus_tree_streams *s, unsigned *last)
{
    uint8_t *v = s->data[TREE_LEAF];
    size_t left = s->size[TREE_LEAF];
    unsigned rank = 0;

    if (!left)
        return false;
#ifdef CLARUS_HOST_TOOL
    if (!c->src) {
        unsigned n = leaf_size(*v);

        if (n > left)
            return false;
        while (rank < RECENT && memcmp(p->recent[rank], v, n) != 0)
            rank++;
    }
#endif
    rank = symbol(c, p->byte[RANK + *last], 5, rank);
    if (rank > RECENT || c->failed)
        return false;
    *last = rank < 5 ? rank : 5;
    if (rank == RECENT) {
        uint8_t tag, unused;

        if (!field(c, p->byte[FIRST], s, TREE_LEAF, &tag) || tag >= 128)
            return false;
        for (unsigned j = 1; j < leaf_size(tag); j++)
            if (!field(c, p->byte[TAIL + tag], s, TREE_LEAF, &unused))
                return false;
        rank--;
    } else {
        unsigned n = leaf_size(p->recent[rank][0]);

        if (n > left)
            return false;
        if (c->src)
            memcpy(v, p->recent[rank], n);
        s->data[TREE_LEAF] += n;
        s->size[TREE_LEAF] -= n;
    }
    memmove(p->recent + 1, p->recent, rank * sizeof p->recent[0]);
    memcpy(p->recent[0], v, leaf_size(*v));
    return true;
}

/* Bit 7 of a saved opcode marks a pending second child. After a leaf,
   pop finished tests and move to the next pending child (or next root). */
static bool walk(coder *c, prediction *p, clarus_tree_streams *s)
{
    unsigned depth = 0, last = 0;
    uint8_t history = 0;

    if (s->size[TREE_SHAPE] != s->nodes / 8u + (s->nodes % 8u != 0))
        return false;
    if (c->src)
        memset(s->data[TREE_SHAPE], 0, s->size[TREE_SHAPE]);
    for (uint32_t i = 0; i < s->nodes; i++) {
        uint8_t *byte = s->data[TREE_SHAPE] + i / 8u;
        unsigned shift = 7u - i % 8u;
        unsigned end = bit(c, &p->shape[history], (*byte >> shift) & 1u);

        if (c->failed)
            return false;
        if (c->src)
            *byte |= (uint8_t)(end << shift);
        history = (uint8_t)((history << 1) | end);
        if (end) {
            if (!leaf(c, p, s, &last))
                return false;
            while (depth && !(p->parent[depth - 1] & 128u))
                depth--;
            if (depth)
                p->parent[depth - 1] &= 127u;
        } else {
            unsigned parent = depth ? p->parent[depth - 1] & 127u : 0;
            uint8_t op, feat, arg;

            if (depth == DEPTH || !field(c, p->byte[OP + parent], s, TREE_OP, &op) ||
                op < 128 || op >= 224)
                return false;
            p->parent[depth++] = op;
            unsigned type = (op >> 5) & 3u;

            feat = op & 31u;
            if (feat == 31 && !field(c, p->byte[EXT + type], s, TREE_OP, &feat))
                return false;
            unsigned context = ARG + type * 128u + (feat & 127u);

            for (unsigned j = 0; ; j++) {
                if (!field(c, p->byte[context], s, TREE_IN + type, &arg) || (j == 4 && arg > 15))
                    return false;
                if (arg < 128)
                    break;
                context = MORE + type;
            }
        }
    }
    for (unsigned k = TREE_OP; k < TREE_STREAMS; k++)
        if (s->size[k])
            return false;
    return depth == 0;
}

#ifdef CLARUS_HOST_TOOL
/* The forward pass learns the distributions. rANS encodes those decisions
   in reverse so a forward decoder can learn exactly the same distributions. */
size_t clarus_tree_encode(clarus_tree_streams streams, uint8_t *dst, size_t capacity)
{
    /* At most eight decisions per input byte plus a five-bit rank
       for each leaf (including misses). */
    uint64_t decisions = 5u * (uint64_t)streams.nodes;
    for (unsigned i = 0; i < TREE_STREAMS; i++)
        decisions += 8u * (uint64_t)streams.size[i];
    if (capacity < 4 || decisions > SIZE_MAX / sizeof(uint16_t))
        return 0;
    coder c = { .size = (size_t)decisions };
    prediction *p = new_model(&c);

    if (!p)
        return 0;
    c.steps = malloc(c.size * sizeof *c.steps);
    bool ok = c.steps && walk(&c, p, &streams);

    free(p);
    size_t pos = capacity;
    uint32_t x = BASE;

    while (ok && c.pos) {
        unsigned step = c.steps[--c.pos];
        uint32_t split = step % SCALE;
        uint32_t freq = step >= SCALE ? SCALE - split : split;

        while (x >= ((BASE / SCALE) << 8) * freq) {
            if (pos == 4) {
                free(c.steps);
                return 0;
            }
            dst[--pos] = (uint8_t)x;
            x >>= 8;
        }
        x = (x / freq) * SCALE + x % freq + (step >= SCALE ? split : 0);
    }
    free(c.steps);
    if (!ok)
        return 0;
    for (unsigned i = 0; i < 4; i++) {
        dst[--pos] = (uint8_t)x;
        x >>= 8;
    }
    memmove(dst, dst + pos, capacity - pos);
    return capacity - pos;
}
#endif

int clarus_tree_decode(clarus_tree_streams streams, const uint8_t *src, size_t length)
{
    coder c = { .src = src, .size = length };

    if (!src || length < 4)
        return CLARUS_E_DATA;
    for (unsigned i = 0; i < 4; i++)
        c.state = (c.state << 8) | src[c.pos++];
    if (c.state < BASE || c.state >= (BASE * 256u))
        return CLARUS_E_DATA;
    prediction *p = new_model(&c);

    if (!p)
        return CLARUS_E_NOMEM;
    bool ok = walk(&c, p, &streams);

    free(p);
    return ok && c.pos == length && c.state == BASE ? CLARUS_E_OK : CLARUS_E_DATA;
}
