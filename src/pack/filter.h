/*
 * pack/filter.h -- invertible pre-LZMA1 section codecs for bundled embedded language packs.
 *
 * The build tool (tools/datac/dc_filter.c) transforms structured pack sections into more
 * compressible byte streams before LZMA1 compression; the runtime (src/pack/filter.c) reverses
 * the transform once per language family when decompressing its chunk, reconstructing the exact
 * byte-for-byte original section pool so runtime readers stay unchanged and zero-overhead.
 *
 * Layer 1.
 */
#ifndef CLARUS_PACK_FILTER_H
#define CLARUS_PACK_FILTER_H

#include "base/base.h"

#define CLARUS_PK_FILT_MAGIC "CF01"

enum {
    CLARUS_PK_CODEC_RAW      = 0,
    CLARUS_PK_CODEC_CLM2     = 1,
    CLARUS_PK_CODEC_TABLE_V2 = 2,
    CLARUS_PK_CODEC_LEX_V2   = 3
};

/*
 * Reconstructs the exact uncompressed 8-byte-aligned section pool dst[0..dst_len) from a CF01
 * pre-filtered stream src[0..src_len). Returns CLARUS_E_OK, CLARUS_E_ARG, CLARUS_E_NOMEM, or
 * CLARUS_E_DATA.
 */
int clarus_pk_unfilter(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_len);

#endif /* CLARUS_PACK_FILTER_H */
