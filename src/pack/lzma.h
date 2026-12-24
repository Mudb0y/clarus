/*
 * pack/lzma.h -- pure-C11 raw LZMA1 decompressor (lc=3, lp=0, pb=2).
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
   A chunk can set aside runs of already coded data. */
enum { CLARUS_LZ_LITERALS = 0x40 };
int clarus_lz_unpack(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_len,
                     uint8_t properties);

#endif /* CLARUS_PACK_LZMA_H */
