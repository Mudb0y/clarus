/*
 * pack/lzma.c -- raw LZMA1 and embedded family decompression.
 *
 * Both encodings share the same literal, length and distance grammar.
 * The standard range decoder uses 11-bit frequencies. Embedded chunks
 * can use binary rANS with 13-bit frequencies and 16-bit refills.
 * The probability tables live on the heap in both cases.
 */
#include <stdlib.h>
#include <string.h>

#include "pack/lzma.h"

enum {
    LZ_NUM_STATES    = 12,
    LZ_PB            = 2,
    LZ_NUM_POS_STATES = 1 << LZ_PB,
    LZ_POS_MASK      = LZ_NUM_POS_STATES - 1,
    LZ_LC            = 3,
    LZ_LIT_STATES    = 1 << LZ_LC,
    LZ_BIT_BITS      = 11,
    LZ_BIT_TOTAL     = 1 << LZ_BIT_BITS,
    LZ_PROB_INIT     = LZ_BIT_TOTAL / 2,
    LZ_MOVE_BITS     = 5,
    LZ_TOP_VALUE     = 0x01000000u,
    LZ_SPEC_POS_N    = 115
};

typedef struct lz_len_dec {
    uint16_t choice;
    uint16_t choice2;
    uint16_t low[LZ_NUM_POS_STATES][8];
    uint16_t mid[LZ_NUM_POS_STATES][8];
    uint16_t high[256];
} lz_len_dec;

typedef struct lz_model {
    uint16_t   is_match[LZ_NUM_STATES][LZ_NUM_POS_STATES];
    uint16_t   is_rep[LZ_NUM_STATES];
    uint16_t   is_rep_g0[LZ_NUM_STATES];
    uint16_t   is_rep_g1[LZ_NUM_STATES];
    uint16_t   is_rep_g2[LZ_NUM_STATES];
    uint16_t   is_rep0_long[LZ_NUM_STATES][LZ_NUM_POS_STATES];
    uint16_t   pos_slot[4][64];
    uint16_t   spec_pos[LZ_SPEC_POS_N];
    uint16_t   align[16];
    lz_len_dec len;
    lz_len_dec rep_len;
    uint16_t   lit[LZ_LIT_STATES][0x300];
} lz_model;

typedef struct lz_rc {
    const uint8_t *next, *end;
    uint32_t       range;
    uint32_t       code;
    bool           overrun;
} lz_rc;

static inline void rc_norm(lz_rc *rc)
{
    if (rc->range < LZ_TOP_VALUE) {
        rc->range <<= 8;
        if (rc->next != rc->end) {
            rc->code = (rc->code << 8) | *rc->next++;
        } else {
            rc->code <<= 8;
            rc->overrun = true;
        }
    }
}

static inline uint32_t range_bit(lz_rc *rc, uint16_t *prob)
{
    uint32_t p = *prob;
    uint32_t bound = (rc->range >> LZ_BIT_BITS) * p;

    if (rc->code < bound) {
        rc->range = bound;
        *prob = (uint16_t)(p + ((LZ_BIT_TOTAL - p) >> LZ_MOVE_BITS));
        rc_norm(rc);
        return 0;
    }
    rc->range -= bound;
    rc->code -= bound;
    *prob = (uint16_t)(p - (p >> LZ_MOVE_BITS));
    rc_norm(rc);
    return 1;
}

/* A bit consumes at most 13 bits of state. One little-endian word
   always suffices and the input length was checked for evenness. */
static inline void refill_word(lz_rc *rc)
{
    if (rc->code < CLARUS_LZ_BASE) {
        if (rc->next == rc->end) {
            rc->overrun = true;
            return;
        }
        uint16_t word;
        memcpy(&word, rc->next, sizeof word);
        rc->code = (rc->code << 16) | word;
        rc->next += sizeof word;
    }
}

static inline uint32_t rc_bit(lz_rc *rc, uint16_t *prob)
{
    if (rc->range)
        return range_bit(rc, prob);
    uint32_t p = *prob, x = rc->code;
    uint32_t slot = x % CLARUS_LZ_TOTAL;
    unsigned bit = slot >= p;
    /* Count zeros through the current block. For a one, all those
       zeros precede x. For a zero, replace the last p with its slot. */
    uint32_t zeros = p * ((x >> CLARUS_LZ_BITS) + 1u);
    rc->code = bit ? x - zeros : zeros + slot - p;
    *prob = clarus_lz_update(p, bit);
    refill_word(rc);
    return bit;
}

static uint32_t rc_bittree(lz_rc *rc, uint16_t *probs, unsigned nbits)
{
    uint32_t m = 1;

    for (unsigned i = 0; i < nbits; i++)
        m = (m << 1) | rc_bit(rc, &probs[m]);
    return m - (1u << nbits);
}

/* Share the reverse traversal between short distances and alignment. */
static CLARUS_NOINLINE uint32_t rc_rev_bittree(lz_rc *rc, uint16_t *probs, unsigned nbits)
{
    uint32_t m = 1, sym = 0;

    for (unsigned i = 0; i < nbits; i++) {
        uint32_t bit = rc_bit(rc, &probs[m]);

        m = (m << 1) | bit;
        sym |= bit << i;
    }
    return sym;
}

static uint32_t rc_direct(lz_rc *rc, unsigned nbits)
{
    uint32_t v = 0;

    if (!rc->range) {
        for (unsigned i = 0; i < nbits; i++) {
            v = (v << 1) | (rc->code & 1u);
            rc->code >>= 1;
            refill_word(rc);
        }
        return v;
    }
    for (unsigned i = 0; i < nbits; i++) {
        uint32_t t;

        rc->range >>= 1;
        t = (rc->code - rc->range) >> 31;
        rc->code -= rc->range & (t - 1u);
        v = (v << 1) | (1u - t);
        rc_norm(rc);
    }
    return v;
}

static uint32_t decode_len(lz_rc *rc, lz_len_dec *ld, uint32_t pos_state)
{
    if (rc_bit(rc, &ld->choice) == 0)
        return rc_bittree(rc, ld->low[pos_state], 3);
    if (rc_bit(rc, &ld->choice2) == 0)
        return 8u + rc_bittree(rc, ld->mid[pos_state], 3);
    return 16u + rc_bittree(rc, ld->high, 8);
}

static int decode(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_len,
                  unsigned lc, unsigned pb, bool words)
{
    lz_model *m;
    lz_rc rc;
    uint32_t state = 0, rep0 = 0, rep1 = 0, rep2 = 0, rep3 = 0;
    uint32_t pos_mask;
    unsigned lc_shift;
    size_t out = 0;

    if ((src == NULL && src_len != 0) || (dst == NULL && dst_len != 0) ||
        lc > LZ_LC || pb > LZ_PB)
        return CLARUS_E_ARG;
    if (dst_len == 0)
        return words && src_len ? CLARUS_E_DATA : CLARUS_E_OK;
    if (words) {
        if (src_len < 4 || (src_len & 1u))
            return CLARUS_E_DATA;
        memcpy(&rc.code, src, 4);
        if (rc.code < CLARUS_LZ_BASE)
            return CLARUS_E_DATA;
        rc.next = src + 4;
        /* A normalized LZMA1 range is always positive. */
        rc.range = 0;
    } else if (src_len < 5 || src[0] != 0) {
        return CLARUS_E_DATA;
    } else {
        rc.next = src + 5;
        rc.range = UINT32_MAX;
        rc.code = ((uint32_t)src[1] << 24) | ((uint32_t)src[2] << 16) |
                  ((uint32_t)src[3] << 8) | (uint32_t)src[4];
    }
    rc.end = src + src_len;
    rc.overrun = false;

    pos_mask = (1u << pb) - 1u;
    /* With no context bits, shifting the promoted byte by eight selects table zero. */
    lc_shift = 8u - lc;

    m = malloc(sizeof *m);
    if (m == NULL)
        return CLARUS_E_NOMEM;
    {
        uint16_t *p = (uint16_t *)(void *)m;
        size_t n = sizeof(*m) / sizeof(*p);

        for (size_t i = 0; i < n; i++)
            p[i] = words ? CLARUS_LZ_TOTAL / 2 : LZ_PROB_INIT;
    }

    while (out < dst_len) {
        uint32_t pos_state = (uint32_t)(out & pos_mask);

        if (rc_bit(&rc, &m->is_match[state][pos_state]) == 0) {
            uint8_t prev = out > 0 ? dst[out - 1] : 0;
            uint16_t *lprobs = m->lit[(unsigned)prev >> lc_shift];
            uint32_t sym = 1;

            if (state >= 7) {
                uint32_t match_byte;

                if (rep0 >= out) {
                    free(m);
                    return CLARUS_E_DATA;
                }
                match_byte = dst[out - 1u - rep0];
                do {
                    uint32_t mbit = (match_byte >> 7) & 1u;
                    uint32_t bit;

                    match_byte <<= 1;
                    bit = rc_bit(&rc, &lprobs[((1u + mbit) << 8) + sym]);
                    sym = (sym << 1) | bit;
                    if (mbit != bit)
                        break;
                } while (sym < 0x100u);
            }
            while (sym < 0x100u)
                sym = (sym << 1) | rc_bit(&rc, &lprobs[sym]);
            dst[out++] = (uint8_t)sym;
            state = state < 4 ? 0 : state < 10 ? state - 3 : state - 6;
        } else {
            uint32_t len;

            if (rc_bit(&rc, &m->is_rep[state]) != 0) {
                if (out == 0) {
                    free(m);
                    return CLARUS_E_DATA;
                }
                if (rc_bit(&rc, &m->is_rep_g0[state]) == 0) {
                    if (rc_bit(&rc, &m->is_rep0_long[state][pos_state]) == 0) {
                        if (rep0 >= out) {
                            free(m);
                            return CLARUS_E_DATA;
                        }
                        dst[out] = dst[out - 1u - rep0];
                        out++;
                        state = state < 7 ? 9 : 11;
                        if (rc.overrun) {
                            free(m);
                            return CLARUS_E_DATA;
                        }
                        continue;
                    }
                } else {
                    uint32_t dist;

                    if (rc_bit(&rc, &m->is_rep_g1[state]) == 0) {
                        dist = rep1;
                    } else {
                        if (rc_bit(&rc, &m->is_rep_g2[state]) == 0) {
                            dist = rep2;
                        } else {
                            dist = rep3;
                            rep3 = rep2;
                        }
                        rep2 = rep1;
                    }
                    rep1 = rep0;
                    rep0 = dist;
                }
                len = decode_len(&rc, &m->rep_len, pos_state);
                state = state < 7 ? 8 : 11;
            } else {
                uint32_t len_state, slot, dist;

                rep3 = rep2;
                rep2 = rep1;
                rep1 = rep0;
                len = decode_len(&rc, &m->len, pos_state);
                state = state < 7 ? 7 : 10;
                len_state = len < 4 ? len : 3;
                slot = rc_bittree(&rc, m->pos_slot[len_state], 6);
                if (slot < 4) {
                    dist = slot;
                } else {
                    unsigned ndir = (slot >> 1) - 1u;

                    dist = (2u | (slot & 1u)) << ndir;
                    if (slot < 14) {
                        dist += rc_rev_bittree(&rc, m->spec_pos + dist - slot, ndir);
                    } else {
                        if (ndir >= 31) {
                            free(m);
                            return CLARUS_E_DATA;
                        }
                        dist += rc_direct(&rc, ndir - 4u) << 4;
                        dist += rc_rev_bittree(&rc, m->align, 4);
                    }
                }
                if (dist == 0xFFFFFFFFu) {
                    free(m);
                    return CLARUS_E_DATA;
                }
                rep0 = dist;
            }
            len += 2u;
            if (rep0 >= out || len > dst_len - out) {
                free(m);
                return CLARUS_E_DATA;
            }
            for (uint32_t k = 0; k < len; k++) {
                dst[out] = dst[out - 1u - rep0];
                out++;
            }
        }
        if (rc.overrun) {
            free(m);
            return CLARUS_E_DATA;
        }
    }
    free(m);
    if (words && (rc.next != rc.end || rc.code != CLARUS_LZ_BASE))
        return CLARUS_E_DATA;
    return CLARUS_E_OK;
}

int clarus_lzma_decode_ex(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_len,
                          unsigned lc, unsigned pb)
{
    return decode(src, src_len, dst, dst_len, lc, pb, false);
}

int clarus_lzma_decode(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_len)
{
    return clarus_lzma_decode_ex(src, src_len, dst, dst_len, LZ_LC, LZ_PB);
}

static uint32_t read_size(const uint8_t *p)
{
    uint32_t size;
    memcpy(&size, p, sizeof size);
    return size;
}

int clarus_lz_unpack(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_len,
                     uint8_t properties)
{
    unsigned lc = properties & 15u, pb = (properties >> 4) & 3u;
    bool words = (properties & CLARUS_LZ_WORDS) != 0;
    if (!(properties & CLARUS_LZ_LITERALS))
        return decode(src, src_len, dst, dst_len, lc, pb, words);
    if (!src || !dst || src_len < 8)
        return CLARUS_E_DATA;
    size_t gap = read_size(src), start = read_size(src + 4);
    if (!gap || gap >= dst_len || start < 8 || start >= src_len || gap > start - 8)
        return CLARUS_E_DATA;

    /* Expand at the end of the destination. Each insertion closes
       the gap by its own length. The last tail is already in place. */
    int rc = decode(src + start, src_len - start, dst + gap, dst_len - gap, lc, pb, words);
    if (rc != CLARUS_E_OK)
        return rc;
    size_t out = 0, pos = 8;
    while (pos < start) {
        if (start - pos < 8)
            return CLARUS_E_DATA;
        size_t off = read_size(src + pos), len = read_size(src + pos + 4);
        pos += 8;
        if (off < out || off > dst_len - gap || !len || len > gap || len > start - pos)
            return CLARUS_E_DATA;
        memmove(dst + out, dst + out + gap, off - out);
        memcpy(dst + off, src + pos, len);
        gap -= len;
        pos += len;
        out = off + len;
    }
    return gap ? CLARUS_E_DATA : CLARUS_E_OK;
}
