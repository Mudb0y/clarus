/*
 * pack/tree.c -- lossless context coding for rule and dictionary columns.
 *
 * A guard tends to predict the next feature in its prefix. The feature
 * in turn predicts the distribution of thresholds, categories or set IDs.
 * Nearby leaves often select the same few records, even with large record
 * IDs. Keep those in a move-to-front list, separately from test arguments.
 * Both ends learn from the same prefix. No frequencies, language-specific
 * rules or floating point computations enter the bundle.
 */
#include <stdlib.h>
#include <string.h>

#include "pack/column_weights.h"
#include "pack/filter.h"
#include "pack/lex_letters.h"
#include "pack/tree.h"

enum {
    DEPTH = 256, RECENT = 16, OLDER = 64, BRANCH = 0x10, FEATURE_TAIL = 0x20, POOLED = 0x40,
    /* High features share a predictor with low ones. The actual
       feature byte is always retained. */
    EXT = 0, ARG = EXT + 3, MORE = ARG + 3 * 128,
    /* The first 48 answer tags are complete values and never consult
       a continuation count. Only the remaining tags need tail rows. */
    SHORT_LEAVES = 48, FIRST = MORE + 3, TAIL = FIRST + 1,
    CONTEXTS = TAIL + 128 - SHORT_LEAVES,
    /* High bytes of the extended header, all beyond the valid steps. */
    EXTENSION = 0x50, WORD_EXTENSION = 0x51, SCOPED_EXTENSION = 0x52,
    SHAPE_CONTEXT = 1, RELATIVE = 2, CALIBRATED = 4, CONSTRAINED = 8, SET_CONTEXT = 16, POPULAR = 32,
    PARENT_RANK = 64, OUTER_GUARD = 128,
    SMALL_LIMIT = SHORT_LEAVES + (125 - SHORT_LEAVES) * 256
};

_Static_assert(CLARUS_COUNT(rank_group) == RECENT, "one group per rank boundary");

/* Binary rANS with 12-bit frequencies. Keep the zero count and the
   total in six bits each. These are the two inputs to the per-bit
   blend. Precompute every split and transition once per section. */
enum { SCALE = 4096, BASE = 1u << 23, WORD_BASE = 1u << 16, COMPACT_LIMIT = 30, ODDS_BASE = 32 * 64 };
/* Compact streams rescale at 30 observations. Their largest state
   (total << 6) | zeros fits in the lower half of split. Use the other
   half for log odds so each context needs only one table lookup. */
_Static_assert(65 * COMPACT_LIMIT < ODDS_BASE, "compact counts overlap the odds table");

#if defined(__GNUC__) || defined(__clang__)
#define CLARUS_UNLIKELY(test) __builtin_expect(!!(test), 0)
#else
#define CLARUS_UNLIKELY(test) (test)
#endif
typedef uint16_t counts;

/* A complete short guard rarely occurs twice in the same condition.
   Discount its recent frequency while that guard is open. Retain a
   small probability for repeats, including redundant and nested guards.
   An optional extension also discounts tests implied by open guards. */
enum { SHORT_TAG = 24, PERIOD = 32, OP_LIMIT = 14, UNIT = 32, BOUND = 11 * UNIT };
/* Number the possible (total, zeros) pairs consecutively. At most
   OP_LIMIT + 1 pairs have the same total. This fits one byte and
   preserves the full count for older streams that still blend it. */
enum {
    OUTER_LIMIT = 18, SHARED_LIMIT = 6,
    OP_STATES = (OP_LIMIT + 1) * (OP_LIMIT + 2) / 2,
    OUTER_STATES = (OUTER_LIMIT + 1) * (OUTER_LIMIT + 2) / 2,
    SHARED_STATES = (SHARED_LIMIT + 1) * (SHARED_LIMIT + 2) / 2
};
/* The first 127 mask IDs are literal in the filtered IN column (CLM_HOT_SETS). */
enum { HOT_MASKS = 127 };
_Static_assert(OP_STATES <= OUTER_STATES && OUTER_STATES <= 256, "guard states must fit in one byte");
_Static_assert(128 + 2 * (2 * PERIOD - 1) <= UINT8_MAX, "guard masses must fit in one byte");

typedef struct guard_state {
    int16_t local;
    uint8_t next[2];
} guard_state;

typedef struct guard_history {
    /* Push an opcode only when its available mass becomes zero. Even
       overlapping limits at full depth can hide each opcode only once. */
    uint8_t changed[128], mark[DEPTH];
    unsigned used;
    /* Low byte counts all guards. High byte counts available ones. */
    uint16_t mass[256];
    int16_t correction[128][5];
    uint32_t offset[128];
    uint8_t quick[SHARED_STATES][2];
    unsigned clock;
    uint16_t log2[256], split[2 * BOUND + 1];
    int16_t odds[SCALE];
    int16_t bias[OP_STATES];
    guard_state state[OUTER_STATES];
    counts raw[OP_STATES];
    uint8_t shared[128], group[DEPTH / 8][128];
} guard_history;

typedef struct operand_history {
    uint64_t bits[DEPTH];    /* mask for IN or threshold for LT */
    uint16_t feature[DEPTH];
    counts column[64][25], exception;
    unsigned width, index;
} operand_history;

typedef struct answer_history {
    uint32_t start[DEPTH];
    unsigned prior, last;
    counts reuse[40][16], miss, extra[16], position[OLDER], bin[16][OLDER];
    uint8_t old[OLDER][5];
    uint8_t hits[RECENT], clock;
    int16_t correction[4][RECENT][5];
} answer_history;

typedef struct guard_limits {
    uint16_t start[257];
    uint8_t skip[1500];
} guard_limits;

typedef struct shape_history {
    guard_limits limits;
    counts nearest[3][256], levels[DEPTH + 1], overall;
    counts group[8][256];
} shape_history;

/* Resume at the nearest enclosing guard whose second side is pending.
   The deepest guard can refer back at most to depth 255. */
typedef struct guard_frame {
    uint8_t op, resume;
} guard_frame;
_Static_assert(DEPTH - 1 <= UINT8_MAX, "saved guard depth must fit in a byte");

enum { ANCESTORS = 3 };

typedef struct prediction {
    int16_t split[64 * 64];
    counts next[2][64 * 64];
    uint32_t reciprocal[128];
    /* A sparse context can borrow evidence from the same field elsewhere
       in this model. These arrays are shared across features and branches. */
    counts op[128], argument[3][256], list[32], ending[256], literal[256];
    counts shape[256];              /* last eight leaf/test decisions */
    /* Discounted guards need only one byte per count. The other half
       of the workspace holds the outer guard and per-guard ranks. */
    union {
        counts wide[128][256];
        struct {
            uint8_t side[256][128];
            counts enclosing[128][4][RECENT];
            uint8_t grand[128][128];
        } compact;
    } test;
    counts byte[CONTEXTS][256];     /* indexed by the prefix including a leading 1 */
    counts rank[8][RECENT + 1][32];          /* preceding shape and recent leaf rank */
    /* The parent byte retains bit 7 on the yes path. The child's
       opcode, chance of ending here and typical leaf step can differ
       substantially on either side of the same acoustic test. */
    /* With depth groups both sides fit in the two halves of test.wide[id].
       Reuse the old right-side storage for the depth groups and counts. */
    union {
        counts right[128][128];
        struct {
            /* Discounted streams keep their depth counts in history.
               Reuse the space for the membership density at each
               (positions visited, members seen) pair. */
            union {
                counts group[DEPTH / 8][128];
                uint8_t density[64][64];
            };
            guard_history history;
            operand_history operands;
        } short_op;
    } extra;
    union {
        counts end[256][16];
        shape_history path;
    } endings;
    union {
        counts reuse[128][32];
        answer_history longer;
    } answers;
    counts delta[256][32];
    counts change[32];              /* literal or signed step number */
    /* A missing ancestor contributes opcode zero. Leave three empty
       frames before the first guard for the shape contexts. */
    guard_frame path[ANCESTORS + DEPTH];
    uint8_t recent[RECENT][5];      /* longest CLM leaf is five bytes */
} prediction;

static inline unsigned ancestor_op(const prediction *p, unsigned depth, unsigned distance)
{
    return p->path[ANCESTORS + depth - distance].op;
}

_Static_assert(sizeof(((prediction *)0)->test.compact) <= sizeof(((prediction *)0)->test.wide),
               "parent ranks must fit in the opcode workspace");

_Static_assert(sizeof(((prediction *)0)->extra.short_op) <= sizeof(((prediction *)0)->extra.right),
               "short guard counts must fit in the existing decoder workspace");

_Static_assert(sizeof(shape_history) <= sizeof(((prediction *)0)->endings.end),
               "shape counts must fit in the existing decoder workspace");

_Static_assert(sizeof(answer_history) <= sizeof(((prediction *)0)->answers.reuse),
               "both answer lists must fit in the existing decoder workspace");

typedef struct coder {
    uint32_t state, min_state;
    const uint8_t *src;
    size_t pos, size;
    const prediction *model;
    bool failed, extended_column;
    bool use_rules, branch, pooled, feature_tail, compact, by_depth;
    bool discount, scoped, longer, shape_context, relative, calibrated, constrained;
    bool set_context, popular, parent_rank, outer_guard;
    unsigned nstep;
    uint16_t step[TREE_STEPS];
#ifdef CLARUS_HOST_TOOL
    uint32_t *frequency;
    uint16_t *steps;
#endif
} coder;

static counts updated(unsigned z, unsigned o, unsigned value, bool pooled, unsigned limit, unsigned run)
{
    /* On the first exception to a run, let the new outcome matter. */
    if (pooled) {
        if (value && !o && z > run)
            z = run;
        if (!value && !z && o > run)
            o = run;
    }
    /* A shorter history follows local changes in the feature mix. */
    if (z + o >= limit) {
        z >>= 1;
        o >>= 1;
    }
    return (counts)(((z + o + 1u) << 6) | (z + 1u - value));
}

/* Fixed point log odds in 1/32 bits. Starting at 1.0 in Q16, multiply
   by about 2^(1/32) at each step. The largest value is under 2^28.
   Neither the tables nor the frequency counts are stored in the pack. */
static void start_odds(uint16_t *logs, uint16_t *split, int16_t *inverse)
{
    uint32_t ratio = 65536;
    unsigned n = 1, k = SCALE / 2;

    for (unsigned j = 0; j <= BOUND; j++) {
        uint32_t den = 65536 + ratio;
        unsigned tail = ((SCALE << 16) + den / 2) / den;
        split[BOUND - j] = (uint16_t)tail;
        split[BOUND + j] = (uint16_t)(SCALE - tail);
        while (inverse && k >= tail) {
            inverse[k] = (int16_t)-(int)j;
            inverse[SCALE - k] = (int16_t)j;
            k--;
        }
        while (n < 256 && (n << 16) <= ratio)
            logs[n++] = (uint16_t)j;
        ratio += ((ratio >> 8) * 1435u + 128u) >> 8;
    }
}

/* There are 1 + ... + total pairs with smaller totals. */
static uint8_t count_state(counts pair)
{
    unsigned total = pair >> 6;
    return (uint8_t)(total * (total + 1) / 2 + (pair & 63u));
}

static void start_history(guard_history *g, bool outer_guard)
{
    start_odds(g->log2, g->split, g->odds);
    unsigned limit = outer_guard ? OUTER_LIMIT : OP_LIMIT;
    if (outer_guard) {
        /* Leave L(0) at zero. Adding ten bits to the other entries
           gives an empty side log mass of -10 bits in differences. */
        for (unsigned i = 1; i < 256; i++)
            g->log2[i] += 10 * UNIT;
        for (unsigned i = 1; i < 128; i++)
            g->offset[i] = SCALE * 512u;
    }
    for (unsigned total = 0; total <= limit; total++) {
        for (unsigned z = 0; z <= total; z++) {
            counts pair = (counts)((total << 6) | z);
            unsigned i = count_state(pair), o = total - z;
            int odds = g->log2[2 * z + 1] - g->log2[2 * o + 1];
            if (outer_guard) {
                g->state[i].local = (int16_t)odds;
                if (total <= SHARED_LIMIT) {
                    g->quick[i][0] = count_state(updated(z, o, 0, true, SHARED_LIMIT, 1));
                    g->quick[i][1] = count_state(updated(z, o, 1, true, SHARED_LIMIT, 1));
                }
            } else {
                g->raw[i] = pair;
                g->bias[i] = (int16_t)(z && o ? 0 : 2 * odds);
                g->state[i].local = (int16_t)((z && o ? 3 : 4) * odds);
            }
            g->state[i].next[0] = count_state(updated(z, o, 0, true, limit, 6));
            g->state[i].next[1] = count_state(updated(z, o, 1, true, limit, 6));
        }
    }
    /* Initial weights of the original calibrated stream. */
    for (unsigned i = 1; i < 128; i++)
        g->correction[i][0] = g->correction[i][1] = g->correction[i][2] = 640;
    for (unsigned width = 1; width <= 128; width *= 2)
        for (unsigned i = width; i < 2 * width; i++)
            g->mass[i] = (uint16_t)(0x0101u * (128u / width));
}

/* Update both counts along the seven bit decisions. No decision
   consults the root. The bound above prevents a low-byte carry and
   changes to availability use only the high byte, modulo 65536. */
#if defined(__GNUC__) || defined(__clang__)
__attribute__((__always_inline__))
#endif
static inline void change_mass(uint16_t *m, unsigned op, uint16_t delta)
{
    m[op] += delta;
    m[op >> 1] += delta;
    m[op >> 2] += delta;
    m[op >> 3] += delta;
    m[op >> 4] += delta;
    m[op >> 5] += delta;
    m[op >> 6] += delta;
}

/* Start each opcode at one unit and add two per occurrence. Every
   PERIOD guards, halve the observed counts before adding the next
   one. Even the combined mass fits in 128 + 2 * (2 * PERIOD - 1). */
static void open_guard(guard_history *g, unsigned op)
{
    if (g->clock == PERIOD) {
        for (unsigned i = 128; i < 256; i++) {
            /* Each leaf count is odd or zero. Preserve its low bit
               while independently halving the two bytes. */
            unsigned m = g->mass[i];
            g->mass[i] = (uint16_t)(((m >> 1) & 0x7f7fu) | (m & 0x0101u));
        }
        for (unsigned i = 127; i; i--)
            g->mass[i] = (uint16_t)(g->mass[2 * i] + g->mass[2 * i + 1]);
        g->clock = 0;
    }
    g->clock++;
    unsigned delta = 2;
    unsigned allowed = g->mass[op] & 0xff00u;
    if (allowed) {
        if (op >= 128 + SHORT_TAG) {
            g->changed[g->used++] = (uint8_t)op;
            delta -= allowed;
        } else {
            delta += 2u << 8;
        }
    }
    change_mass(g->mass, op, (uint16_t)delta);
}

/* A completed side may close several guards. Use the current mass,
   including any observations and rescalings while the opcode was hidden. */
static void restore_guards(guard_history *g, unsigned depth)
{
    unsigned mark = depth ? g->mark[depth - 1] : 0;
    while (g->used > mark) {
        unsigned op = g->changed[--g->used];
        unsigned mass = (unsigned)g->mass[op] << 8;
        change_mass(g->mass, op, (uint16_t)mass);
    }
}

static prediction *new_model(coder *c)
{
    prediction *p = calloc(1, sizeof *p);

    if (p) {
        guard_history *g = &p->extra.short_op.history;
        if (c->discount || c->shape_context)
            start_history(g, c->outer_guard);
        unsigned states = c->compact ? ODDS_BASE : CLARUS_COUNT(p->split);
        for (unsigned i = 0; i < states; i++) {
            unsigned z = i & 63u, total = i >> 6;
            if (z > total)
                continue;
            unsigned o = total - z;
            /* Common guards split the opcode history into more, shorter
               runs. Adapt sooner and retain more confidence in a run
               of identical bits. Keep the earlier formats bit-exact. */
            unsigned weight = c->pooled ? (z && o ? 1u : 3u + ((z + o) >> 3)) : 3u;
            if (c->compact)
                weight = z && o ? 2u : 2u + ((z + o) >> 2);
            uint32_t a = z * weight + 1u, b = o * weight + 1u;

            p->split[i] = (int16_t)(a * SCALE / (a + b));
            if (c->compact && (c->shape_context || c->popular))
                p->split[ODDS_BASE + i] = g->odds[p->split[i]];
            unsigned limit = c->compact ? COMPACT_LIMIT : c->feature_tail ? 36u : 63u;
            unsigned run = c->compact ? 6u : 8u;
            p->next[0][i] = updated(z, o, 0, c->pooled, limit, run);
            p->next[1][i] = updated(z, o, 1, c->pooled, limit, run);
        }
        for (unsigned i = 1; i < 128; i++)
            p->reciprocal[i] = (1u << 19) / i;
        if (c->discount) {
            /* Give each bit value one initial observation. Bucket 7
               collects all fractions greater than or equal to 7/12. */
            for (unsigned n = 0; n < 64; n++)
                for (unsigned ones = 0; ones <= n; ones++) {
                    unsigned k = 12u * (ones + 1u) / (n + 2u);
                    p->extra.short_op.density[n][ones] = (uint8_t)(k < 7 ? k : 7);
                }
        }
        c->model = p;
    }
    return p;
}

/* Blend local evidence with a broader estimate. The prior has the
   weight of 1..64 observations. At most 63 real observations are live,
   so the reciprocal index is in 1..127 and the product fits uint32_t. */
static inline uint32_t mix(const prediction *m, uint32_t split, counts v, unsigned weight)
{
    unsigned zeros = v & 63u, total = weight + (v >> 6);
    uint32_t sum = weight * split + SCALE * zeros;
    split = (sum * m->reciprocal[total] + (1u << 18)) >> 19;
    /* Both tails need a minimum frequency of two. Almost every blend
       is already in range. Keep the two clamps off the per-bit path. */
    if (CLARUS_UNLIKELY(split - 2u > SCALE - 4u))
        return split < 2 ? 2 : SCALE - 2;
    return split;
}

static unsigned code_bit(coder *c, uint32_t split, unsigned value)
{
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

        /* Each complete block contributes split zeroes. Subtract
           those and the current block's zeroes to get the one rank.
           Both ranks use the same product, independent of the bit. */
        uint32_t base = split * (x / SCALE);
        value = slot >= split;
        x = value ? x - base - split : base + slot;
        if (x < c->min_state) {
            /* The split removes at most 12 bits. One word always
               suffices. A byte stream needs a second byte exactly
               when the first shift cannot reach BASE. */
            if (c->min_state == BASE && x >= BASE / 256u) {
                if (c->pos == c->size) {
                    c->failed = true;
                    return 0;
                }
                x = (x << 8) | c->src[c->pos++];
            } else {
                if (c->size - c->pos < 2) {
                    c->failed = true;
                    return 0;
                }
                x = (x << 16) | ((c->src[c->pos] << 8) | c->src[c->pos + 1]);
                c->pos += 2;
            }
        }
        c->state = x;
    }
    return value;
}

/* Specialize the loop for the contexts available at each call site
   even in size-optimized builds. */
#if defined(__GNUC__) || defined(__clang__)
__attribute__((__always_inline__))
#endif
static inline unsigned bit(coder *c, counts *p, counts *local, counts *prior,
                           unsigned weight, unsigned local_weight, unsigned value)
{
    const prediction *m = c->model;
    counts context = *p, shared = prior ? *prior : 0, side = local ? *local : 0;
    uint32_t split = prior ? mix(m, m->split[shared], context, weight) : (uint32_t)m->split[context];

    if (local) {
        if (c->compact) {
            /* The parent context has fewer observations. Shrink its
               estimate toward the shared one until it has evidence. */
            split = mix(m, split, side, local_weight);
        } else {
            unsigned zeros = side & 63u, total = side >> 6;
            split = (split * (128u - total) + SCALE * zeros + 64u) >> 7;
        }
    }

    value = code_bit(c, split, value);
    const counts *next = m->next[value];

    *p = next[context];
    if (prior)
        *prior = next[shared];
    if (local)
        *local = next[side];
    return value;
}

static uint8_t symbol(coder *c, counts *p, counts *local, counts *prior,
                      unsigned width, unsigned value)
{
    unsigned prefix = 1;
    /* Opcode (7 bits), rank (5) or first argument byte (8). */
    unsigned weight = width == 7 ? 64u : width == 5 ? 8u : 4u;

    /* Opcode, recent-answer rank and literal step have different
       amounts of evidence per parent. */
    unsigned local_weight = width == 7 ? 32u : prior ? 64u : 16u;
    if (width == 7 && c->by_depth) {
        weight = 24;
        local_weight = 16;
    } else if (c->compact)
        weight = width == 7 ? 48u : width == 5 ? 8u : prior == c->model->literal ? 4u : 2u;
    else if (c->feature_tail && width != 5)
        weight >>= 1;
    for (unsigned i = width; i-- > 0;)
        prefix = prefix * 2u + bit(c, &p[prefix], local ? &local[prefix] : NULL,
                                   prior ? &prior[prefix] : NULL, weight, local_weight, (value >> i) & 1u);
    return (uint8_t)(prefix - (1u << width));
}

static bool field(coder *c, counts *p, counts *prior, clarus_tree_streams *s, unsigned id, uint8_t *out)
{
    if (!s->size[id])
        return false;
    uint8_t *v = s->data[id]++;

    s->size[id]--;
    *out = symbol(c, p, NULL, prior, 8, c->src ? 0 : *v);
    if (c->src)
        *v = *out;
    return !c->failed;
}

static unsigned from_odds(const uint16_t *split, int score)
{
    /* Centre zero at BOUND and round ties away from zero. A negative
       score needs a bias of seven instead of eight. Unsigned wrap
       sends scores below the table through the same bounds check. */
    unsigned k = ((unsigned)score + 16 * BOUND + 8 - (score < 0)) >> 4;
    if (CLARUS_UNLIKELY(k > 2 * BOUND))
        k = score < 0 ? 0 : 2 * BOUND;
    return split[k];
}

/* Combine the usual depth and side estimate with the recent opcode
   distribution. Compare the available fraction on the two sides of
   this bit. With implied tests, a wholly discounted side is very
   unlikely. Keep the usual positive lower bound on its frequency. */
static int mass_discount(const guard_history *g, unsigned i, int total, int penalty)
{
    unsigned n = g->mass[i] >> 8;
    return n ? g->log2[n] - total : penalty;
}

/* The odds for different bit prefixes can lean in different
   directions. Adjust each estimate by its error after observing
   the actual bit. The term is at most 4 * BOUND, the error below
   4096. Translate by a multiple of the divisor so the shift has
   a positive operand. Round to nearest, ties toward positive values. */
static inline int adjustment(int term, int error)
{
    return ((term * error + 16384 + (1 << 23)) >> 15) - 256;
}

static inline int16_t bounded_weight(int value)
{
    return (int16_t)(value < -8192 ? -8192 : value > 8192 ? 8192 : value);
}

static inline void adjust(int16_t *weight, int term, int error)
{
    *weight = bounded_weight(*weight + adjustment(term, error));
}

/* The guard and answer predictors each blend three histories, the
   relative mass and a constant. Keep the independent products together
   so the compiler can evaluate them in parallel before saturation. */
static inline void update_weights(int16_t *w, int a, int b, int c, int balance, int error)
{
    int first = w[0] + adjustment(a, error);
    int second = w[1] + adjustment(b, error);
    int third = w[2] + adjustment(c, error);
    int mass = w[3] + adjustment(balance, error);
    int offset = w[4] + adjustment(128, error);

    w[0] = bounded_weight(first);
    w[1] = bounded_weight(second);
    w[2] = bounded_weight(third);
    w[3] = bounded_weight(mass);
    w[4] = bounded_weight(offset);
}

/* Blend four histories with a fixed row per opcode prefix. The
   outer guard keeps its side bit but groups adjacent opcodes in
   pairs. Only the offset adapts in addition to the counts. */
static uint8_t outer_bits(coder *c, prediction *p, unsigned parent_id, unsigned depth, unsigned value)
{
    guard_history *g = &p->extra.short_op.history;
    unsigned outer = ancestor_op(p, depth, 2);
    uint8_t *group = g->group[depth >> 3], *side = p->test.compact.side[parent_id];
    uint8_t *grand = p->test.compact.grand[outer >> 1];
    unsigned prefix = 1;
    for (unsigned i = 7; i-- > 0;) {
        uint8_t a = g->shared[prefix];
        /* Read the odds and both transitions together, before the
           decoded bit is available. The shared count has its own
           shorter history and transition table. */
        guard_state level = g->state[group[prefix]];
        guard_state parent = g->state[side[prefix]];
        guard_state ancestor = g->state[grand[prefix]];
        unsigned j = 2 * prefix;
        int all = g->log2[g->mass[j] & 255u] - g->log2[g->mass[j + 1] & 255u];
        int allowed = g->log2[g->mass[j] >> 8] - g->log2[g->mass[j + 1] >> 8];
        const int8_t *w = guard_weights[prefix];
        unsigned offset = g->offset[prefix];
        int score = w[0] * g->state[a].local + w[1] * level.local +
                    w[2] * parent.local + w[3] * ancestor.local +
                    w[4] * all + w[5] * allowed + w[6] * UNIT + (int)(offset >> 8) - 2 * SCALE;
        unsigned split = from_odds(g->split, score);
        unsigned v = code_bit(c, split, (value >> i) & 1u);
#ifdef CLARUS_OBSERVE_GUARD
        CLARUS_OBSERVE_GUARD(prefix, g->clock, g->state[a].local, level.local,
                             parent.local, ancestor.local, all, allowed, v);
#endif
        /* Retain 511/512 of the correction and add the split error.
           Bias by 512 * SCALE to keep the arithmetic unsigned.
           The recurrence is bounded by 1024 * SCALE. */
        g->offset[prefix] = offset + 2u * SCALE - ((offset >> 9) + v * SCALE + split);
        g->shared[prefix] = g->quick[a][v];
        group[prefix] = level.next[v];
        side[prefix] = parent.next[v];
        grand[prefix] = ancestor.next[v];
        prefix = 2 * prefix + v;
    }
    return (uint8_t)prefix;
}

static uint8_t guard_bits(coder *c, prediction *p, unsigned parent_id, unsigned depth, unsigned value)
{
    guard_history *g = &p->extra.short_op.history;
    uint8_t *group = g->group[depth >> 3], *side = p->test.compact.side[parent_id];
    unsigned prefix = 1;
    for (unsigned i = 7; i-- > 0;) {
        uint8_t a = g->shared[prefix], b = group[prefix], d = side[prefix];
        unsigned j = 2 * prefix;
        int left = g->log2[g->mass[j] & 255u], right = g->log2[g->mass[j + 1] & 255u];
        int ratio = left - right;
        int penalty = c->constrained ? -24 * UNIT : -6 * UNIT;
        int discount = mass_discount(g, j, left, penalty) - mass_discount(g, j + 1, right, penalty);
        int score = c->constrained ? 9 * ratio + 14 * discount : 10 * ratio + 16 * discount;
        int16_t *w = g->correction[prefix];
        int common = g->state[a].local, level = g->state[b].local, parent = g->state[d].local;
        int balance = 0;
        /* Each prefix gets its own blend of the shared, depth and
           parent counts. The last two terms correct for the relative
           masses and for any remaining tendency toward one side. */
        if (c->calibrated) {
            balance = 4 * ratio;
            score += (w[0] * common + w[1] * level + w[2] * parent +
                      w[3] * balance + w[4] * 128) / 512;
        } else {
            unsigned base = mix(p, mix(p, p->split[g->raw[a]], g->raw[b], 24), g->raw[d], 16);
            score += 8 * g->odds[base] + g->bias[a] + level + parent;
        }
        unsigned split = from_odds(g->split, score);
        unsigned v = code_bit(c, split, (value >> i) & 1u);
        if (c->calibrated) {
            int error = (int)((1u - v) * SCALE) - (int)split;
            update_weights(w, common, level, parent, balance, error);
        }
        g->shared[prefix] = g->state[a].next[v];
        group[prefix] = g->state[b].next[v];
        side[prefix] = g->state[d].next[v];
        prefix = 2 * prefix + v;
    }
    return (uint8_t)prefix;
}

/* All test opcodes have the high bit set. In branch mode only the
   remaining seven bits need coding. The unused half of the byte table
   holds the yes-side counts. Keep a second half-table for the no side. */
static bool opcode(coder *c, prediction *p, clarus_tree_streams *s,
                   unsigned parent, unsigned depth, uint8_t *op)
{
    unsigned id = parent & 127u;
    counts *base = p->test.wide[id];

    if (!c->branch)
        return field(c, base, NULL, s, TREE_OP, op) && *op >= 128 && (s->compact || *op < 224);
    if (!s->size[TREE_OP])
        return false;
    uint8_t *v = s->data[TREE_OP]++;
    s->size[TREE_OP]--;
    if (!c->src && (*v < 128 || (!s->compact && *v >= 224)))
        return false;
    if (c->outer_guard) {
        *op = outer_bits(c, p, parent, depth, c->src ? 0 : *v);
    } else if (c->discount) {
        *op = guard_bits(c, p, parent, depth, c->src ? 0 : *v);
    } else {
        counts *side = parent & 128u ? base + 128 : c->by_depth ? base : p->extra.right[id];

        /* Keep side specific to this condition. Pool the base counts for
           guards at similar depths, which often test the same features. */
        if (c->by_depth)
            base = p->extra.short_op.group[depth >> 3];
        *op = (uint8_t)(128u | symbol(c, base, side, c->pooled ? p->op : NULL,
                                      7, c->src ? 0 : *v));
    }
    if (c->src)
        *v = *op;
    return !c->failed && (s->compact || *op < 224);
}

static unsigned leaf_size(uint8_t tag)
{
    return tag < SHORT_LEAVES ? 1 : tag < 125 ? 2 : tag < 127 ? 3 : 5;
}

/* The one- and two-byte forms are canonical for [0, SMALL_LIMIT).
   A step rule can therefore reproduce the bytes as well as the value.
   A step on a record leaf refers to its index, not a physical quantity. */
static int small_value(const uint8_t *v)
{
    return v[0] < SHORT_LEAVES ? v[0] : SHORT_LEAVES + (v[0] - SHORT_LEAVES) * 256 + v[1];
}

static bool new_leaf(coder *c, prediction *p, clarus_tree_streams *s, unsigned parent)
{
    uint8_t tag, unused;
    unsigned code = 0;

    if (p->recent[0][0] < 125) {
        int x = small_value(p->recent[0]);

#ifdef CLARUS_HOST_TOOL
        if (!c->src && *s->data[TREE_LEAF] < 125) {
            int d = small_value(s->data[TREE_LEAF]) - x;
            unsigned distance = (unsigned)abs(d);

            if (c->frequency)
                c->frequency[distance]++;
            for (unsigned i = 0; i < c->nstep; i++) {
                if (distance == c->step[i]) {
                    code = 2u * (i + 1u) + (d < 0);
                    break;
                }
            }
        }
#endif
        if (c->nstep)
            code = symbol(c, p->change, c->branch ? p->delta[parent] : NULL, NULL, 5, code);
        if (c->failed)
            return false;
        if (code) {
            unsigned i = (code >> 1) - 1u;

            if (i >= c->nstep)
                return false;
            int y = x + ((code & 1u) ? -(int)c->step[i] : (int)c->step[i]);
            unsigned n = y < SHORT_LEAVES ? 1u : 2u;

            if (y < 0 || y >= SMALL_LIMIT || n > s->size[TREE_LEAF])
                return false;
            if (c->src) {
                uint8_t *v = s->data[TREE_LEAF];

                if (n == 1) {
                    v[0] = (uint8_t)y;
                } else {
                    v[0] = (uint8_t)(SHORT_LEAVES + ((y - SHORT_LEAVES) >> 8));
                    v[1] = (uint8_t)(y - SHORT_LEAVES);
                }
            }
            s->data[TREE_LEAF] += n;
            s->size[TREE_LEAF] -= n;
            return true;
        }
    }

    if (!field(c, p->byte[FIRST], NULL, s, TREE_LEAF, &tag) || tag >= 128)
        return false;
    for (unsigned j = 1; j < leaf_size(tag); j++)
        if (!field(c, p->byte[TAIL + tag - SHORT_LEAVES], c->compact ? p->literal : NULL,
                   s, TREE_LEAF, &unused))
            return false;
    return true;
}

/* Positions zero, one and a miss account for most answers. Code
   each of them in two decisions. Split the remaining positions
   into runs of two, four and eight, then halve each run. Each
   possible boundary separates the positions in exactly one step. */
static unsigned popular_rank(coder *c, prediction *p, counts *base, counts *local,
                             unsigned history, unsigned rank)
{
    answer_history *a = &p->answers.longer;
    const guard_history *g = &p->extra.short_op.history;
    const int16_t *odds = p->split + ODDS_BASE;
    unsigned lo = 0, hi = RECENT + 1;
    /* Each hit count is at most 15. Multiplying eight little-endian
       bytes by the repeated 1 sums every prefix in parallel. Carry the
       last sum into the next eight. All prefixes, the miss weight and
       one prior observation fit in a byte, so adjacent sums never mix. */
    _Static_assert(RECENT % 8 == 0 && RECENT * 15 + 4 + 1 <= UINT8_MAX, "rank prefix sums");
    uint8_t sum[RECENT + 2];
    sum[0] = 0;
    for (unsigned j = 0; j < RECENT; j += 8) {
        uint64_t part;
        memcpy(&part, a->hits + j, sizeof part);
        part = (part + sum[j]) * UINT64_C(0x0101010101010101);
        memcpy(sum + j + 1, &part, sizeof part);
    }
    sum[RECENT + 1] = (uint8_t)(sum[RECENT] + (c->parent_rank ? 1 : 4));
    while (hi > lo + 1) {
        unsigned mid = hi == RECENT + 1 ? (lo ? RECENT : 2) :
                       lo && lo * 2 < hi ? lo * 2 : (lo + hi) / 2;
        unsigned k = mid - 1;
        counts shared = p->list[k], side = base[k], context = local[k];

        /* Weigh the same recent positions by usage as well as by
           distance. Counts travel with their answers to the front. */
        unsigned left = 1u + sum[mid] - sum[lo], right = 1u + sum[hi] - sum[mid];
        int balance = g->log2[left] - g->log2[right];
        unsigned v;
        if (c->parent_rank) {
            const int8_t *w = rank_weights[history & 7u][rank_group[k]];
            int score = w[0] * odds[shared] + w[1] * odds[side] + w[2] * odds[context] +
                        w[3] * balance + w[4] * UNIT;
            v = code_bit(c, from_odds(g->split, score), rank >= mid);
#ifdef CLARUS_OBSERVE_RANK
            CLARUS_OBSERVE_RANK(history & 7u, rank_group[k], odds[shared], odds[side],
                                odds[context], balance, v);
#endif
        } else {
            /* The original popularity stream adapts its blend at
               each split and uses span for the local counts. */
            unsigned mix1 = mix(p, p->split[shared], side, 8);
            unsigned blend = mix(p, mix1, context, 48);
            int16_t *w = a->correction[history & 3u][k];
            int common = 4 * odds[shared], recent = 4 * odds[side], nearby = 4 * odds[context];
            int score = 16 * g->odds[blend] + (w[0] * common + w[1] * recent + w[2] * nearby +
                        w[3] * (4 * balance) + w[4] * 128) / 512;
            unsigned split = from_odds(g->split, score);
            v = code_bit(c, split, rank >= mid);
            int error = (int)((1u - v) * SCALE) - (int)split;
            update_weights(w, common, recent, nearby, 4 * balance, error);
        }
        p->list[k] = p->next[v][shared];
        base[k] = p->next[v][side];
        local[k] = p->next[v][context];
        if (v)
            lo = mid;
        else
            hi = mid;
    }

    unsigned hits = lo < RECENT ? a->hits[lo] : 0;
    if (lo == 1)
        a->hits[1] = a->hits[0];
    else if (lo > 1)
        memmove(a->hits + 1, a->hits, lo < RECENT ? lo : RECENT - 1);
    a->hits[0] = (uint8_t)(hits < 15 ? hits + 1 : 15);
    if ((a->clock++ & 15u) == 0)
        for (unsigned i = 0; i < RECENT; i++)
            a->hits[i] >>= 1;
    return lo;
}

/* A repeated pair often alternates ranks zero and one. Remember the
   last two ranks and whether the preceding condition was short. One
   bit selects the older list. A hit in the first list takes four more
   bits, so each context needs only 16 counters. */
static unsigned recent_rank(coder *c, prediction *p, unsigned last, unsigned history,
                            unsigned span, unsigned rank, unsigned parent)
{
    answer_history *a = &p->answers.longer;
    unsigned prior = a->prior;
    unsigned group = prior < 2 ? prior : prior == RECENT ? 2 : 3;
    unsigned pos = (prior < 4 ? prior : 4) * 8 + (span < 7 ? span : 7);
    counts *local = a->reuse[pos];
    counts *base = p->rank[(history & 3u) + 4 * (group >> 1)][last] + 16 * (group & 1u);

    a->prior = last;
    if (c->parent_rank)
        local = p->test.compact.enclosing[parent & 127u][history & 3u];
    if (c->popular)
        return popular_rank(c, p, base, local, history, rank);
    if (bit(c, base, local, p->list, 8, 48, rank == RECENT))
        return RECENT;
    unsigned prefix = 1;
    for (unsigned j = 4; j-- > 0;)
        prefix = 2 * prefix + bit(c, base + prefix, local + prefix, p->list + prefix,
                                  8, 48, (rank >> j) & 1u);
    return prefix - RECENT;
}

/* The second list holds the most recent evictions from the first.
   It moves only on a miss in the first list. A miss in both still
   uses the same literal and signed step rules. */
static bool older_answer(coder *c, prediction *p, clarus_tree_streams *s,
                         unsigned history, unsigned parent)
{
    answer_history *a = &p->answers.longer;
    unsigned slot = 0, group = a->last + 4 * (history & 3u);
#ifdef CLARUS_HOST_TOOL
    if (!c->src) {
        const uint8_t *v = s->data[TREE_LEAF];
        unsigned n = leaf_size(*v);
        while (slot < OLDER && memcmp(a->old[slot], v, n) != 0)
            slot++;
    }
#endif
    if (bit(c, &a->miss, &a->extra[group], NULL, 0, 16, slot == OLDER)) {
        if (!new_leaf(c, p, s, parent))
            return false;
        a->last = 0;
        slot = OLDER - 1;
    } else {
        unsigned prefix = 1;
        for (unsigned i = 6; i-- > 0;)
            prefix = 2 * prefix + bit(c, a->position + prefix, a->bin[group] + prefix,
                                      NULL, 0, 32, (slot >> i) & 1u);
        slot = prefix - OLDER;
        unsigned n = leaf_size(a->old[slot][0]);
        if (c->failed || n > s->size[TREE_LEAF])
            return false;
        if (c->src)
            memcpy(s->data[TREE_LEAF], a->old[slot], n);
        s->data[TREE_LEAF] += n;
        s->size[TREE_LEAF] -= n;
        a->last = slot < 16 ? 1 : 2;
    }
    memmove(a->old + 1, a->old, slot * sizeof a->old[0]);
    memcpy(a->old[0], p->recent[RECENT - 1], sizeof a->old[0]);
    return !c->failed;
}

static bool leaf(coder *c, prediction *p, clarus_tree_streams *s, unsigned *last,
                 unsigned history, unsigned parent, unsigned run, unsigned span)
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
        if (s->target_pairs && *v == TREE_MIDPOINT)
            rank = RECENT + 1;
        while (rank < RECENT && memcmp(p->recent[rank], v, n) != 0)
            rank++;
    }
#endif
    if (c->longer)
        rank = recent_rank(c, p, *last, history, span, rank, parent);
    else
        rank = symbol(c, p->rank[c->compact ? history & 3u : c->use_rules ? history & 7u : 0][*last],
                      c->branch ? p->answers.reuse[(c->by_depth ? run : parent) & 127u] : NULL,
                      c->pooled ? p->list : NULL, 5, rank);
#if defined(CLARUS_PROCEDURAL) || defined(CLARUS_HOST_TOOL)
    /* The midpoint instruction has its own rank. Keep it out of the
       recent list so ordinary leaf predictions retain their context. */
    if (rank == RECENT + 1 && s->target_pairs && !c->failed && left >= 2) {
        v[0] = TREE_MIDPOINT;
        v[1] = 0;
        s->data[TREE_LEAF] += 2;
        s->size[TREE_LEAF] -= 2;
        return true;
    }
#endif
    if (rank > RECENT || c->failed)
        return false;
    *last = c->compact || rank < 5 ? rank : 5;
    if (rank == RECENT) {
        if (!(c->longer ? older_answer(c, p, s, history, parent) : new_leaf(c, p, s, parent)))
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
    if (rank) {
        memmove(p->recent + 1, p->recent, rank * sizeof p->recent[0]);
        memcpy(p->recent[0], v, leaf_size(*v));
    }
    return true;
}

/* Reuse the instruction scratch space after the last column. A shared
   bitmap omits unused categories. Within a mask the fraction of earlier
   members and the last six bits both predict the next membership. */
static bool direct_masks(coder *c, prediction *p, const clarus_tree_streams *s)
{
    uint8_t active[8] = { 0 }, columns[64];
    unsigned n = 0, width = s->slim ? 6u : 8u;
    if (!c->compact || (c->src ? !s->mask_dst : !s->mask_src))
        return false;
    memset(p->test.wide, 0, 64 * sizeof p->test.wide[0]);
    if (s->mask_bits) {
        /* The header supplies the active width. The category map is
           stored once with the other feature maps. */
        n = s->mask_bits;
        if (n > 63 || s->mask_count > (UINT32_MAX - 7u) / n)
            return false;
        for (unsigned j = 0; j < n; j++)
            columns[j] = (uint8_t)j;
        if (c->src)
            memset(s->mask_dst, 0, (s->mask_count * n + 7u) / 8u);
    } else {
        if (!c->src) {
            for (uint32_t i = 0; i < s->mask_count; i++)
                for (unsigned j = 0; j < width; j++)
                    active[j] |= s->mask_src[(size_t)i * width + j];
        }
        for (unsigned j = 0; j < 8u * width; j++) {
            unsigned value = (active[j / 8] >> (j % 8)) & 1u;
            if (bit(c, &p->test.wide[j][255], NULL, NULL, 0, 0, value))
                columns[n++] = (uint8_t)j;
        }
        if (c->failed)
            return false;
    }
    for (uint32_t i = 0; i < s->mask_count; i++) {
        unsigned ones = 0, history = 0, start = i * s->mask_bits;
        size_t off = s->mask_bits ? start / 8u : (size_t)i * width;
        if (c->src && !s->mask_bits)
            memset(s->mask_dst + off, 0, width);
        for (unsigned j = 0; j < n; j++) {
            unsigned col = (start & 7u) + columns[j], shift = col % 8;
            size_t pos = off + col / 8;
            unsigned value = c->src ? 0u : (s->mask_src[pos] >> shift) & 1u;
            /* Exact floor(16 * ones / (j + 2)). Rounding the reciprocal
               up adds at most 63/32768, below the smallest gap 1/65. */
            unsigned density = (ones * (p->reciprocal[j + 2u] + 1u)) >> 15;
            counts *base = p->test.wide[j];
            unsigned v = bit(c, base + 1 + (density < 7 ? density : 7),
                             base + 9 + (history & 63u), base, 12, 12, value);
            if (c->src)
                s->mask_dst[pos] |= (uint8_t)(v << shift);
            history = (history << 1) | v;
            ones += v;
        }
        if (c->failed)
            return false;
    }
    return true;
}

/* A mask is introduced by an IN guard with argument 127. Earlier
   guards on this feature often rule out entire groups of sounds.
   A single exception bit retains any members outside that group.
   The extended set context also uses the short IN tests in INT. */
static uint64_t read_mask(const uint8_t *src, unsigned width, unsigned id)
{
    uint64_t mask = 0;
    unsigned start = id * width;
    for (unsigned j = 0; j < width;) {
        unsigned bit = start + j, shift = bit % 8;
        mask |= (uint64_t)(src[bit / 8] >> shift) << j;
        j += 8 - shift;
    }
    return mask & (UINT64_MAX >> (64 - width));
}

/* A comparison can make others on the same feature redundant. Discount
   their codes on this side of the condition, without ruling them out.
   The seven ordinary tags have known features but variable arguments.
   Only short tests have a known threshold or set. */
static unsigned guard_feature(const uint8_t *dict, unsigned id)
{
    if (id < SHORT_TAG)
        return (id & 7u) == 7u ? 256u : dict[id];
    return dict[SHORT_TAG + 4 * (id - SHORT_TAG)];
}

static unsigned guard_arg(const uint8_t *test)
{
    return test[2] | ((unsigned)test[3] << 8);
}

static bool implied(const uint8_t *dict, const uint8_t *masks, unsigned width,
                    unsigned op, unsigned other)
{
    unsigned id = op & 127u;
    bool yes = (op & 128u) != 0;
    if (id == other || guard_feature(dict, id) != guard_feature(dict, other))
        return false;
    if (id < SHORT_TAG)
        return yes && id >= 16u && (id & 7u) != 7u;
    const uint8_t *a = dict + SHORT_TAG + 4 * (id - SHORT_TAG);
    if (a[1] == 3) /* equality fixes the entire feature */
        return yes;
    if (other < SHORT_TAG)
        return false;
    const uint8_t *b = dict + SHORT_TAG + 4 * (other - SHORT_TAG);
    if (a[1] == 2 && (b[1] == 2 || b[1] == 3)) {
        /* Bias signed thresholds into unsigned order. x >= t can
           still satisfy x == t, unlike x < t. */
        unsigned x = guard_arg(a) ^ 32768u, y = guard_arg(b) ^ 32768u;
        return yes ? x <= y : (b[1] == 2 ? x >= y : x > y);
    }
    if (a[1] == 1 && b[1] == 1 && masks && guard_arg(a) < HOT_MASKS && guard_arg(b) < HOT_MASKS) {
        uint64_t x = read_mask(masks, width, guard_arg(a));
        uint64_t y = read_mask(masks, width, guard_arg(b));
        return yes ? !(x & y) || !(x & ~y) : !(y & ~x);
    }
    return false;
}

/* Cache both sides once per section. The fixed budget fits the spare
   space alongside the ending counts. A full cache just stops adding
   discounts. The stream still represents every comparison. */
static void prepare_limits(guard_limits *limits, const uint8_t *dict, const uint8_t *masks, unsigned width)
{
    unsigned n = 0;
    for (unsigned op = 0; op < 256; op++) {
        limits->start[op] = (uint16_t)n;
        for (unsigned j = 0; j < 128 && n < sizeof limits->skip; j++)
            if (implied(dict, masks, width, op, j))
                limits->skip[n++] = (uint8_t)(128 + j);
    }
    limits->start[256] = (uint16_t)n;
}

static void suppress_guard(guard_history *g, unsigned op)
{
    unsigned mass = g->mass[op] & 0xff00u;
    if (!mass)
        return;
    g->changed[g->used++] = (uint8_t)op;
    change_mass(g->mass, op, (uint16_t)-mass);
}

static void apply_limits(prediction *p, unsigned op)
{
    const guard_limits *limits = &p->endings.path.limits;
    guard_history *g = &p->extra.short_op.history;
    for (unsigned j = limits->start[op]; j < limits->start[op + 1]; j++)
        suppress_guard(g, limits->skip[j]);
}

/* Index of the first sound in a nonempty set. */
static inline unsigned first_sound(uint64_t bits)
{
#if defined(__GNUC__) || defined(__clang__)
    return (unsigned)__builtin_ctzll(bits);
#else
    unsigned n = 0;
    while (!(bits & 1u)) {
        bits >>= 1;
        n++;
    }
    return n;
#endif
}

static uint64_t next_mask(coder *c, prediction *p, const clarus_tree_streams *s, uint64_t allowed)
{
    operand_history *m = &p->extra.short_op.operands;
    unsigned start = m->index * m->width;
    uint64_t mask = c->src ? 0 : read_mask(s->mask_src, m->width, m->index);
    unsigned ones = 0, history = 0, n = 0;

    m->index++;
    if (allowed != UINT64_MAX && bit(c, &m->exception, NULL, NULL, 0, 0, (mask & ~allowed) != 0))
        allowed = UINT64_MAX;
    uint64_t bits = allowed & (UINT64_MAX >> (64 - m->width));
    unsigned active = 0;
    if (c->set_context)
        active = clarus_count_ones((uint32_t)bits) + clarus_count_ones((uint32_t)(bits >> 32));
    while (bits) {
        unsigned j = first_sound(bits);
        bits &= bits - 1;
        counts *base = m->column[j];
        counts *density = base + 1 + p->extra.short_op.density[n][ones];
        counts *recent = base + 9 + (history & 15u);
        /* A group with few members and few positions left is more
           likely to include this sound. Share those counts across
           positions in the 64 slots otherwise used as column priors. */
        counts *prior = base;
        if (c->set_context) {
            unsigned left = --active;
            unsigned key = (history & 1u) * 32u + (ones < 3 ? ones : 3) * 8u + (left < 7 ? left : 7);
            prior = m->column[key];
        }
        unsigned value = (unsigned)(mask >> j) & 1u;
        unsigned v = c->set_context ? bit(c, density, recent, prior, 8, 24, value)
                                    : bit(c, density, recent, prior, 4, 16, value);
        if (c->src)
            mask |= (uint64_t)v << j;
        ones += v;
        history = (history << 1) | v;
        n++;
    }
    if (c->src) {
        /* Masks arrive in index order. Only the first byte can
           contain bits from a previous mask. The last byte has
           zeroes above this mask until the next one is decoded. */
        uint8_t *dst = s->mask_dst + start / 8;
        unsigned shift = start % 8;
        *dst++ |= (uint8_t)(mask << shift);
        for (unsigned j = 8 - shift; j < m->width; j += 8)
            *dst++ = (uint8_t)(mask >> j);
    }
    return mask;
}

static bool remember_mask(coder *c, prediction *p, const clarus_tree_streams *s,
                          unsigned depth, unsigned feature, uint32_t arg)
{
    operand_history *m = &p->extra.short_op.operands;
    unsigned pos = depth - 1;
    m->feature[pos] = (uint16_t)feature;
    if (arg == HOT_MASKS) {
        if (m->index >= s->mask_count)
            return false;
        uint64_t allowed = UINT64_MAX;
        for (unsigned i = 0; i < pos; i++) {
            unsigned parent = p->path[ANCESTORS + i].op;
            unsigned tag = parent & 127u;
            uint64_t mask;
            if (tag < 8 && m->feature[i] == feature) {
                mask = m->bits[i];
            } else if (c->set_context && tag >= SHORT_TAG) {
                /* Match the short test's feature against the mapped
                   slot or the original extended feature number. */
                unsigned id = feature < 7 ? s->guards[feature] : feature - 7;
                const uint8_t *test = s->guards + SHORT_TAG + 4 * (tag - SHORT_TAG);
                if (test[0] != id || test[1] != 1 || guard_arg(test) >= HOT_MASKS)
                    continue;
                mask = read_mask(c->src ? s->mask_dst : s->mask_src, m->width, guard_arg(test));
            } else {
                continue;
            }
            allowed &= (parent & 128u) ? mask : ~mask;
        }
        m->bits[pos] = next_mask(c, p, s, allowed);
    } else {
        unsigned id = arg > HOT_MASKS ? arg - 1 : arg;
        if (id >= m->index)
            return false;
        m->bits[pos] = read_mask(c->src ? s->mask_dst : s->mask_src, m->width, id);
    }
    return !c->failed;
}

/* A repeated x < t is usually stricter than its enclosing bound.
   Store the gap toward the available side. Arithmetic is modulo 2^32
   so a redundant test, a reversed bound or even INT32_MIN after
   INT32_MAX still reconstructs exactly. An LT and an IN can never
   occupy the same depth, so share their saved values. */
static bool threshold(coder *c, prediction *p, clarus_tree_streams *s,
                      unsigned depth, unsigned feature)
{
    operand_history *m = &p->extra.short_op.operands;
    unsigned pos = depth - 1, group = ARG + 128;
    uint32_t bound = 0, coded = 0;
    bool upper = false;

    for (unsigned i = pos; i-- > 0;) {
        unsigned op = p->path[ANCESTORS + i].op;
        if (((op & 127u) >> (s->dense ? 3 : 5)) == 1 && m->feature[i] == feature) {
            group += 64;
            bound = (uint32_t)m->bits[i];
            upper = (op & 128u) != 0;
            break;
        }
    }

    uint8_t *dst = s->data[TREE_LT];
    size_t left = s->size[TREE_LT];
#ifdef CLARUS_HOST_TOOL
    if (!c->src) {
        uint32_t arg = 0;
        for (unsigned j = 0; ; j += 7) {
            if (j / 7 >= left)
                return false;
            uint8_t b = dst[j / 7];
            if (j == 28 && b > 15)
                return false;
            arg |= (uint32_t)(b & 127u) << j;
            if (b < 128)
                break;
        }
        uint32_t value = (arg >> 1) ^ (0u - (arg & 1u));
        uint32_t delta = upper ? bound - value : value - bound;
        coded = (delta << 1) ^ (0u - (delta >> 31));
    }
#endif
    /* Both the literal and the gap have 56 initial contexts and
       eight for later bytes. They share the first-byte prior. */
    uint32_t gap = 0;
    unsigned context = group + feature % 56u;
    for (unsigned shift = 0; ; shift += 7) {
        uint8_t b = (uint8_t)((coded & 127u) | (coded >= 128 ? 128u : 0u));
        b = symbol(c, p->byte[context], NULL, shift ? NULL : p->argument[1], 8, b);
        if (c->failed || (shift == 28 && b > 15) || (shift && !b))
            return false;
        gap |= (uint32_t)(b & 127u) << shift;
        if (b < 128)
            break;
        coded >>= 7;
        context = group + 56 + (feature & 7u);
    }
    uint32_t delta = (gap >> 1) ^ (0u - (gap & 1u));
    uint32_t value = upper ? bound - delta : bound + delta;
    m->bits[pos] = value;
    m->feature[pos] = (uint16_t)feature;
    uint32_t arg = (value << 1) ^ (0u - (value >> 31));
    do {
        if (!left)
            return false;
        uint8_t b = (uint8_t)((arg & 127u) | (arg >= 128 ? 128u : 0u));
        if (c->src)
            *dst = b;
        else if (*dst != b)
            return false;
        dst++;
        left--;
        arg >>= 7;
    } while (arg);
    s->data[TREE_LT] = dst;
    s->size[TREE_LT] = left;
    return true;
}

/* A test on the edge of a condition often ends the rule there,
   especially on one side of particular enclosing tests. Blend the
   three nearest such counts with the recent shape and depth. Remove
   part of the common trend, which enters through every count. */
static unsigned shape_bit(coder *c, prediction *p, unsigned depth, unsigned history,
                          unsigned parent, unsigned value)
{
    shape_history *h = &p->endings.path;
    const guard_history *g = &p->extra.short_op.history;
    const int16_t *odds = p->split + ODDS_BASE;
    counts *recent = &p->shape[history], *level = &h->levels[depth];
    counts *first = &h->nearest[0][parent];
    counts *second = &h->nearest[1][ancestor_op(p, depth, 2)];
    counts *third = &h->nearest[2][ancestor_op(p, depth, 3)];
    counts *group = &h->group[depth < 28 ? depth >> 2 : 7][parent];
    int score = 7 * odds[*recent] + 6 * (odds[*first] + odds[*second]) +
                4 * (odds[*third] + odds[*level] + odds[*group] - 3 * odds[h->overall]);
    unsigned end = code_bit(c, from_odds(g->split, score), value);
    const counts *next = p->next[end];

    *recent = next[*recent];
    *first = next[*first];
    *second = next[*second];
    *third = next[*third];
    *level = next[*level];
    *group = next[*group];
    h->overall = next[h->overall];
    return end;
}

/* Bit 7 distinguishes the first side of a guard from the second. Link
   the pending sides by depth so one answer can close any number of
   guards. Frame zero also resumes at zero for successive roots. */
static bool walk(coder *c, prediction *p, clarus_tree_streams *s)
{
    guard_frame *stack = p->path + ANCESTORS - 1;
    unsigned depth = 0, pending = 0, last = 0, run = 0;
    uint8_t history = 0;

    if (s->size[TREE_SHAPE] != s->nodes / 8u + (s->nodes % 8u != 0))
        return false;
    if (c->src && s->nodes)
        memset(s->data[TREE_SHAPE], 0, s->size[TREE_SHAPE]);
    if (c->scoped) {
        operand_history *m = &p->extra.short_op.operands;
        m->width = s->mask_bits ? s->mask_bits : s->slim ? 48u : 64u;
        if (!c->discount || s->mask_count <= HOT_MASKS || s->mask_bits > 63 ||
            s->mask_count > (UINT32_MAX - 7u) / m->width ||
            (c->src ? !s->mask_dst : !s->mask_src))
            return false;
        if (c->src)
            memset(s->mask_dst, 0, (m->width * s->mask_count + 7u) / 8u);
        while (m->index < HOT_MASKS && !c->failed)
            (void)next_mask(c, p, s, UINT64_MAX);
        if (c->failed)
            return false;
    }
    if (c->constrained) {
        const uint8_t *masks = c->scoped ? (c->src ? s->mask_dst : s->mask_src) : NULL;
        prepare_limits(&p->endings.path.limits, s->guards, masks, p->extra.short_op.operands.width);
    }
    for (uint32_t i = 0; i < s->nodes; i++) {
        uint8_t *byte = s->data[TREE_SHAPE] + i / 8u;
        unsigned shift = 7u - i % 8u;
        unsigned parent = stack[depth].op;
        unsigned value = (*byte >> shift) & 1u, end;

        if (c->shape_context) {
            end = shape_bit(c, p, depth, history, parent, value);
        } else {
            counts *local = c->branch ? &p->endings.end[parent][history & 15u] : NULL;
            counts *prior = c->pooled ? &p->ending[history & 15u] : NULL;
            /* Combine the nearest guard with the surrounding condition.
               The saved high bit distinguishes the two sides of each. */
            if (c->by_depth)
                prior = &p->ending[ancestor_op(p, depth, 2)];
            unsigned weight = c->by_depth ? 24u : c->compact ? 8u : 4u;
            end = bit(c, &p->shape[history], local, prior, weight, 16u, value);
        }

        if (c->failed)
            return false;
        if (c->src)
            *byte |= (uint8_t)(end << shift);
        history = (uint8_t)((history << 1) | end);
        if (end) {
            /* The first answer after a guard has a different reuse
               pattern from the answers that follow it. */
            unsigned span = c->longer && depth ? (i - p->answers.longer.start[depth - 1]) / 2u : 0;
            if (!leaf(c, p, s, &last, (unsigned)history >> 1, parent, run++, span))
                return false;
            depth = pending;
            stack[depth].op &= 127u;
            pending = stack[depth].resume;
        } else {
            uint8_t op, feat, arg;

            /* Only opcodes use the discounts. Restore once after the
               whole run of answers, before applying the next limits. */
            if (run && c->discount)
                restore_guards(&p->extra.short_op.history, depth);
            if (depth && c->constrained)
                apply_limits(p, parent);
            if (depth == DEPTH || !opcode(c, p, s, parent, depth, &op))
                return false;
            run = 0;
            if (c->discount) {
                guard_history *g = &p->extra.short_op.history;
                open_guard(g, op);
                /* Keep this guard on both sides. Additional limits
                   apply only when we enter a test on one side. */
                g->mark[depth] = (uint8_t)g->used;
            }
            if (c->longer)
                p->answers.longer.start[depth] = i;
            depth++;
            stack[depth].op = op;
            stack[depth].resume = (uint8_t)pending;
            pending = depth;
            unsigned shift_op = s->dense ? 3u : 5u;
            unsigned type = (op - 128u) >> shift_op;

            /* A common guard has no feature extension or argument. */
            if (type >= 3u)
                continue;
            unsigned mask = (1u << shift_op) - 1u;
            feat = (uint8_t)(op & mask);
            if (feat == mask && !field(c, p->byte[EXT + type], NULL, s, TREE_OP, &feat))
                return false;
            unsigned field_id = feat + ((op & mask) == mask ? mask : 0u);
            if (c->relative && type == 1) {
                if (!threshold(c, p, s, depth, field_id))
                    return false;
                continue;
            }
            unsigned key = c->relative ? field_id : feat;
            unsigned context = ARG + type * 128u + (key & 127u);
            unsigned tail = MORE + type;

            /* Split the same 128 contexts between the initial and later
               bytes of a test argument. The continuation of a set index
               depends on the feature, even after the first seven bits. */
            if (c->feature_tail) {
                context = ARG + type * 128u + key % 96u;
                tail = ARG + type * 128u + 96u + (key & 31u);
            }

            /* A new mask is common enough for a dedicated bit. Byte
               prefixes start at one, leaving count zero available. */
            if (c->relative && !type) {
                if (!s->size[TREE_IN])
                    return false;
                uint8_t *v = s->data[TREE_IN];
                if (bit(c, p->byte[context], NULL, p->argument[0], 8, 0,
                        !c->src && *v == HOT_MASKS)) {
                    if (c->src)
                        *v = HOT_MASKS;
                    s->data[TREE_IN]++;
                    s->size[TREE_IN]--;
                    if (c->failed || (c->scoped && !remember_mask(c, p, s, depth, field_id, HOT_MASKS)))
                        return false;
                    continue;
                }
            }
            uint32_t set = 0;
            for (unsigned j = 0; ; j++) {
                counts *shared = c->pooled && !j ? p->argument[type] : NULL;

                if (!field(c, p->byte[context], shared, s, TREE_IN + type, &arg) ||
                    (j == 4 && arg > 15) || (c->relative && !type && !j && arg == HOT_MASKS))
                    return false;
                if (c->scoped && !type)
                    set |= (uint32_t)(arg & 127u) << (7 * j);
                if (arg < 128)
                    break;
                context = tail;
            }
            if (c->scoped && !type && !remember_mask(c, p, s, depth, field_id, set))
                return false;
        }
    }
    for (unsigned k = TREE_OP; k < TREE_STREAMS; k++)
        if (s->size[k])
            return false;
    if (depth != 0)
        return false;
    if (c->scoped)
        return p->extra.short_op.operands.index == s->mask_count;
    return !s->mask_count || direct_masks(c, p, s);
}

#ifdef CLARUS_HOST_TOOL
/* The forward pass learns the distributions. rANS encodes those decisions
   in reverse so a forward decoder can learn exactly the same distributions. */
static size_t flush_bits(coder *c, uint8_t *dst, size_t capacity, bool words)
{
    size_t pos = capacity;
    uint32_t x = words ? WORD_BASE : BASE;
    uint32_t limit = (x / SCALE) << (words ? 16 : 8);

    while (c->pos) {
        unsigned step = c->steps[--c->pos];
        uint32_t split = step % SCALE;
        uint32_t freq = step >= SCALE ? SCALE - split : split;

        while (x >= limit * freq) {
            if (pos < (words ? 6u : 5u))
                return 0;
            dst[--pos] = (uint8_t)x;
            if (words)
                dst[--pos] = (uint8_t)(x >> 8);
            x >>= words ? 16 : 8;
        }
        x = (x / freq) * SCALE + x % freq + (step >= SCALE ? split : 0);
    }
    for (unsigned i = 0; i < 4; i++) {
        dst[--pos] = (uint8_t)x;
        x >>= 8;
    }
    return capacity - pos;
}

static size_t encode(clarus_tree_streams streams, uint8_t *dst, size_t capacity,
                     uint32_t *frequency, const clarus_tree_rules *rules)
{
    /* At most eight decisions per input byte plus ten per answer
       (five-bit rank and step, or two misses and a step, or two list
       flags and six position bits). The popularity code uses up to
       seven bits for a hit or two for a miss. A mask can add one bit. */
    uint64_t decisions = (rules ? 10u : 5u) * (uint64_t)streams.nodes;
    /* One bit for each IN and up to four additional bytes per LT. */
    if (rules && rules->relative)
        decisions += streams.size[TREE_IN] + 32u * (uint64_t)streams.size[TREE_LT];
    if (streams.mask_count)
        decisions += 65u * ((uint64_t)streams.mask_count + 1u);
    for (unsigned i = 0; i < TREE_STREAMS; i++)
        decisions += 8u * (uint64_t)streams.size[i];
    if (capacity < 4 || decisions > SIZE_MAX / sizeof(uint16_t))
        return 0;
    coder c = { .size = (size_t)decisions, .frequency = frequency, .compact = streams.compact };

    if (rules) {
        c.use_rules = true;
        c.branch = rules->branch;
        c.by_depth = rules->by_depth;
        c.discount = rules->discount || rules->calibrated || rules->constrained;
        c.scoped = rules->scoped;
        c.longer = rules->longer;
        c.shape_context = rules->shape_context;
        c.relative = rules->relative;
        c.calibrated = rules->calibrated;
        c.outer_guard = rules->outer_guard;
        c.constrained = rules->constrained;
        c.set_context = rules->set_context;
        c.popular = rules->popular;
        c.parent_rank = rules->parent_rank;
        c.pooled = rules->pooled;
        c.feature_tail = rules->feature_tail;
        c.nstep = rules->count;
        memcpy(c.step, rules->step, sizeof c.step);
    }
    prediction *p = new_model(&c);

    if (!p)
        return 0;
    c.steps = malloc(c.size * sizeof *c.steps);
    bool ok = c.steps && walk(&c, p, &streams);

    free(p);
    unsigned flags = (c.shape_context ? SHAPE_CONTEXT : 0u) | (c.relative ? RELATIVE : 0u) |
                     (c.calibrated ? CALIBRATED : 0u) | (c.constrained ? CONSTRAINED : 0u) |
                     (c.set_context ? SET_CONTEXT : 0u) | (c.popular ? POPULAR : 0u) |
                     (c.parent_rank ? PARENT_RANK : 0u) | (c.outer_guard ? OUTER_GUARD : 0u);
    size_t bytes = ok ? flush_bits(&c, dst, capacity, flags != 0) : 0;
    free(c.steps);
    if (!bytes)
        return 0;
    size_t pos = capacity - bytes;
    size_t first = flags ? 3u : 1u;
    size_t header = rules ? first + 2u * c.nstep : 0;

    if (pos < header)
        return 0;
    memmove(dst + header, dst + pos, capacity - pos);
    if (rules) {
        unsigned mode = (c.branch && !c.by_depth ? BRANCH : 0u) |
                        (c.pooled ? POOLED : 0u) | (c.feature_tail ? FEATURE_TAIL : 0u);
        if (c.discount)
            mode = FEATURE_TAIL | (c.feature_tail ? BRANCH : 0u);
        dst[0] = (uint8_t)(128u | mode | c.nstep);
        /* Word streams use the whole 32-bit state. Their extension
           marker carries the flag for masks introduced in scope. */
        if (flags) {
            dst[1] = (uint8_t)flags;
            dst[2] = c.scoped ? SCOPED_EXTENSION : WORD_EXTENSION;
        } else if (c.scoped)
            dst[header] |= 128u;
        for (unsigned i = 0; i < c.nstep; i++) {
            dst[first + i * 2] = (uint8_t)c.step[i];
            dst[first + 1 + i * 2] = (uint8_t)(c.step[i] >> 8);
        }
        if (c.longer)
            dst[first + 1] |= 128u;
    }
    return capacity - pos + header;
}

static unsigned most_common_step(const uint32_t *frequency)
{
    unsigned best = 1;
    for (unsigned i = 2; i < SMALL_LIMIT; i++)
        if (frequency[i] > frequency[best])
            best = i;
    return best;
}

/* Learn the most frequent changes between compact leaves that miss the
   recent list. Keep the candidate only if it pays for its own header. */
size_t clarus_tree_encode(clarus_tree_streams streams, uint8_t *dst, size_t capacity,
                          clarus_tree_rules *rules)
{
    uint32_t *freq = calloc(SMALL_LIMIT, sizeof *freq);
    size_t size = encode(streams, dst, capacity, freq, NULL);

    memset(rules, 0, sizeof *rules);
    rules->original = size;
    if (!size || !freq) {
        free(freq);
        return size;
    }
    while (rules->count < TREE_STEPS) {
        unsigned best = most_common_step(freq);
        if (freq[best] < 8)
            break;
        rules->step[rules->count] = (uint16_t)best;
        rules->hits[rules->count++] = freq[best];
        freq[best] = 0;
    }

    uint8_t *candidate = malloc(size);
    unsigned learned = rules->count;

    rules->count = 0;
    unsigned modes = streams.guard_index ? 6u : streams.indexed ? 4u : 3u;

    if (streams.guard_index && streams.dense && streams.compact && streams.indexed)
        modes += streams.mask_count > HOT_MASKS ? 4u : 2u;
    for (unsigned mode = 0; candidate && mode < modes; mode++) {
        clarus_tree_rules trial = *rules;

        trial.count = learned;
        trial.branch = mode != 0;
        trial.pooled = mode >= 2;
        trial.by_depth = mode >= 4;
        trial.discount = mode >= 6;
        trial.scoped = mode >= 8;
        trial.feature_tail = mode >= 3 && (mode & 1u);
        trial.before_branch = size;
        size_t n = encode(streams, candidate, size, NULL, &trial);

        if (n && n < size) {
            memcpy(dst, candidate, n);
            size = n;
            *rules = trial;
        }
    }
    /* The guard bits are independent of answer history. Reuse the
       winning guard mode. The second list catches some changes that
       used to need steps, so count actual misses again and compare
       the original step table with the single most useful step. */
    if (candidate && rules->count && rules->by_depth && streams.compact && !streams.target_pairs) {
        size_t before = size;
        clarus_tree_rules trial = *rules;
        trial.longer = true;
        memset(freq, 0, SMALL_LIMIT * sizeof *freq);
        for (unsigned pass = 0; pass < 2; pass++) {
            size_t n = encode(streams, candidate, size, pass ? NULL : freq, &trial);
            if (n && n < size) {
                trial.history_saving = before - n;
                for (unsigned i = 0; i < trial.count; i++)
                    trial.hits[i] = freq[trial.step[i]];
                memcpy(dst, candidate, n);
                size = n;
                *rules = trial;
            }
            if (pass)
                break;
            unsigned best = most_common_step(freq);
            if (freq[best] < 8 || (trial.count == 1 && trial.step[0] == best))
                break;
            trial.count = 1;
            trial.step[0] = (uint16_t)best;
        }
    }
    /* Compare each extension on the best complete stream so far,
       including the marker that they share. Keep the earlier guard
       choice for the size report even if calibration adds discounts. */
    if (candidate && rules->count && rules->by_depth && streams.compact) {
        for (unsigned pass = 0; pass < 7; pass++) {
            clarus_tree_rules trial = *rules;
            size_t *saving;
            if (pass == 0) {
                trial.shape_context = true;
                saving = &trial.shape_saving;
            } else if (pass == 1) {
                if (!streams.size[TREE_IN] && !streams.size[TREE_LT])
                    continue;
                trial.relative = true;
                saving = &trial.argument_saving;
            } else if (pass == 2) {
                if (!streams.dense || !streams.indexed)
                    continue;
                trial.calibrated = true;
                saving = &trial.calibration_saving;
            } else if (pass == 3) {
                if (!streams.guards || !streams.dense || !streams.indexed || !trial.shape_context)
                    continue;
                trial.constrained = true;
                saving = &trial.constraint_saving;
            } else if (pass == 4) {
                if (!trial.constrained || !trial.scoped)
                    continue;
                trial.set_context = true;
                saving = &trial.set_saving;
            } else if (pass == 5) {
                if (!trial.longer || !(trial.discount || trial.calibrated || trial.constrained))
                    continue;
                trial.popular = trial.parent_rank = true;
                saving = &trial.rank_saving;
            } else {
                if (!trial.calibrated || !trial.constrained)
                    continue;
                trial.outer_guard = true;
                saving = &trial.outer_saving;
            }
            size_t n = encode(streams, candidate, size, NULL, &trial);
            if (n && n < size) {
                *saving = size - n;
                memcpy(dst, candidate, n);
                size = n;
                *rules = trial;
            }
        }
    }
    free(freq);
    free(candidate);
    return size;
}
#endif

int clarus_tree_decode(clarus_tree_streams streams, const uint8_t *src, size_t length)
{
    coder c = { .src = src, .size = length, .compact = streams.compact, .min_state = BASE };

    if (!src || length < 4)
        return CLARUS_E_DATA;
    if (src[0] & 128u) {
        c.use_rules = true;
        c.branch = (src[0] & BRANCH) != 0;
        c.pooled = (src[0] & POOLED) != 0;
        c.feature_tail = (src[0] & FEATURE_TAIL) != 0;
        /* In guard-indexed sections the unused pooled-only tag selects
           branch prediction with depth groups. Older tags are unchanged. */
        if (streams.guard_index && streams.dense && streams.compact && streams.indexed &&
            c.feature_tail && !c.pooled) {
            /* The two formerly invalid tags select short-guard discounts
               with and without feature-specific continuations. */
            c.feature_tail = c.branch;
            c.discount = c.by_depth = c.branch = c.pooled = true;
        } else if (streams.guard_index && c.pooled && !c.branch) {
            c.by_depth = true;
            c.branch = true;
        }
        if ((c.pooled && !c.branch) || (c.feature_tail && (!streams.indexed || !c.pooled)))
            return CLARUS_E_DATA;
        c.nstep = src[0] & 15u;
        if (c.nstep > TREE_STEPS || length < 5u + c.nstep * 2u)
            return CLARUS_E_DATA;
        c.pos = 1;
        /* The marker cannot be a step, even with the long-list flag.
           Require a step so a headerless state is never misread. */
        if (c.nstep && c.by_depth && streams.compact &&
            src[2] >= EXTENSION && src[2] <= SCOPED_EXTENSION) {
            c.scoped = src[2] == SCOPED_EXTENSION;
            if (!src[1] || length < 7u + c.nstep * 2u ||
                (((src[1] & (CALIBRATED | CONSTRAINED)) || c.scoped) && !c.discount))
                return CLARUS_E_DATA;
            if (src[2] != EXTENSION) {
                /* One mode byte followed by whole words. */
                if (!(length & 1u))
                    return CLARUS_E_DATA;
                c.min_state = WORD_BASE;
            }
            c.shape_context = (src[1] & SHAPE_CONTEXT) != 0;
            c.relative = (src[1] & RELATIVE) != 0;
            c.calibrated = (src[1] & CALIBRATED) != 0;
            c.constrained = (src[1] & CONSTRAINED) != 0;
            c.set_context = (src[1] & SET_CONTEXT) != 0;
            c.popular = (src[1] & POPULAR) != 0;
            c.parent_rank = (src[1] & PARENT_RANK) != 0;
            c.outer_guard = (src[1] & OUTER_GUARD) != 0;
            if (c.outer_guard && (!c.calibrated || !c.constrained))
                return CLARUS_E_DATA;
            if (c.parent_rank && !c.popular)
                return CLARUS_E_DATA;
            if (c.constrained && (!streams.guards || !streams.dense || !c.shape_context))
                return CLARUS_E_DATA;
            c.pos += 2;
        }
        for (unsigned i = 0; i < c.nstep; i++, c.pos += 2) {
            c.step[i] = (uint16_t)(src[c.pos] | ((unsigned)src[c.pos + 1] << 8));
            /* A step fits in 15 bits. Only the first can select a
               second answer list, and only on depth-grouped streams. */
            if (i == 0 && c.by_depth && streams.compact && !streams.target_pairs &&
                (c.step[i] & 0x8000u)) {
                c.longer = true;
                c.step[i] &= 0x7fffu;
            }
            if (!c.step[i] || c.step[i] >= SMALL_LIMIT)
                return CLARUS_E_DATA;
        }
    }
    for (unsigned i = 0; i < 4; i++)
        c.state = (c.state << 8) | src[c.pos++];
    /* Byte streams reserve the high state bit for masks introduced
       with their guards. This requires the guard discounts. */
    if (c.min_state == BASE && (c.state & 0x80000000u)) {
        if (!c.discount)
            return CLARUS_E_DATA;
        c.scoped = true;
        c.state &= 0x7fffffffu;
    }
    if (c.popular && (!c.discount || !c.longer))
        return CLARUS_E_DATA;
    if (c.set_context && (!c.constrained || !c.scoped))
        return CLARUS_E_DATA;
    if (c.state < c.min_state)
        return CLARUS_E_DATA;
    prediction *p = new_model(&c);

    if (!p)
        return CLARUS_E_NOMEM;
    bool ok = walk(&c, p, &streams);

    free(p);
    return ok && c.pos == length && c.state == c.min_state ? CLARUS_E_OK : CLARUS_E_DATA;
}

/* Dictionary columns share the quarter-observation prior. The old
   streams halve their counts after 14 observations. With consecutive
   state numbers we can fit 21 observations in the same byte. */
enum { TAG_LIMIT = 14, DICT_LIMIT = 21, TAG_BITS = 17, TAG_BUCKETS = 1u << TAG_BITS };
_Static_assert((DICT_LIMIT + 1) * (DICT_LIMIT + 2) / 2 <= 256, "dictionary states need one byte");

typedef struct small_counts {
    uint16_t split[2 * BOUND + 1];
    int16_t term[256];
    union {
        uint16_t logs[256];
        uint8_t next[2][256];
    };
} small_counts;

typedef struct column_history {
    small_counts table;
    uint8_t global[256], local[TAG_BUCKETS];
} column_history;

/* Three nonoverlapping tables for the previous tag, the final
   character and the penultimate character. Older streams share one
   table twice the size of the largest. */
enum {
    TAG_PREVIOUS = 14, TAG_LAST = 16, TAG_PENULT = 15,
    LAST_START = 1u << TAG_PREVIOUS,
    PENULT_START = LAST_START + (1u << TAG_LAST),
    TAG_SLOTS = PENULT_START + (1u << TAG_PENULT)
};
_Static_assert(CLARUS_COUNT(tag_weights) == LENGTH_GROUPS, "one set per length group");

typedef struct tag_history {
    small_counts table;
    uint8_t global[256];
    int16_t weights[LENGTH_GROUPS][16][3];
    uint8_t local[];
} tag_history;

static void start_counts(small_counts *p, unsigned limit, int scale)
{
    start_odds(p->logs, p->split, NULL);
    unsigned i = 0;
    for (unsigned n = 0; n <= limit; n++) {
        for (unsigned z = 0; z <= n; z++)
            p->term[i++] = (int16_t)(scale * (p->logs[4 * z + 1] - p->logs[4 * (n - z) + 1]));
    }
    /* The log table is dead once we have the differences. Fill the
       transitions in the same (total, zeros) order as count_state. */
    i = 0;
    for (unsigned n = 0; n <= limit; n++) {
        for (unsigned z = 0; z <= n; z++, i++) {
            for (unsigned v = 0; v <= 1; v++)
                p->next[v][i] = count_state(updated(z, n - z, v, true, limit, 6));
        }
    }
}

static inline unsigned tag_hash(unsigned key)
{
    return key * 2654435761u;
}

static inline unsigned tag_bucket(unsigned key)
{
    return tag_hash(key) >> (32u - TAG_BITS);
}

/* A byte stream starts at or above 2^23, even after removing the
   high flag bit. Two leading zeroes can therefore introduce a full
   32-bit state with word refills and the newer column frequencies. */
static bool open_column(coder *c)
{
    if (c->size < 4)
        return false;
    bool words = !c->src[0] && !c->src[1];
    if (words && (c->size < 6 || (c->size & 1u)))
        return false;
    c->pos = words ? 2 : 0;
    for (unsigned i = 0; i < 4; i++)
        c->state = (c->state << 8) | c->src[c->pos++];
    c->min_state = words ? WORD_BASE : BASE;
    c->extended_column = words || (c->state & 0x80000000u) != 0;
    if (!words)
        c->state &= 0x7fffffffu;
    return c->state >= c->min_state;
}

#ifdef CLARUS_HOST_TOOL
static size_t flush_column(coder *c, uint8_t *dst, size_t capacity)
{
    size_t size = flush_bits(c, dst, capacity, true);
    if (!size || capacity - size < 2)
        return 0;
    memmove(dst + 2, dst + capacity - size, size);
    dst[0] = dst[1] = 0;
    return size + 2;
}
#endif

/* The original tag stream adapts three weights after every bit.
   Its two hashed contexts may alias, so update them in order. */
static unsigned adaptive_tag(coder *c, tag_history *p, unsigned length, unsigned prefix,
                             unsigned context, unsigned ending, unsigned value)
{
    uint8_t *a = &p->global[prefix & 255];
    uint8_t *b = &p->local[tag_bucket(context * 1021u + prefix)];
    uint8_t *d = &p->local[tag_bucket(ending * 1021u + prefix)];
    int x = p->table.term[*a], y = p->table.term[*b], z = p->table.term[*d];
    int16_t *w = p->weights[length - 1][prefix & 15];
    int score = (w[0] * x + w[1] * y + w[2] * z) / 512;
    unsigned split = from_odds(p->table.split, score);
    unsigned v = code_bit(c, split, value);
    int error = (int)((1u - v) * SCALE) - (int)split;
    adjust(w, x, error);
    adjust(w + 1, y, error);
    adjust(w + 2, z, error);
    *a = p->table.next[v][*a];
    *b = p->table.next[v][*b];
    *d = p->table.next[v][*d];
    return v;
}

/* The extended stream uses one set of coefficients per bit position
   and spelling length group. Hash the three keys once per word. */
static bool tag_rows(coder *c, tag_history *p, const clarus_tag_keys *keys,
                     const uint8_t *input, uint8_t *output)
{
    const uint8_t *cursor = keys->data, *end = cursor + keys->size;
    unsigned previous = 0, last = 0;
    uint16_t spelling[SORTED_MAX + 1] = { 0 };
    bool fixed = c->extended_column;
    if (keys->shift > 6)
        return false;
    unsigned mask = (1u << keys->shift) - 1;
    start_counts(&p->table, TAG_LIMIT, fixed ? 1 : 4);
    for (uint32_t row = 0; row < keys->rows; row++) {
        unsigned keep, n;
        const uint8_t *suffix = clarus_front_span(&cursor, end, !(row & mask), last, &keep, &n);
        if (!suffix)
            return false;
        /* Retain the common prefix. Index zero always holds the
           missing penultimate character of a one-character word. */
        if (fixed) {
            for (unsigned j = keep; j < n; j++, suffix += 2)
                spelling[j + 1] = (uint16_t)((suffix[0] << 8) | suffix[1]);
        }
        last = n;
        unsigned length = n < LENGTH_GROUPS ? n : LENGTH_GROUPS;
        unsigned letter = ((unsigned)cursor[-2] << 8) | cursor[-1];
        unsigned context = tag_hash((length * 256u + previous) * 1021u);
        unsigned ending = tag_hash(letter * 1021u);
        unsigned penult = tag_hash(spelling[n - 1] * 1021u);
        unsigned prefix = 1, code = 0, left = 0, level = 0;
        unsigned wanted = 0, shift = 0;
        if (input) {
            unsigned high = input[2 * (size_t)row + 1];
            /* Move the ninth score bit above the tag. Give the
               first two values codes 1 and 01. The rest start
               with 00 followed by a gamma code in 1..254. */
            wanted = (high >> 1) + 128 * (high & 1);
            if (wanted < 2) {
                shift = wanted;
                wanted = 1;
            } else {
                wanted--;
                shift = 2;
                for (unsigned x = wanted; x > 1; x >>= 1)
                    shift += 2;
            }
        }
        do {
            unsigned value = (wanted >> shift) & 1, v;
            if (fixed) {
                unsigned offset = tag_hash(prefix);
                uint8_t *a = &p->global[prefix & 255];
                uint8_t *b = &p->local[(context + offset) >> (32 - TAG_PREVIOUS)];
                uint8_t *d = &p->local[LAST_START + ((ending + offset) >> (32 - TAG_LAST))];
                uint8_t *e = &p->local[PENULT_START + ((penult + offset) >> (32 - TAG_PENULT))];
                const int8_t *w = tag_weights[length - 1][level];
                unsigned ia = *a, ib = *b, id = *d, ie = *e;
                int x = p->table.term[ia], y = p->table.term[ib];
                int z = p->table.term[id], u = p->table.term[ie];
                int score = w[0] * x + w[1] * y + w[2] * z + w[3] * u + w[4] * UNIT;
                v = code_bit(c, from_odds(p->table.split, score), value);
#ifdef CLARUS_OBSERVE_TAG
                CLARUS_OBSERVE_TAG(length - 1, level, x, y, z, u, v);
#endif
                const uint8_t *next = p->table.next[v];
                *a = next[ia];
                *b = next[ib];
                *d = next[id];
                *e = next[ie];
                if (level + 1 < TAG_LEVELS)
                    level++;
            } else {
                unsigned prior = ((length * 64u + keep) * 256u + previous) * 2u;
                unsigned tail = (length * 65536u + letter) * 2u + 1u;
                v = adaptive_tag(c, p, length, prefix, prior, tail, value);
            }
            if (c->failed)
                return false;
            if (shift)
                shift--;
            if (fixed && prefix < 4) {
                if (v) {
                    code = prefix;
                    break;
                }
                prefix *= 2;
                continue;
            }
            prefix = prefix * 2 + v;
            /* In the gamma part the number of leading zeros gives
               the number of bits left after the first one. */
            if (code)
                left--;
            else if (!v && ++left > (fixed ? 7u : 8u))
                return false;
            code = 2 * code + v;
        } while (!code || left);
        if (fixed && prefix >= 4)
            code += 2;
        if (code > 256)
            return false;
        previous = code - 1;
        if (output)
            output[2 * (size_t)row + 1] = (uint8_t)((previous << 1) | (previous >> 7));
    }
    return cursor == end;
}

#ifdef CLARUS_HOST_TOOL
size_t clarus_tags_encode(const clarus_tag_keys *keys, const uint8_t *indices, uint8_t *dst, size_t capacity)
{
    /* Two initial zeros followed by a gamma code of at most 15 bits. */
    if (capacity < 4 || (uint64_t)keys->rows * 17 > SIZE_MAX / sizeof(uint16_t))
        return 0;
    coder c = { .size = (size_t)keys->rows * 17, .extended_column = true };
    c.steps = malloc(c.size * sizeof *c.steps);
    tag_history *p = calloc(1, sizeof *p + TAG_SLOTS);
    size_t size = 0;
    if (p && c.steps && tag_rows(&c, p, keys, indices, NULL))
        size = flush_column(&c, dst, capacity);
    free(p);
    free(c.steps);
    return size;
}
#endif

int clarus_tags_decode(const clarus_tag_keys *keys, uint8_t *indices, const uint8_t *src, size_t length)
{
    coder c = { .size = length, .src = src };
    if (!open_column(&c))
        return CLARUS_E_DATA;
    tag_history *p = calloc(1, sizeof *p + (c.extended_column ? TAG_SLOTS : TAG_BUCKETS));
    if (!p)
        return CLARUS_E_NOMEM;
    bool ok = tag_rows(&c, p, keys, NULL, indices);
    free(p);
    return ok && c.pos == length && c.state == c.min_state ? CLARUS_E_OK : CLARUS_E_DATA;
}

/* An aligned dictionary has two streams of small integers. For each
   reading, how much of the shared spelling needs a new pronunciation?
   For each letter there, which of its recorded sounds do we use?
   Interleave the two, sharing the same count and odds tables as tags. */
struct clarus_letter_stream {
    coder c;
    column_history counts;
    int16_t weights[5][LX_ESCAPE][5];
    uint8_t prior[LX_GRAPHEMES], spelling[LX_GRAPHEMES + 1];
    unsigned shared;
    bool first, reset;
};

int clarus_letter_open(clarus_letter_stream **out, const uint8_t *src, size_t len)
{
    if (len < 4)
        return CLARUS_E_DATA;
    clarus_letter_stream *s = calloc(1, sizeof *s);
    if (!s)
        return CLARUS_E_NOMEM;
    s->c.src = src;
    s->c.size = len;
#ifdef CLARUS_HOST_TOOL
    if (!src) {
        s->c.extended_column = true;
        if (len > SIZE_MAX / sizeof *s->c.steps || !(s->c.steps = malloc(len * sizeof *s->c.steps))) {
            free(s);
            return CLARUS_E_NOMEM;
        }
    } else
#endif
    if (!open_column(&s->c)) {
        free(s);
        return CLARUS_E_DATA;
    }
    s->reset = true;
    bool fixed = s->c.extended_column;
    start_counts(&s->counts.table, fixed ? DICT_LIMIT : TAG_LIMIT, fixed ? 1 : 4);
    *out = s;
    return CLARUS_E_OK;
}

void clarus_letter_close(clarus_letter_stream *s)
{
#ifdef CLARUS_HOST_TOOL
    if (s)
        free(s->c.steps);
#endif
    free(s);
}

bool clarus_letter_done(const clarus_letter_stream *s)
{
    return !s->c.failed && s->c.pos == s->c.size && s->c.state == s->c.min_state;
}

#ifdef CLARUS_HOST_TOOL
size_t clarus_letter_flush(clarus_letter_stream *s, uint8_t *dst, size_t capacity)
{
    if (s->c.failed || capacity < 4)
        return 0;
    return flush_column(&s->c, dst, capacity);
}
#endif

/* Original streams adapt five coefficients after every bit. Score
   before changing any counts, then update slots in order. When two
   keys hash to the same slot the second sees the first update. */
static unsigned adaptive_index(clarus_letter_stream *s, unsigned group, const unsigned keys[4],
                               unsigned limit, unsigned value)
{
    column_history *p = &s->counts;
    unsigned base = group == 4 ? 4 : 0;
    unsigned i = 0;
    for (; i < limit; i++) {
        int16_t *w = s->weights[group][i];
        uint8_t *slot[5];
        slot[0] = &p->global[base * LX_ESCAPE + i];
        for (unsigned j = 0; j < 4; j++)
            slot[j + 1] = &p->local[(keys[j] + tag_hash(i)) >> (32u - TAG_BITS)];
        int score = 0;
        for (unsigned j = 0; j < 5; j++)
            score += w[j] * p->table.term[*slot[j]];
        unsigned split = from_odds(p->table.split, score / 512);
        unsigned stop = code_bit(&s->c, split, value == i);
        int error = (int)((1u - stop) * SCALE) - (int)split;
        for (unsigned j = 0; j < 5; j++) {
            adjust(w + j, p->table.term[*slot[j]], error);
            *slot[j] = p->table.next[stop][*slot[j]];
        }
        if (stop)
            break;
    }
    return i;
}

/* A run of zeros selects the index. The final choice needs no stop
   bit. An index of 15, as in the nibble format, uses a literal byte.
   Skip an impossible choice without renumbering the other ranks. */
static unsigned letter_index(clarus_letter_stream *s, unsigned group, unsigned keys[4],
                             unsigned limit, unsigned value, unsigned skip)
{
    column_history *p = &s->counts;
    unsigned base = group == 4 ? 4 : 0;
    /* Separate the four rank keys from the four drop keys. */
    for (unsigned j = 0; j < 4; j++)
        keys[j] = tag_hash((keys[j] * 8 + base + j) * (s->c.extended_column ? 107 : 17));
    if (limit > LX_ESCAPE)
        limit = LX_ESCAPE;
    if (!s->c.extended_column)
        return adaptive_index(s, group, keys, limit, value);
    if (limit == skip)
        limit--;
    unsigned i = 0;
    for (; i < limit; i++) {
        if (i == skip)
            continue;
        unsigned level = i < LETTER_LEVELS ? i : LETTER_LEVELS - 1;
        const int8_t *w = letter_weights[group][level];
        unsigned offset = tag_hash(i);
        uint8_t *a = &p->global[base * LX_ESCAPE + i];
        uint8_t *b = &p->local[(keys[0] + offset) >> (32u - TAG_BITS)];
        uint8_t *c = &p->local[(keys[1] + offset) >> (32u - TAG_BITS)];
        uint8_t *d = &p->local[(keys[2] + offset) >> (32u - TAG_BITS)];
        uint8_t *e = &p->local[(keys[3] + offset) >> (32u - TAG_BITS)];
        int x = p->table.term[*a], y = p->table.term[*b], z = p->table.term[*c];
        int u = p->table.term[*d], v = p->table.term[*e];
        int score = w[0] * x + w[1] * y + w[2] * z + w[3] * u + w[4] * v + w[5] * UNIT;
        unsigned stop = code_bit(&s->c, from_odds(p->table.split, score), value == i);
#ifdef CLARUS_OBSERVE_LETTER
        CLARUS_OBSERVE_LETTER(group, level, x, y, z, u, v, stop);
#endif
        const uint8_t *next = p->table.next[stop];
        *a = next[*a];
        *b = next[*b];
        *c = next[*c];
        *d = next[*d];
        *e = next[*e];
        if (stop)
            break;
    }
    return i;
}

unsigned clarus_letter_drop(clarus_letter_stream *s, const uint8_t *word, unsigned len,
                            unsigned shared, unsigned drop)
{
    if (len > LX_GRAPHEMES || shared > len) {
        s->c.failed = true;
        return LX_LITERAL;
    }
    unsigned next = shared < len ? word[shared] : 0;
    unsigned last = shared ? word[shared - 1] : 0;
    unsigned prev = shared > 1 ? word[shared - 2] : 0;
    /* Look at the letters on either side of the spelling change. */
    unsigned keys[4] = { next * 32 + shared, prev * 256 + last, shared, last * 256 + next };
    if (s->c.extended_column) {
        unsigned rest = len - shared < 7 ? len - shared : 7;
        keys[0] = (s->spelling[shared] * 8 + rest) * 256 + next;
        memcpy(s->spelling, word, len);
        s->spelling[len] = 0;
        /* A literal can break the alignment. Even a retained sound
           can change lists at the last letter before a new suffix. */
        if (s->reset)
            memset(s->prior, LX_LITERAL, sizeof s->prior);
        else if (shared)
            s->prior[shared - 1] = LX_LITERAL;
    }
    /* Keep all and keep none are the two common cases. Leave the
       escape range alone so the literal column works in both forms. */
    if (shared < LX_ESCAPE && drop && drop <= shared)
        drop = drop == shared ? 1 : drop + 1;
    drop = letter_index(s, 4, keys, LX_ESCAPE, drop, LX_LITERAL);
    s->reset = drop == LX_ESCAPE;
    if (shared < LX_ESCAPE && drop && drop <= shared)
        drop = drop == 1 ? shared : drop - 1;
    s->shared = shared;
    s->first = true;
    return drop;
}

unsigned clarus_letter_rank(clarus_letter_stream *s, const uint8_t *word, unsigned len,
                            unsigned i, unsigned group, const uint8_t *phone, unsigned n,
                            unsigned choices, unsigned rank)
{
    if (choices == 1) {
        s->first = false;
        s->prior[i] = 0;
        return 0;
    }
    /* The first change, the remaining overlap, the new spelling
       boundary and the suffix have different rank distributions. */
    unsigned part = i < s->shared ? (s->first ? 0 : 1) : (i == s->shared ? 2 : 3);
    unsigned old = i + 1 < s->shared ? s->prior[i] : LX_LITERAL;
    unsigned left = len - i < 7 ? len - i : 7;
    unsigned j = 0;
    while (j < n && (phone[j] >> 6) != 2)
        j++;
    unsigned stressed = j != n;
    unsigned last = n ? phone[n - 1] : 0;
    unsigned keys[4], skip = LX_LITERAL;
    if (s->c.extended_column) {
        /* The compiler retains the longest unchanged pronunciation
           prefix. At its first change in the same list, the old rank
           cannot recur. An escape can represent several ranks. */
        if (part == 0 && old < LX_ESCAPE && old < choices)
            skip = old;
#ifdef CLARUS_HOST_TOOL
        if (!s->c.src && skip != LX_LITERAL && rank == skip)
            s->c.failed = true;
#endif
        keys[0] = (left + 8 * stressed) * LX_CONTEXTS + group;
        keys[1] = last * LX_CONTEXTS + group;
        keys[2] = group * 128 + (i + 2 < len ? word[i + 2] : 0);
        keys[3] = old * 8 + stressed * 4 + part;
    } else {
        keys[0] = left * LX_CONTEXTS + group;
        keys[1] = last * 256 + word[i];
        keys[2] = old * 4 + part;
        keys[3] = stressed * LX_CONTEXTS + group;
    }
    rank = letter_index(s, part, keys, choices - 1, rank, skip);
    s->first = false;
    s->prior[i] = (uint8_t)rank;
    return rank;
}

/* Sorted spelling columns. A header drops 0..31 letters from the
   previous word and gives the number of variant readings. Each new
   suffix starts strictly above the first discarded letter, if any.
   Zero pads the context, 1 means apostrophe and 2..27 mean a..z. */
enum {
    WORD_LETTERS = 28, WORD_PAIRS = WORD_LETTERS * WORD_LETTERS,
    WORD_TRIPLES = WORD_PAIRS * WORD_LETTERS, WORD_LENGTH = 31
};
enum word_part { WORD_DROP, WORD_FIRST, WORD_NEXT, WORD_MORE, WORD_VARIANTS, WORD_PARTS };

/* Each possible split between adjacent values has its own count.
   A five-bit letter with values 0..26 needs only 26 slots because
   the remaining splits are always implied. Both formats use these
   same rows. The original uses index zero for each added context. */
typedef struct word_history {
    small_counts table;
    int16_t score[WORD_PARTS][4][256];
    struct {
        uint8_t suffix[WORD_LETTERS][8][31], length[32][31], ending[2048][31], last[WORD_LETTERS][8][31];
    } drop;
    struct {
        uint8_t start[8][WORD_LETTERS][26], last[8][WORD_LETTERS][26];
        uint8_t pair[WORD_PAIRS][26], above[WORD_LETTERS][WORD_LETTERS][26];
    } first;
    struct {
        uint8_t position[WORD_LETTERS][4][26], last[8][WORD_LETTERS][26];
        uint8_t pair[WORD_PAIRS][26], triple[8192][26];
    } next;
    struct {
        uint8_t quad[8192], last[8][WORD_LETTERS], pair[WORD_PAIRS], triple[WORD_TRIPLES];
    } more;
    struct {
        uint8_t all[3], length[32][3], start[32][3], pair[WORD_PAIRS][3];
    } variants;
} word_history;

_Static_assert(CLARUS_COUNT(word_weights) == WORD_PARTS, "one row per spelling field");

static void start_words(word_history *p, bool extended)
{
    static const int8_t original[WORD_PARTS][5] = {
        { -5, 11, 7, 3, 0 }, { -4, 3, 8, 9, 0 }, { 1, 4, 7, 7, 0 },
        { 0, 3, 4, 10, 0 }, { 10, 2, 2, 4, 0 }
    };
    start_counts(&p->table, extended ? DICT_LIMIT : TAG_LIMIT, 1);
    /* Include the constant in the first contribution. Even with
       21 observations the largest term is under 256. */
    for (unsigned part = 0; part < WORD_PARTS; part++) {
        const int8_t *w = extended ? word_weights[part] : original[part];
        for (unsigned j = 0; j < 4; j++) {
            int bias = j ? 0 : w[4] * UNIT;
            for (unsigned i = 0; i < 256; i++)
                p->score[part][j][i] = (int16_t)(w[j] * p->table.term[i] + bias);
        }
    }
}

/* Specialize the bounds and the count rows for each field. Skip a
   bit when only one half intersects [lo, hi]. The new variant count
   uses a run of up to three ones, with a zero for shorter runs. */
#if defined(__GNUC__) || defined(__clang__)
__attribute__((__always_inline__))
#endif
static inline unsigned word_bits(coder *c, word_history *p, enum word_part part, unsigned width,
                                 unsigned lo, unsigned hi, unsigned wanted,
                                 uint8_t *a, uint8_t *b, uint8_t *d, uint8_t *e)
{
    bool unary = part == WORD_VARIANTS && c->extended_column;
    int16_t (*score)[256] = p->score[part];
    unsigned prefix = 1;
    for (unsigned i = unary ? 3 : width; i-- > 0;) {
        unsigned mid = ((2u * prefix + 1u) << i) - (1u << width);
        if (!unary && (mid <= lo || mid > hi)) {
            prefix = 2u * prefix + (mid <= lo);
            continue;
        }
        unsigned j = unary ? 2 - i : mid - 1;
        int sum = score[0][a[j]] + score[1][b[j]] + score[2][d[j]] + score[3][e[j]];
        unsigned split = from_odds(p->table.split, sum);
        unsigned v = code_bit(c, split, unary ? j < wanted : (wanted >> i) & 1u);
#ifdef CLARUS_OBSERVE_WORD
        if (c->extended_column)
            CLARUS_OBSERVE_WORD(part, p->table.term[a[j]], p->table.term[b[j]],
                                p->table.term[d[j]], p->table.term[e[j]], v);
#endif
        const uint8_t *next = p->table.next[v];
        a[j] = next[a[j]];
        b[j] = next[b[j]];
        d[j] = next[d[j]];
        e[j] = next[e[j]];
        if (unary && !v)
            return j;
        prefix = 2u * prefix + v;
    }
    return unary ? 3 : prefix - (1u << width);
}

static unsigned word_length_group(unsigned n)
{
    return n < 7 ? n : 7;
}

static bool spelling_rows(coder *c, word_history *p, const uint8_t *input, uint8_t *out, size_t size)
{
    /* The largest three ranks take fewer bits. Only letters after
       the first change can use frequency order without losing the
       bound from the preceding spelling. */
    static const uint8_t order[] = "qj'xvzwpfbmukhycdgtolirsane";
    _Static_assert(sizeof order == WORD_LETTERS, "one rank per letter and apostrophe");

    uint8_t word[3 + WORD_LENGTH] = { 0 };
    unsigned n = 0, previous = 0;
    size_t i = 0;
    bool extended = c->extended_column;
    start_words(p, extended);
    while (i < size && !c->failed) {
        unsigned last = word[n + 2];
        unsigned ending = (last * WORD_LETTERS + word[n + 1]) * WORD_LETTERS + word[n];
        unsigned h = input ? input[i] : 0;
        size_t at = i++;
        if (input && (h < 128 || (h & 31u) > n))
            return false;
        unsigned length = extended ? word_length_group(n) : 0;
        unsigned drop = word_bits(c, p, WORD_DROP, 5, 0, n, h, p->drop.suffix[extended ? last : 0][previous],
                                  p->drop.length[n], p->drop.ending[tag_hash(ending) >> 21],
                                  p->drop.last[extended ? word[n + 1] : last][length]);
        if (drop > n || i == size)
            return false;
        unsigned start = n - drop;
        unsigned above = drop ? word[start + 3] : 0;
        if (above > 26)
            return false;
        n = start;
        for (;;) {
            unsigned x = word[n + 2], y = word[n + 1] * WORD_LETTERS + x;
            unsigned z = word[n] * WORD_PAIRS + y;
            length = extended ? word_length_group(n) : 0;
            if (n != start) {
                bool more = input && i < size && input[i] < 128;
                unsigned k = extended ? tag_hash(word[n - 1] * WORD_TRIPLES + z) >> 19 : 0;
                if (!word_bits(c, p, WORD_MORE, 1, 0, 1, more, &p->more.quad[k],
                               &p->more.last[length][x], &p->more.pair[y], &p->more.triple[z]))
                    break;
            }
            if (n == WORD_LENGTH || i >= size || c->failed)
                return false;
            unsigned wanted = 0;
            if (input) {
                unsigned ch = input[i];
                if (ch != '\'' && (ch < 'a' || ch > 'z'))
                    return false;
                if (extended && n != start) {
                    while (wanted < 27 && order[wanted] != ch)
                        wanted++;
                    if (wanted == 27)
                        return false;
                } else {
                    wanted = ch == '\'' ? 0u : ch - 'a' + 1u;
                    if (wanted < above)
                        return false;
                }
            }
            unsigned letter;
            if (n == start) {
                /* Count back from z so that just the upper bound varies. */
                unsigned v = word_bits(c, p, WORD_FIRST, 5, extended ? 0 : above, extended ? 26 - above : 26,
                                       extended ? 26 - wanted : wanted, p->first.start[length][extended ? above : 0],
                                       p->first.last[length][x], p->first.pair[y], p->first.above[extended ? x : 0][above]);
                letter = extended ? 27 - v : v + 1;
            } else {
                unsigned pos = extended ? (n - start < 3 ? n - start : 3) : 0;
                unsigned v = word_bits(c, p, WORD_NEXT, 5, 0, 26, wanted, p->next.position[extended ? x : 0][pos],
                                       p->next.last[length][x], p->next.pair[y], p->next.triple[tag_hash(z) >> 19]);
                letter = extended ? (order[v] == '\'' ? 1u : order[v] - 'a' + 2u) : v + 1;
            }
            if (letter > 27 || letter <= above)
                return false;
            if (out)
                out[i] = (uint8_t)(letter == 1 ? '\'' : 'a' + letter - 2u);
            word[n + 3] = (uint8_t)letter;
            n++;
            i++;
            above = 0;
        }
        unsigned pair = word[n + 1] * WORD_LETTERS + word[n + 2];
        previous = extended ? word_length_group(n - start) : 0;
        unsigned variants = word_bits(c, p, WORD_VARIANTS, 2, 0, 3, (h >> 5) & 3u, p->variants.all,
                                      p->variants.length[n], p->variants.start[start], p->variants.pair[pair]);
        if (out)
            out[at] = (uint8_t)(128 + variants * 32 + drop);
    }
    return !c->failed;
}

#ifdef CLARUS_HOST_TOOL
size_t clarus_words_encode(const uint8_t *words, size_t bytes, uint8_t *dst, size_t capacity)
{
    if (capacity < 4 || bytes > SIZE_MAX / 8 / sizeof(uint16_t))
        return 0;
    /* At most five drop bits and three variant bits per header. */
    coder c = { .size = bytes * 8, .extended_column = true };
    c.steps = malloc(c.size * sizeof *c.steps);
    word_history *p = calloc(1, sizeof *p);
    size_t size = 0;
    if (p && c.steps && spelling_rows(&c, p, words, NULL, bytes))
        size = flush_column(&c, dst, capacity);
    free(p);
    free(c.steps);
    return size;
}
#endif

int clarus_words_decode(uint8_t *words, size_t bytes, const uint8_t *src, size_t length,
                        void *work, size_t capacity)
{
    coder c = { .size = length, .src = src };
    if (!open_column(&c))
        return CLARUS_E_DATA;
    _Static_assert(_Alignof(word_history) <= 8, "word history must fit the pool alignment");
    word_history *p = work && capacity >= sizeof *p ? memset(work, 0, sizeof *p) : calloc(1, sizeof *p);
    if (!p)
        return CLARUS_E_NOMEM;
    bool ok = spelling_rows(&c, p, NULL, words, bytes);
    if (p != work)
        free(p);
    return ok && c.pos == length && c.state == c.min_state ? CLARUS_E_OK : CLARUS_E_DATA;
}
