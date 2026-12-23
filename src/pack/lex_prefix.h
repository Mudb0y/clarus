/*
 * pack/lex_prefix.h -- private blocked pronouncing dictionary.
 * Same spelling records as CLLX 2. Keep the syllable and phone
 * symbols packed through lookup, restarting at each block head.
 */
#ifndef CLARUS_PACK_LEX_PREFIX_H
#define CLARUS_PACK_LEX_PREFIX_H

#include <string.h>
#include "base/base.h"

enum { CLARUS_LX_PREFIX_VERSION = 3, CLARUS_LX_PHONES = 31 };

typedef struct clarus_lx_prefix {
    uint8_t n;
    uint8_t phone[CLARUS_LX_PHONES];
} clarus_lx_prefix;

/* Six low bits hold a phone. An optional .0, .1 or .2 immediately
   before that phone occupies the two high bits. A different notation
   keeps the original uncompressed representation. */
static inline unsigned clarus_pack_phones(const uint8_t *p, unsigned len, uint8_t *out, unsigned cap)
{
    unsigned n = 0;
    for (unsigned j = 0; j < len; j++) {
        unsigned stress = 0;
        if (p[j] == '.') {
            if (j + 2 >= len || p[j + 1] < '0' || p[j + 1] > '2')
                return 0;
            stress = 1u + p[j + 1] - '0';
            j += 2;
        }
        if (p[j] < 64 || p[j] >= 128 || n == cap)
            return 0;
        out[n++] = (uint8_t)((stress << 6) | (p[j] - 64u));
    }
    return n;
}

/* Read a block entry. Return the header size, or zero on truncation
   or invalid counts. Each caller checks its own available prefix. */
static inline unsigned clarus_prefix_span(const uint8_t *src, size_t room,
                                          unsigned *keep, unsigned *add, bool *more)
{
    if (!room)
        return 0;
    unsigned h = src[0] & 127u, bytes = h == 127 ? 3 : 1;
    if (room < bytes)
        return 0;
    *more = (src[0] & 128u) != 0;
    *keep = bytes == 3 ? src[1] : h >> 4;
    *add = bytes == 3 ? src[2] : h & 15u;
    if (!(*keep + *add) || *keep + *add > CLARUS_LX_PHONES || *add > room - bytes)
        return 0;
    return bytes;
}

/* Return the number of bytes written, or zero on an unsupported entry.
   The high bit announces a following variant of the same word. */
static inline unsigned clarus_prefix_suffix(const uint8_t *suffix, unsigned keep, unsigned add,
                                            bool more, uint8_t *out, size_t room)
{
    unsigned h = keep < 8 && add < 16 ? keep * 16u + add : 127;
    unsigned bytes = h == 127 ? 3 : 1;
    if (bytes + add > room)
        return 0;
    out[0] = (uint8_t)(h | (more ? 128u : 0));
    if (bytes == 3) {
        out[1] = (uint8_t)keep;
        out[2] = (uint8_t)add;
    }
    memcpy(out + bytes, suffix, add);
    return bytes + add;
}

static inline unsigned clarus_prefix_packed(clarus_lx_prefix *prev, const uint8_t *phone,
                                            unsigned n, bool more, uint8_t *out, size_t room)
{
    unsigned keep = 0;
    while (keep < n && keep < prev->n && phone[keep] == prev->phone[keep])
        keep++;
    unsigned add = n - keep;
    unsigned bytes = clarus_prefix_suffix(phone + keep, keep, add, more, out, room);
    if (!bytes)
        return 0;
    memcpy(prev->phone + keep, phone + keep, add);
    prev->n = (uint8_t)n;
    return bytes;
}

static inline unsigned clarus_prefix_entry(clarus_lx_prefix *prev, const uint8_t *p,
                                           unsigned len, bool more, uint8_t *out, size_t room)
{
    uint8_t phone[CLARUS_LX_PHONES];
    unsigned n = clarus_pack_phones(p, len, phone, sizeof phone);
    if (!n)
        return 0;
    return clarus_prefix_packed(prev, phone, n, more, out, room);
}

#endif
