/*
 * pack/lzma.h -- raw LZMA1 and embedded family decompression.
 *
 * Decodes standard raw LZMA1 bitstreams (no container header, exact uncompressed size known
 * from the pack bundle directory) with zero external dependencies and small stack usage.
 *
 * Layer 1.
 */
#ifndef CLARUS_PACK_LZMA_H
#define CLARUS_PACK_LZMA_H

#include "base/base.h"

/*
 * Decompresses raw LZMA1 stream src[0..src_len) (lc=3, lp=0, pb=2) into dst[0..dst_len).
 * Returns CLARUS_E_OK on exact decode, CLARUS_E_ARG on NULL pointers, CLARUS_E_NOMEM if the
 * probability table cannot be allocated, or CLARUS_E_DATA if the stream is truncated or malformed.
 */
int clarus_lzma_decode(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_len);

/* Configurable raw LZMA1 decoder (0 <= lc <= 3, lp=0, 0 <= pb <= 2). */
int clarus_lzma_decode_ex(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_len,
                          unsigned lc, unsigned pb);

/* Embedded chunks store lc in the low nibble, pb in bits 4 and 5.
   The flags are independent of each other and of the LZ parse. */
enum {
    CLARUS_LZ_LITERALS = 0x40,
    CLARUS_LZ_WORDS = 0x80,
    CLARUS_LZ_BITS = 13,
    CLARUS_LZ_TOTAL = 1u << CLARUS_LZ_BITS,
    CLARUS_LZ_BASE = 1u << 16
};

/* Move a thirty-second of the way toward the observed bit, rounding
   toward the previous frequency. Both counts stay at least 31. */
static inline uint16_t clarus_lz_update(unsigned p, unsigned bit)
{
    return (uint16_t)((31u * p + (bit ? 31u : CLARUS_LZ_TOTAL)) >> 5);
}

int clarus_lz_unpack(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_len,
                     uint8_t properties);

#endif /* CLARUS_PACK_LZMA_H */
