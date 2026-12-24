/*
 * tools/datac/dc_lzma.c -- pure-C11 raw LZMA1 compressor (lp=0).
 *
 * Host compressor for clarus-datac --bundle. Prices and emits standard
 * raw LZMA1. For embedded data it can also emit the identical match
 * sequence as a word stream and keep the smaller representation.
 * Uses a bounded suffix tree per four-byte hash and a price-guided dynamic-programming parser.
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "datac_int.h"
#include "pack/lzma.h"

enum {
    ENC_NUM_STATES     = 12,
    ENC_PB             = 2,
    ENC_NUM_POS_STATES = 1 << ENC_PB,
    ENC_POS_MASK       = ENC_NUM_POS_STATES - 1,
    ENC_LC             = 3,
    ENC_LIT_STATES     = 1 << ENC_LC,
    ENC_BIT_BITS       = 11,
    ENC_BIT_TOTAL      = 1 << ENC_BIT_BITS,
    ENC_PROB_INIT      = ENC_BIT_TOTAL / 2,
    ENC_MOVE_BITS      = 5,
    ENC_TOP_VALUE      = 0x01000000u,
    ENC_SPEC_POS_N     = 115,
    ENC_MAX_LEN        = 273,
    ENC_DICT_SIZE      = 16u * 1024u * 1024u,
    ENC_DICT_MASK      = ENC_DICT_SIZE - 1u,
    ENC_H2_BITS        = 16,
    ENC_H3_BITS        = 16,
    ENC_H4_BITS        = 20,
    ENC_SEARCH_MAX      = 96,
    ENC_OPT_N          = 1024,
    ENC_FAST_LEN       = 256,
    ENC_PRICE_SHIFT    = 4,
    ENC_INF_PRICE      = 0x3FFFFFFFu
};

typedef struct len_model {
    uint16_t choice;
    uint16_t choice2;
    uint16_t low[ENC_NUM_POS_STATES][8];
    uint16_t mid[ENC_NUM_POS_STATES][8];
    uint16_t high[256];
} len_model;

typedef struct enc_model {
    uint16_t  is_match[ENC_NUM_STATES][ENC_NUM_POS_STATES];
    uint16_t  is_rep[ENC_NUM_STATES];
    uint16_t  is_rep_g0[ENC_NUM_STATES];
    uint16_t  is_rep_g1[ENC_NUM_STATES];
    uint16_t  is_rep_g2[ENC_NUM_STATES];
    uint16_t  is_rep0_long[ENC_NUM_STATES][ENC_NUM_POS_STATES];
    uint16_t  pos_slot[4][64];
    uint16_t  spec_pos[ENC_SPEC_POS_N];
    uint16_t  align[16];
    len_model len;
    len_model rep_len;
    uint16_t  lit[ENC_LIT_STATES][0x300];
} enc_model;

typedef struct rc_enc {
    uint8_t *buf;
    size_t   len;
    size_t   cap;
    uint64_t low;
    uint32_t range;
    uint32_t cache_size;
    uint8_t  cache;
    uint16_t *steps;
    uint64_t count;
} rc_enc;

typedef struct opt_node {
    uint32_t price;
    uint32_t prev;
    uint32_t dist;     /* UINT32_MAX: literal; 0..3: rep0..rep3; >=4: normal match dist = dist - 4 */
    uint16_t len;      /* First symbol length, zero for a literal + rep0 pair. */
    uint8_t  state;
    uint32_t rep[4];
} opt_node;

typedef struct lz_match {
    uint32_t len;
    uint32_t dist;     /* 0-based distance (actual offset - 1) */
} lz_match;

typedef struct lz_enc {
    unsigned  lc;
    unsigned  lc_shift;
    uint32_t  pos_mask;
    enc_model m;
    rc_enc    rc;
    uint8_t  *path;
    size_t    used, space;
    uint32_t  prob_price[ENC_BIT_TOTAL >> 2];
    uint32_t *h2;
    uint32_t *h3;
    uint32_t *h4;
    uint32_t *children;
    opt_node  opt[ENC_OPT_N + ENC_MAX_LEN + 2];
    uint32_t  path_dist[ENC_OPT_N + ENC_MAX_LEN + 2];
    uint16_t  path_len[ENC_OPT_N + ENC_MAX_LEN + 2];
} lz_enc;

/* ---- range encoder --------------------------------------------------------------------------- */

static void rc_put(rc_enc *rc, uint8_t b)
{
    if (rc->len == rc->cap) {
        rc->cap = rc->cap > 0 ? rc->cap * 2u : 65536u;
        rc->buf = dc_grow(rc->buf, rc->cap);
    }
    rc->buf[rc->len++] = b;
}

static void rc_shift_low(rc_enc *rc)
{
    uint32_t low_hi = (uint32_t)(rc->low >> 32);

    if ((uint32_t)rc->low < 0xFF000000u || low_hi != 0) {
        uint8_t temp = rc->cache;

        do {
            rc_put(rc, (uint8_t)(temp + low_hi));
            temp = 0xFFu;
        } while (--rc->cache_size != 0);
        rc->cache = (uint8_t)((uint32_t)rc->low >> 24);
    }
    rc->cache_size++;
    rc->low = (uint32_t)rc->low << 8;
}

static inline void rc_bit(rc_enc *rc, uint16_t *prob, uint32_t bit)
{
    uint32_t p = *prob;
    if (rc->steps) {
        /* Twice the zero frequency plus the bit. Frequency zero is
           reserved for direct distance bits. */
        rc->steps[rc->count++] = (uint16_t)(2u * p + bit);
        *prob = clarus_lz_update(p, bit);
        return;
    }
    rc->count++;
    uint32_t bound = (rc->range >> ENC_BIT_BITS) * p;

    if (bit == 0) {
        rc->range = bound;
        *prob = (uint16_t)(p + ((ENC_BIT_TOTAL - p) >> ENC_MOVE_BITS));
    } else {
        rc->low += bound;
        rc->range -= bound;
        *prob = (uint16_t)(p - (p >> ENC_MOVE_BITS));
    }
    if (rc->range < ENC_TOP_VALUE) {
        rc->range <<= 8;
        rc_shift_low(rc);
    }
}

static void rc_bittree(rc_enc *rc, uint16_t *probs, unsigned nbits, uint32_t sym)
{
    uint32_t m = 1;

    for (unsigned i = nbits; i-- > 0;) {
        uint32_t bit = (sym >> i) & 1u;

        rc_bit(rc, &probs[m], bit);
        m = (m << 1) | bit;
    }
}

static void rc_rev_bittree(rc_enc *rc, uint16_t *probs, unsigned nbits, uint32_t sym)
{
    uint32_t m = 1;

    for (unsigned i = 0; i < nbits; i++) {
        uint32_t bit = sym & 1u;

        rc_bit(rc, &probs[m], bit);
        m = (m << 1) | bit;
        sym >>= 1;
    }
}

static void rc_direct(rc_enc *rc, uint32_t val, unsigned nbits)
{
    if (rc->steps) {
        for (unsigned i = nbits; i-- > 0;)
            rc->steps[rc->count++] = (uint16_t)((val >> i) & 1u);
        return;
    }
    rc->count += nbits;
    for (unsigned i = nbits; i-- > 0;) {
        rc->range >>= 1;
        if (((val >> i) & 1u) != 0)
            rc->low += rc->range;
        if (rc->range < ENC_TOP_VALUE) {
            rc->range <<= 8;
            rc_shift_low(rc);
        }
    }
}

static void encode_len(rc_enc *rc, len_model *lm, uint32_t len_m2, uint32_t pos_state)
{
    if (len_m2 < 8u) {
        rc_bit(rc, &lm->choice, 0);
        rc_bittree(rc, lm->low[pos_state], 3, len_m2);
    } else if (len_m2 < 16u) {
        rc_bit(rc, &lm->choice, 1);
        rc_bit(rc, &lm->choice2, 0);
        rc_bittree(rc, lm->mid[pos_state], 3, len_m2 - 8u);
    } else {
        rc_bit(rc, &lm->choice, 1);
        rc_bit(rc, &lm->choice2, 1);
        rc_bittree(rc, lm->high, 8, len_m2 - 16u);
    }
}

static uint32_t pos_slot_of(uint32_t dist)
{
    uint32_t b = 0, x = dist;

    if (dist < 4u)
        return dist;
    if (x >= (1u << 16)) { b += 16; x >>= 16; }
    if (x >= (1u << 8))  { b += 8;  x >>= 8;  }
    if (x >= (1u << 4))  { b += 4;  x >>= 4;  }
    if (x >= (1u << 2))  { b += 2;  x >>= 2;  }
    if (x >= (1u << 1))  { b += 1; }
    return (b << 1) + ((dist >> (b - 1u)) & 1u);
}

static void encode_lit(lz_enc *e, uint32_t state, uint8_t prev_b, uint8_t cur_b, uint8_t match_b)
{
    uint16_t *lp = e->m.lit[e->lc > 0 ? ((unsigned)prev_b >> e->lc_shift) : 0u];
    uint32_t ctx = 1, s = cur_b;

    if (state >= 7u) {
        uint32_t mb = match_b;

        while (ctx < 0x100u) {
            uint32_t mbit = (mb >> 7) & 1u;
            uint32_t bit = (s >> 7) & 1u;

            rc_bit(&e->rc, &lp[((1u + mbit) << 8) + ctx], bit);
            ctx = (ctx << 1) | bit;
            s <<= 1;
            mb <<= 1;
            if (mbit != bit)
                break;
        }
    }
    while (ctx < 0x100u) {
        uint32_t bit = (s >> 7) & 1u;

        rc_bit(&e->rc, &lp[ctx], bit);
        ctx = (ctx << 1) | bit;
        s <<= 1;
    }
}

/* ---- bit-price model ------------------------------------------------------------------------- */

static inline uint32_t p_bit(const lz_enc *e, uint16_t prob, uint32_t bit)
{
    uint32_t idx = ((uint32_t)prob ^ (0u - bit)) & (ENC_BIT_TOTAL - 1u);

    return e->prob_price[idx >> 2];
}

static uint32_t p_bittree(const lz_enc *e, const uint16_t *probs, unsigned nbits, uint32_t sym)
{
    uint32_t price = 0, m = 1;

    for (unsigned i = nbits; i-- > 0;) {
        uint32_t bit = (sym >> i) & 1u;

        price += p_bit(e, probs[m], bit);
        m = (m << 1) | bit;
    }
    return price;
}

static uint32_t p_rev_bittree(const lz_enc *e, const uint16_t *probs, unsigned nbits, uint32_t sym)
{
    uint32_t price = 0, m = 1;

    for (unsigned i = 0; i < nbits; i++) {
        uint32_t bit = sym & 1u;

        price += p_bit(e, probs[m], bit);
        m = (m << 1) | bit;
        sym >>= 1;
    }
    return price;
}

static uint32_t p_len(const lz_enc *e, const len_model *lm, uint32_t len_m2, uint32_t pos_state)
{
    if (len_m2 < 8u)
        return p_bit(e, lm->choice, 0) + p_bittree(e, lm->low[pos_state], 3, len_m2);
    if (len_m2 < 16u)
        return p_bit(e, lm->choice, 1) + p_bit(e, lm->choice2, 0) +
               p_bittree(e, lm->mid[pos_state], 3, len_m2 - 8u);
    return p_bit(e, lm->choice, 1) + p_bit(e, lm->choice2, 1) +
           p_bittree(e, lm->high, 8, len_m2 - 16u);
}

static uint32_t p_lit(const lz_enc *e, uint32_t state, uint8_t prev_b, uint8_t cur_b, uint8_t match_b)
{
    const uint16_t *lp = e->m.lit[e->lc > 0 ? ((unsigned)prev_b >> e->lc_shift) : 0u];
    uint32_t price = 0, ctx = 1, s = cur_b;

    if (state >= 7u) {
        uint32_t mb = match_b;

        while (ctx < 0x100u) {
            uint32_t mbit = (mb >> 7) & 1u;
            uint32_t bit = (s >> 7) & 1u;

            price += p_bit(e, lp[((1u + mbit) << 8) + ctx], bit);
            ctx = (ctx << 1) | bit;
            s <<= 1;
            mb <<= 1;
            if (mbit != bit)
                break;
        }
    }
    while (ctx < 0x100u) {
        uint32_t bit = (s >> 7) & 1u;

        price += p_bit(e, lp[ctx], bit);
        ctx = (ctx << 1) | bit;
        s <<= 1;
    }
    return price;
}

static uint32_t p_rep_prefix(const lz_enc *e, uint32_t rep_idx, uint32_t state, uint32_t pos_state)
{
    uint32_t pr = p_bit(e, e->m.is_match[state][pos_state], 1) + p_bit(e, e->m.is_rep[state], 1);

    if (rep_idx == 0)
        return pr + p_bit(e, e->m.is_rep_g0[state], 0) + p_bit(e, e->m.is_rep0_long[state][pos_state], 1);
    pr += p_bit(e, e->m.is_rep_g0[state], 1);
    if (rep_idx == 1)
        return pr + p_bit(e, e->m.is_rep_g1[state], 0);
    pr += p_bit(e, e->m.is_rep_g1[state], 1);
    return pr + p_bit(e, e->m.is_rep_g2[state], rep_idx == 2 ? 0u : 1u);
}

static uint32_t p_match(const lz_enc *e, uint32_t len, uint32_t dist, uint32_t state, uint32_t pos_state)
{
    uint32_t len_m2 = len - 2u;
    uint32_t ls = len_m2 < 4u ? len_m2 : 3u;
    uint32_t slot = pos_slot_of(dist);
    uint32_t pr = p_bit(e, e->m.is_match[state][pos_state], 1) +
                  p_bit(e, e->m.is_rep[state], 0) +
                  p_len(e, &e->m.len, len_m2, pos_state) +
                  p_bittree(e, e->m.pos_slot[ls], 6, slot);

    if (slot >= 4u) {
        unsigned ndir = (slot >> 1) - 1u;
        uint32_t base = (2u | (slot & 1u)) << ndir;

        if (slot < 14u)
            pr += p_rev_bittree(e, e->m.spec_pos + base - slot, ndir, dist - base);
        else
            pr += ((ndir - 4u) << ENC_PRICE_SHIFT) + p_rev_bittree(e, e->m.align, 4, dist & 15u);
    }
    /* A new distance evicts a repeat candidate. Charge half a bit
       for this future cost, which the single path per position omits. */
    return pr + (1u << (ENC_PRICE_SHIFT - 1));
}

static inline uint8_t next_lit_state(uint8_t st)
{
    return (uint8_t)(st < 4u ? 0u : st < 10u ? st - 3u : st - 6u);
}

/* ---- Binary tree + H3 + H2 match finder -------------------------------------------------------------- */

static inline uint32_t hash2(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static inline uint32_t hash3(const uint8_t *p)
{
    uint32_t v = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16);

    return ((v * 2654435761u) >> (32 - ENC_H3_BITS)) & ((1u << ENC_H3_BITS) - 1u);
}

static inline uint32_t hash4(const uint8_t *p)
{
    uint32_t v = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);

    return ((v * 2654435761u) >> (32 - ENC_H4_BITS)) & ((1u << ENC_H4_BITS) - 1u);
}

static inline uint32_t match_len_at(const uint8_t *src, size_t pos, size_t ref, size_t max_len)
{
    uint32_t l = 0;

    while (l < max_len && src[ref + l] == src[pos + l])
        l++;
    return l;
}

/* Each four-byte hash has a tree ordered by the suffix and rooted at its
   newest position. Split the old tree around the incoming suffix, making
   it the new root. Each comparison gives a tighter bound on one side,
   so the prefix shared with both bounds needs no further comparisons. */
static uint32_t insert_suffix(lz_enc *e, const uint8_t *src, size_t pos, size_t limit,
                              uint32_t best, lz_match *out)
{
    uint32_t h = hash4(src + pos), cur = e->h4[h], n = 0;
    uint32_t *lower = e->children + 2u * (pos & ENC_DICT_MASK), *upper = lower + 1;
    uint32_t lo = 0, hi = 0;

    e->h4[h] = (uint32_t)(pos + 1u);
    for (unsigned step = 0; cur && step < ENC_SEARCH_MAX; step++) {
        size_t ref = (size_t)cur - 1u;

        /* The oldest position aliases the slot being inserted. */
        if (ref >= pos || pos - ref >= ENC_DICT_SIZE)
            break;
        uint32_t *child = e->children + 2u * (ref & ENC_DICT_MASK);
        uint32_t len = lo < hi ? lo : hi;

        len += match_len_at(src, pos + len, ref + len, limit - len);
        if (out && len > best) {
            best = len;
            out[n].len = len;
            out[n].dist = (uint32_t)(pos - ref - 1u);
            n++;
        }
        if (len == limit) {
            *lower = child[0];
            *upper = child[1];
            return n;
        }
        if (src[ref + len] < src[pos + len]) {
            *lower = cur;
            lower = child + 1;
            cur = *lower;
            lo = len;
        } else {
            *upper = cur;
            upper = child;
            cur = *upper;
            hi = len;
        }
    }
    *lower = *upper = 0;
    return n;
}

/* Maintain the search trees for skipped positions without collecting matches. */
static void mf_skip(lz_enc *e, const uint8_t *src, size_t src_len, size_t pos)
{
    size_t rem = src_len - pos;

    if (rem >= 2)
        e->h2[hash2(src + pos)] = (uint32_t)(pos + 1u);
    if (rem >= 3)
        e->h3[hash3(src + pos)] = (uint32_t)(pos + 1u);
    if (rem >= 4)
        (void)insert_suffix(e, src, pos, rem < ENC_MAX_LEN ? rem : ENC_MAX_LEN, 0, NULL);
}

/* Inserts pos and returns strictly-increasing-length matches in out[0..n). */
static uint32_t mf_find(lz_enc *e, const uint8_t *src, size_t src_len, size_t pos, lz_match *out)
{
    size_t rem = src_len - pos;
    size_t max_len = rem < ENC_MAX_LEN ? rem : ENC_MAX_LEN;
    size_t min_pos = pos > ENC_DICT_SIZE ? pos - ENC_DICT_SIZE : 0;
    uint32_t best_len = 1, n = 0;

    if (max_len < 2)
        return 0;
    {
        uint32_t h2 = hash2(src + pos);
        uint32_t p2 = e->h2[h2];

        e->h2[h2] = (uint32_t)(pos + 1u);
        if (p2 > 0) {
            size_t ref = (size_t)p2 - 1u;

            if (ref >= min_pos && ref < pos && pos - ref <= 4096u && src[ref] == src[pos] && src[ref + 1] == src[pos + 1]) {
                uint32_t l = 2u + match_len_at(src, pos + 2, ref + 2, max_len - 2);

                best_len = l;
                out[n].len = l;
                out[n].dist = (uint32_t)(pos - ref - 1u);
                n++;
            }
        }
    }
    if (max_len >= 3) {
        uint32_t h3 = hash3(src + pos);
        uint32_t p3 = e->h3[h3];

        e->h3[h3] = (uint32_t)(pos + 1u);
        if (p3 > 0) {
            size_t ref = (size_t)p3 - 1u;

            if (ref >= min_pos && ref < pos && pos - ref <= 65536u &&
                src[ref] == src[pos] && src[ref + 1] == src[pos + 1] && src[ref + 2] == src[pos + 2]) {
                uint32_t l = 3u + match_len_at(src, pos + 3, ref + 3, max_len - 3);

                if (l > best_len) {
                    best_len = l;
                    out[n].len = l;
                    out[n].dist = (uint32_t)(pos - ref - 1u);
                    n++;
                }
            }
        }
    }
    if (max_len >= 4)
        n += insert_suffix(e, src, pos, max_len, best_len, out + n);
    return n;
}

/* ---- emit one decided symbol ----------------------------------------------------------------- */

/* Save the decisions until we can release the match finder. The
   parser only writes bounded lengths and distances here. Zero length
   stands for a literal, whose byte is already in the source. */
static void save_choice(lz_enc *e, uint32_t v)
{
    while (v >= 128) {
        e->path[e->used++] = (uint8_t)(v | 128u);
        v >>= 7;
    }
    e->path[e->used++] = (uint8_t)v;
}

static void save_symbol(lz_enc *e, uint32_t dist, uint32_t len)
{
    /* Up to two bytes of length and four of distance. An allocation
       failure only drops the word trial. */
    if (e->space - e->used < 6) {
        uint8_t *more = e->space <= SIZE_MAX / 2 ? realloc(e->path, e->space * 2) : NULL;
        if (!more) {
            free(e->path);
            e->path = NULL;
            return;
        }
        e->path = more;
        e->space *= 2;
    }
    save_choice(e, dist == UINT32_MAX ? 0 : len);
    if (dist != UINT32_MAX)
        save_choice(e, dist);
}

static uint32_t next_choice(const uint8_t **at)
{
    uint32_t v = 0;
    for (unsigned shift = 0;; shift += 7) {
        uint8_t b = *(*at)++;
        v |= (uint32_t)(b & 127u) << shift;
        if (b < 128)
            return v;
    }
}

static void emit_symbol(lz_enc *e, const uint8_t *src, size_t pos, uint32_t dist_enc, uint32_t len,
                        uint8_t *state, uint32_t rep[4])
{
    uint32_t pos_state = (uint32_t)(pos & e->pos_mask);

    if (e->path)
        save_symbol(e, dist_enc, len);
    if (dist_enc == UINT32_MAX) {
        uint8_t prev_b = pos > 0 ? src[pos - 1] : 0;
        uint8_t match_b = (*state >= 7u && rep[0] < pos) ? src[pos - 1u - rep[0]] : 0;

        rc_bit(&e->rc, &e->m.is_match[*state][pos_state], 0);
        encode_lit(e, *state, prev_b, src[pos], match_b);
        *state = next_lit_state(*state);
        return;
    }
    rc_bit(&e->rc, &e->m.is_match[*state][pos_state], 1);
    if (dist_enc < 4u) {
        rc_bit(&e->rc, &e->m.is_rep[*state], 1);
        if (dist_enc == 0u) {
            rc_bit(&e->rc, &e->m.is_rep_g0[*state], 0);
            if (len == 1u) {
                rc_bit(&e->rc, &e->m.is_rep0_long[*state][pos_state], 0);
                *state = (uint8_t)(*state < 7u ? 9u : 11u);
                return;
            }
            rc_bit(&e->rc, &e->m.is_rep0_long[*state][pos_state], 1);
        } else {
            uint32_t d = rep[dist_enc];

            rc_bit(&e->rc, &e->m.is_rep_g0[*state], 1);
            if (dist_enc == 1u) {
                rc_bit(&e->rc, &e->m.is_rep_g1[*state], 0);
            } else {
                rc_bit(&e->rc, &e->m.is_rep_g1[*state], 1);
                rc_bit(&e->rc, &e->m.is_rep_g2[*state], dist_enc == 2u ? 0u : 1u);
                if (dist_enc == 3u)
                    rep[3] = rep[2];
                rep[2] = rep[1];
            }
            rep[1] = rep[0];
            rep[0] = d;
        }
        encode_len(&e->rc, &e->m.rep_len, len - 2u, pos_state);
        *state = (uint8_t)(*state < 7u ? 8u : 11u);
    } else {
        uint32_t dist = dist_enc - 4u;
        uint32_t len_m2 = len - 2u;
        uint32_t ls = len_m2 < 4u ? len_m2 : 3u;
        uint32_t slot = pos_slot_of(dist);

        rc_bit(&e->rc, &e->m.is_rep[*state], 0);
        encode_len(&e->rc, &e->m.len, len_m2, pos_state);
        *state = (uint8_t)(*state < 7u ? 7u : 10u);
        rc_bittree(&e->rc, e->m.pos_slot[ls], 6, slot);
        if (slot >= 4u) {
            unsigned ndir = (slot >> 1) - 1u;
            uint32_t base = (2u | (slot & 1u)) << ndir;

            if (slot < 14u) {
                rc_rev_bittree(&e->rc, e->m.spec_pos + base - slot, ndir, dist - base);
            } else {
                rc_direct(&e->rc, (dist - base) >> 4, ndir - 4u);
                rc_rev_bittree(&e->rc, e->m.align, 4, dist & 15u);
            }
        }
        rep[3] = rep[2];
        rep[2] = rep[1];
        rep[1] = rep[0];
        rep[0] = dist;
    }
}

static void update_node_state(opt_node *opt, uint32_t cur)
{
    uint32_t prev = opt[cur].prev;
    uint8_t st = opt[prev].state;
    uint32_t dist = opt[cur].dist;

    memcpy(opt[cur].rep, opt[prev].rep, sizeof opt[cur].rep);
    if (dist == UINT32_MAX) {
        opt[cur].state = next_lit_state(st);
    } else if (dist < 4u) {
        if (dist == 0u && opt[cur].len == 1u) {
            opt[cur].state = (uint8_t)(st < 7u ? 9u : 11u);
        } else {
            if (dist > 0u) {
                uint32_t d = opt[cur].rep[dist];

                for (uint32_t k = dist; k > 0; k--)
                    opt[cur].rep[k] = opt[cur].rep[k - 1];
                opt[cur].rep[0] = d;
            }
            opt[cur].state = (uint8_t)(st < 7u ? 8u : 11u);
        }
    } else {
        opt[cur].rep[3] = opt[cur].rep[2];
        opt[cur].rep[2] = opt[cur].rep[1];
        opt[cur].rep[1] = opt[cur].rep[0];
        opt[cur].rep[0] = dist - 4u;
        opt[cur].state = (uint8_t)(st < 7u ? 7u : 10u);
    }
    /* A longer edge appends one literal and a long rep0. The distance
       list stays as above. The literal puts the state below 7, so the
       repeat always ends in state 8. */
    if (cur - prev > opt[cur].len)
        opt[cur].state = 8;
}

/* The cheapest path to the mismatch can discard a distance that
   becomes useful one byte later. Price the whole run as one edge
   without replacing the best path to either intermediate position.
   With len zero, the literal preserves the existing first repeat
   distance. Only ordinary LZMA symbols reach the stream. */
static void resume_match(lz_enc *e, const uint8_t *raw, size_t size, size_t pos, uint32_t cur,
                         uint32_t len, uint32_t dist, uint32_t *end)
{
    /* Bound the entire edge like a single match. Leave room for the
       literal and at least two more bytes at the same distance. */
    if (len + 3u > ENC_MAX_LEN || size - pos < len + 3u)
        return;
    const opt_node *start = &e->opt[cur];
    uint32_t offset = len == 0 ? start->rep[0] : dist < 4u ? start->rep[dist] : dist - 4u;
    if (offset >= pos)
        return;
    size_t after = pos + len, from = after - offset;
    if (raw[after + 1u] != raw[from] || raw[after + 2u] != raw[from + 1u])
        return;
    size_t cap = size - pos < ENC_MAX_LEN ? size - pos : ENC_MAX_LEN;
    uint32_t extra = match_len_at(raw, after + 1u, from, cap - len - 1u);
    uint32_t next = cur + len + 1u + extra;
    uint32_t ps = (uint32_t)pos & e->pos_mask;
    uint8_t state = start->state;
    uint32_t price = start->price;
    if (len && dist < 4u) {
        price += p_rep_prefix(e, dist, state, ps) + p_len(e, &e->m.rep_len, len - 2u, ps);
        state = (uint8_t)(state < 7u ? 8u : 11u);
    } else if (len) {
        price += p_match(e, len, offset, state, ps);
        state = (uint8_t)(state < 7u ? 7u : 10u);
    }
    ps = (uint32_t)after & e->pos_mask;
    price += p_bit(e, e->m.is_match[state][ps], 0) +
             p_lit(e, state, raw[after - 1u], raw[after], raw[from - 1u]);
    ps = (uint32_t)(after + 1u) & e->pos_mask;
    price += p_rep_prefix(e, 0, next_lit_state(state), ps) +
             p_len(e, &e->m.rep_len, extra - 2u, ps);
    while (*end < next)
        e->opt[++*end].price = ENC_INF_PRICE;
    if (price < e->opt[next].price) {
        e->opt[next].price = price;
        e->opt[next].prev = cur;
        e->opt[next].dist = dist;
        e->opt[next].len = (uint16_t)len;
    }
}

static void resume_matches(lz_enc *e, const uint8_t *raw, size_t size, size_t pos, uint32_t cur,
                           const lz_match *matches, uint32_t count, const uint32_t rep_len[4],
                           uint32_t *end)
{
    for (uint32_t i = 0; i < count; i++)
        resume_match(e, raw, size, pos, cur, matches[i].len, matches[i].dist + 4u, end);
    for (uint32_t i = 0; i < 4; i++)
        if (rep_len[i] >= 2u)
            resume_match(e, raw, size, pos, cur, rep_len[i], i, end);
}

static void init_model(enc_model *m, uint16_t initial)
{
    uint16_t *p = (uint16_t *)(void *)m;
    for (size_t i = 0; i < sizeof *m / sizeof *p; i++)
        p[i] = initial;
}

/* Contexts affect the probabilities, never the number or order of bits
   in the saved parse. Every replay therefore fits the same buffer. */
static void replay_words(lz_enc *e, const uint8_t *raw, size_t raw_len, const uint8_t *at,
                         unsigned lc, unsigned pb, uint8_t *properties)
{
    rc_enc *rc = &e->rc;
    uint8_t state = 0;
    uint32_t rep[4] = { 0 };
    e->lc = lc;
    e->lc_shift = 8u - lc;
    e->pos_mask = (1u << pb) - 1u;
    rc->count = 2;
    init_model(&e->m, CLARUS_LZ_TOTAL / 2);
    for (size_t pos = 0; pos < raw_len;) {
        uint32_t len = next_choice(&at);
        uint32_t dist = len ? next_choice(&at) : UINT32_MAX;
        if (!len)
            len = 1;
        emit_symbol(e, raw, pos, dist, len, &state, rep);
        pos += len;
    }
    /* Encode in reverse, overwriting only steps already consumed. A
       step can emit at most one word. Two extra words at the beginning
       hold the initial state for the forward decoder. */
    uint16_t *end = rc->steps + (size_t)rc->count, *dst = end;
    uint32_t x = CLARUS_LZ_BASE;
    for (size_t i = (size_t)rc->count; i-- > 2;) {
        unsigned step = rc->steps[i], p = step >> 1, bit = step & 1u;
        uint32_t freq = bit ? CLARUS_LZ_TOTAL - p : p;
        uint32_t limit = p ? freq << (32 - CLARUS_LZ_BITS) : 1u << 31;
        if (x >= limit) {
            *--dst = (uint16_t)x;
            x >>= 16;
        }
        if (p)
            x = ((x / freq) << CLARUS_LZ_BITS) + x % freq + (bit ? p : 0);
        else
            x = x * 2u + bit;
    }
    dst -= 2;
    size_t bytes = (size_t)(end - dst) * sizeof *dst;
    if (bytes < rc->len) {
        memcpy(dst, &x, sizeof x);
        memcpy(rc->buf, dst, bytes);
        rc->len = bytes;
        *properties = (uint8_t)(CLARUS_LZ_WORDS | (pb << 4) | lc);
    }
}

static void try_words(lz_enc *e, const uint8_t *raw, size_t raw_len, uint8_t *properties)
{
    rc_enc *rc = &e->rc;
    uint8_t *path = e->path;
    e->path = NULL;
    if (rc->count <= SIZE_MAX / sizeof *rc->steps - 2)
        rc->steps = malloc(((size_t)rc->count + 2) * sizeof *rc->steps);
    if (rc->steps) {
        unsigned lc = *properties & 15u, pb = *properties >> 4;
        replay_words(e, raw, raw_len, path, lc, pb, properties);
        /* Filtered columns start with four literal contexts. If
           pooling them in pairs helps, also test even/odd positions
           for streams with frequent two-byte fields. */
        if (lc == 2 && pb == 0) {
            size_t best = rc->len;
            replay_words(e, raw, raw_len, path, 1, 0, properties);
            if (rc->len < best)
                replay_words(e, raw, raw_len, path, 1, 1, properties);
        }
    }
    free(path);
    free(rc->steps);
}

int dc_lz_pack(const uint8_t *raw, size_t raw_len, unsigned lit_ctx, unsigned pos_bits,
               uint8_t **out, size_t *out_len, uint8_t *properties)
{
    lz_enc *e;
    uint8_t state = 0;
    uint32_t rep[4] = { 0, 0, 0, 0 };
    size_t pos = 0;

    if ((raw == NULL && raw_len != 0) || out == NULL || out_len == NULL ||
        lit_ctx > ENC_LC || pos_bits > ENC_PB || raw_len > UINT32_MAX)
        return -1;
    *out = NULL;
    *out_len = 0;
    if (properties)
        *properties = (uint8_t)((pos_bits << 4) | lit_ctx);
    if (raw_len == 0)
        return 0;

    e = dc_grow(NULL, sizeof *e);
    memset(e, 0, sizeof *e);
    e->lc = lit_ctx;
    e->lc_shift = 8u - lit_ctx;
    e->pos_mask = (1u << pos_bits) - 1u;
    init_model(&e->m, ENC_PROB_INIT);
    if (properties) {
        e->space = 4096;
        e->path = malloc(e->space);
    }
    for (uint32_t i = 0; i < (ENC_BIT_TOTAL >> 2); i++) {
        double prob = (double)(i * 4u + 2u) / (double)ENC_BIT_TOTAL;
        double bits = -log2(prob);

        e->prob_price[i] = (uint32_t)(bits * (double)(1u << ENC_PRICE_SHIFT) + 0.5);
    }
    e->rc.range = 0xFFFFFFFFu;
    e->rc.cache_size = 1;
    e->h2 = dc_grow(NULL, (size_t)(1u << ENC_H2_BITS) * sizeof *e->h2);
    e->h3 = dc_grow(NULL, (size_t)(1u << ENC_H3_BITS) * sizeof *e->h3);
    e->h4 = dc_grow(NULL, (size_t)(1u << ENC_H4_BITS) * sizeof *e->h4);
    size_t slots = raw_len < ENC_DICT_SIZE ? raw_len : ENC_DICT_SIZE;

    e->children = dc_grow(NULL, 2u * slots * sizeof *e->children);
    memset(e->h2, 0, (size_t)(1u << ENC_H2_BITS) * sizeof *e->h2);
    memset(e->h3, 0, (size_t)(1u << ENC_H3_BITS) * sizeof *e->h3);
    memset(e->h4, 0, (size_t)(1u << ENC_H4_BITS) * sizeof *e->h4);

    while (pos < raw_len) {
        lz_match ms[ENC_MAX_LEN];
        uint32_t nm = mf_find(e, raw, raw_len, pos, ms);
        size_t rem = raw_len - pos;
        size_t max_len = rem < ENC_MAX_LEN ? rem : ENC_MAX_LEN;
        uint32_t rep_lens[4] = { 0, 0, 0, 0 };
        uint32_t best_rep = 0, best_rep_len = 0;

        if (pos > 0) {
            for (uint32_t r = 0; r < 4u; r++) {
                if (rep[r] < pos) {
                    uint32_t rl = match_len_at(raw, pos, pos - 1u - rep[r], max_len);

                    rep_lens[r] = rl;
                    if (rl > best_rep_len) {
                        best_rep_len = rl;
                        best_rep = r;
                    }
                }
            }
        }
        /* Fast path: very long match (>= ENC_FAST_LEN bytes) or single trailing byte. */
        if (best_rep_len >= ENC_FAST_LEN && (nm == 0 || best_rep_len >= ms[nm - 1].len)) {
            emit_symbol(e, raw, pos, best_rep, best_rep_len, &state, rep);
            for (uint32_t k = 1; k < best_rep_len; k++)
                mf_skip(e, raw, raw_len, pos + k);
            pos += best_rep_len;
            continue;
        }
        if (nm > 0 && ms[nm - 1].len >= ENC_FAST_LEN) {
            uint32_t ml = ms[nm - 1].len, md = ms[nm - 1].dist;

            emit_symbol(e, raw, pos, md + 4u, ml, &state, rep);
            for (uint32_t k = 1; k < ml; k++)
                mf_skip(e, raw, raw_len, pos + k);
            pos += ml;
            continue;
        }
        if (nm == 0 && best_rep_len < 2u) {
            if (rep_lens[0] >= 1u) {
                uint32_t ps = (uint32_t)(pos & e->pos_mask);
                uint8_t pb = raw[pos - 1];
                uint8_t mb = raw[pos - 1u - rep[0]];
                uint32_t lp = p_bit(e, e->m.is_match[state][ps], 0) + p_lit(e, state, pb, raw[pos], mb);
                uint32_t sp = p_bit(e, e->m.is_match[state][ps], 1) + p_bit(e, e->m.is_rep[state], 1) +
                              p_bit(e, e->m.is_rep_g0[state], 0) + p_bit(e, e->m.is_rep0_long[state][ps], 0);

                if (sp < lp) {
                    emit_symbol(e, raw, pos, 0u, 1u, &state, rep);
                    pos++;
                    continue;
                }
            }
            emit_symbol(e, raw, pos, UINT32_MAX, 1u, &state, rep);
            pos++;
            continue;
        }

        /* Forward DP optimal parse starting at pos. */
        uint32_t len_end = best_rep_len;
        if (nm > 0 && ms[nm - 1].len > len_end)
            len_end = ms[nm - 1].len;
        if (len_end < 1u)
            len_end = 1u;
        for (uint32_t k = 0; k <= len_end; k++)
            e->opt[k].price = ENC_INF_PRICE;
        e->opt[0].price = 0;
        e->opt[0].state = state;
        memcpy(e->opt[0].rep, rep, sizeof rep);

        {
            uint32_t ps0 = (uint32_t)(pos & e->pos_mask);
            uint8_t pb0 = pos > 0 ? raw[pos - 1] : 0;
            uint8_t mb0 = (state >= 7u && rep[0] < pos) ? raw[pos - 1u - rep[0]] : 0;
            uint32_t lit_pr = p_bit(e, e->m.is_match[state][ps0], 0) + p_lit(e, state, pb0, raw[pos], mb0);

            e->opt[1].price = lit_pr;
            e->opt[1].prev = 0;
            e->opt[1].dist = UINT32_MAX;
            e->opt[1].len = 1;
            if (rep_lens[0] >= 1u) {
                uint32_t sp = p_bit(e, e->m.is_match[state][ps0], 1) + p_bit(e, e->m.is_rep[state], 1) +
                              p_bit(e, e->m.is_rep_g0[state], 0) + p_bit(e, e->m.is_rep0_long[state][ps0], 0);

                if (sp < e->opt[1].price) {
                    e->opt[1].price = sp;
                    e->opt[1].prev = 0;
                    e->opt[1].dist = 0u;
                    e->opt[1].len = 1;
                }
            }
            for (uint32_t r = 0; r < 4u; r++) {
                if (rep_lens[r] < 2u)
                    continue;
                uint32_t rpref = p_rep_prefix(e, r, state, ps0);

                for (uint32_t l = 2u; l <= rep_lens[r]; l++) {
                    uint32_t pr = rpref + p_len(e, &e->m.rep_len, l - 2u, ps0);

                    if (pr < e->opt[l].price) {
                        e->opt[l].price = pr;
                        e->opt[l].prev = 0;
                        e->opt[l].dist = r;
                        e->opt[l].len = (uint16_t)l;
                    }
                }
            }
            {
                uint32_t l = 2u;

                for (uint32_t mi = 0; mi < nm; mi++) {
                    while (l <= ms[mi].len) {
                        uint32_t pr = p_match(e, l, ms[mi].dist, state, ps0);

                        if (pr < e->opt[l].price) {
                            e->opt[l].price = pr;
                            e->opt[l].prev = 0;
                            e->opt[l].dist = ms[mi].dist + 4u;
                            e->opt[l].len = (uint16_t)l;
                        }
                        l++;
                    }
                }
            }
        }

        uint32_t cur = 0;
        resume_matches(e, raw, raw_len, pos, cur, ms, nm, rep_lens, &len_end);
        size_t mf_pos = pos + 1u;
        for (;;) {
            cur++;
            if (cur == len_end || cur >= ENC_OPT_N || pos + cur >= raw_len)
                break;
            update_node_state(e->opt, cur);
            size_t pcur = pos + cur;
            uint32_t c_nm = mf_find(e, raw, raw_len, pcur, ms);
            mf_pos = pcur + 1u;
            size_t crem = raw_len - pcur;
            size_t cmax = crem < ENC_MAX_LEN ? crem : ENC_MAX_LEN;
            uint32_t c_price = e->opt[cur].price;
            uint8_t c_st = e->opt[cur].state;
            uint32_t *c_rep = e->opt[cur].rep;
            uint32_t ps = (uint32_t)(pcur & e->pos_mask);
            uint32_t c_best_rep = 0, c_best_rlen = 0;
            uint32_t c_rlens[4] = { 0, 0, 0, 0 };

            for (uint32_t r = 0; r < 4u; r++) {
                if (c_rep[r] < pcur) {
                    uint32_t rl = match_len_at(raw, pcur, pcur - 1u - c_rep[r], cmax);

                    c_rlens[r] = rl;
                    if (rl > c_best_rlen) {
                        c_best_rlen = rl;
                        c_best_rep = r;
                    }
                }
            }
            if ((c_best_rlen >= ENC_FAST_LEN || (c_nm > 0 && ms[c_nm - 1].len >= ENC_FAST_LEN)) && cur < ENC_OPT_N) {
                uint32_t take_len = c_best_rlen;
                uint32_t take_dist = c_best_rep;

                if (c_nm > 0 && ms[c_nm - 1].len > take_len) {
                    take_len = ms[c_nm - 1].len;
                    take_dist = ms[c_nm - 1].dist + 4u;
                }
                while (len_end < cur + take_len)
                    e->opt[++len_end].price = ENC_INF_PRICE;
                e->opt[cur + take_len].price = c_price;
                e->opt[cur + take_len].prev = cur;
                e->opt[cur + take_len].dist = take_dist;
                e->opt[cur + take_len].len = (uint16_t)take_len;
                cur += take_len;
                break;
            }
            /* Literal */
            {
                uint8_t pb = raw[pcur - 1];
                uint8_t mb = (c_st >= 7u && c_rep[0] < pcur) ? raw[pcur - 1u - c_rep[0]] : 0;
                uint32_t pr = c_price + p_bit(e, e->m.is_match[c_st][ps], 0) +
                              p_lit(e, c_st, pb, raw[pcur], mb);

                if (cur + 1u > len_end)
                    e->opt[++len_end].price = ENC_INF_PRICE;
                if (pr < e->opt[cur + 1u].price) {
                    e->opt[cur + 1u].price = pr;
                    e->opt[cur + 1u].prev = cur;
                    e->opt[cur + 1u].dist = UINT32_MAX;
                    e->opt[cur + 1u].len = 1;
                } else {
                    /* A cheaper prefix may have lost our repeat distance. */
                    resume_match(e, raw, raw_len, pcur, cur, 0, UINT32_MAX, &len_end);
                }
            }
            /* Shortrep */
            if (c_rlens[0] >= 1u) {
                uint32_t sp = c_price + p_bit(e, e->m.is_match[c_st][ps], 1) +
                              p_bit(e, e->m.is_rep[c_st], 1) +
                              p_bit(e, e->m.is_rep_g0[c_st], 0) +
                              p_bit(e, e->m.is_rep0_long[c_st][ps], 0);

                if (sp < e->opt[cur + 1u].price) {
                    e->opt[cur + 1u].price = sp;
                    e->opt[cur + 1u].prev = cur;
                    e->opt[cur + 1u].dist = 0u;
                    e->opt[cur + 1u].len = 1;
                }
            }
            /* Rep matches */
            for (uint32_t r = 0; r < 4u; r++) {
                if (c_rlens[r] < 2u)
                    continue;
                uint32_t rpref = c_price + p_rep_prefix(e, r, c_st, ps);

                while (len_end < cur + c_rlens[r])
                    e->opt[++len_end].price = ENC_INF_PRICE;
                for (uint32_t l = 2u; l <= c_rlens[r]; l++) {
                    uint32_t pr = rpref + p_len(e, &e->m.rep_len, l - 2u, ps);

                    if (pr < e->opt[cur + l].price) {
                        e->opt[cur + l].price = pr;
                        e->opt[cur + l].prev = cur;
                        e->opt[cur + l].dist = r;
                        e->opt[cur + l].len = (uint16_t)l;
                    }
                }
            }
            resume_matches(e, raw, raw_len, pcur, cur, ms, c_nm, c_rlens, &len_end);
            /* Normal matches */
            if (c_nm > 0) {
                uint32_t l = 2u;

                while (len_end < cur + ms[c_nm - 1].len)
                    e->opt[++len_end].price = ENC_INF_PRICE;
                for (uint32_t mi = 0; mi < c_nm; mi++) {
                    while (l <= ms[mi].len) {
                        uint32_t pr = c_price + p_match(e, l, ms[mi].dist, c_st, ps);

                        if (pr < e->opt[cur + l].price) {
                            e->opt[cur + l].price = pr;
                            e->opt[cur + l].prev = cur;
                            e->opt[cur + l].dist = ms[mi].dist + 4u;
                            e->opt[cur + l].len = (uint16_t)l;
                        }
                        l++;
                    }
                }
            }
        }

        /* Backtrack optimal path from cur down to 0, then emit forward. */
        {
            uint32_t steps = 0, x = cur;

            while (x > 0) {
                uint32_t span = x - e->opt[x].prev;
                if (span > e->opt[x].len) {
                    /* Backwards order. Each symbol consumes at least
                       one byte, so steps is bounded by the input span. */
                    e->path_dist[steps] = 0;
                    e->path_len[steps++] = (uint16_t)(span - e->opt[x].len - 1u);
                    e->path_dist[steps] = UINT32_MAX;
                    e->path_len[steps++] = 1;
                }
                if (e->opt[x].len != 0) {
                    e->path_dist[steps] = e->opt[x].dist;
                    e->path_len[steps++] = e->opt[x].len;
                }
                x = e->opt[x].prev;
            }
            for (uint32_t s = steps; s-- > 0;) {
                emit_symbol(e, raw, pos, e->path_dist[s], e->path_len[s], &state, rep);
                pos += e->path_len[s];
            }
            while (mf_pos < pos)
                mf_skip(e, raw, raw_len, mf_pos++);
        }
    }

    for (int i = 0; i < 5; i++)
        rc_shift_low(&e->rc);
    free(e->h2);
    free(e->h3);
    free(e->h4);
    free(e->children);
    if (e->path)
        try_words(e, raw, raw_len, properties);
    *out = e->rc.buf;
    *out_len = e->rc.len;
    free(e);
    return 0;
}

int dc_lzma_encode_ex(const uint8_t *raw, size_t raw_len, unsigned lit_ctx, unsigned pos_bits,
                      uint8_t **out, size_t *out_len)
{
    return dc_lz_pack(raw, raw_len, lit_ctx, pos_bits, out, out_len, NULL);
}

int dc_lzma_encode(const uint8_t *raw, size_t raw_len, uint8_t **out, size_t *out_len)
{
    return dc_lzma_encode_ex(raw, raw_len, ENC_LC, ENC_PB, out, out_len);
}
