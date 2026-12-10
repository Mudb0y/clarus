/*
 * tests/unit/t_pack_filter.c -- unit tests for CF01 pre-LZMA1 section decoding (pack/filter.h).
 *
 * Tests RAW and CLM2 reconstruction, exact byte-for-byte fidelity, alignment padding, truncation
 * at every offset, invalid codec/magic handling, and random bit-flip damage fuzzing.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "pack/clm_int.h"
#include "pack/filter.h"
#include "test.h"

static void put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static uint32_t rng_s = 0x13579BDFu;
static uint32_t rnd(void)
{
    rng_s = rng_s * 1664525u + 1013904223u;
    return rng_s >> 8;
}

int main(void)
{
    /* Build a small exact CLM format-2 blob:
       - NODE: internal IN(feat=2, set=0, jump=2) -> [internal LT(feat=31->35, arg=4, jump=0) -> L(5), L(100)] , L(-10)
         Bytes:
           LT node:  0xBF, 35, 0x08 (zz(4)), 0x00 (jump=1-1=0)  [4 bytes]
           L(5):     0x05                                        [1 byte]
           L(100):   0x30, 52 (48+52=100)                        [2 bytes]
           Left subtree of root = 4 + 1 + 2 = 7 bytes -> root jump = 6!
           Root IN:  0x82 (IN, feat=2), 0x00 (set=0), 0x06 (jump=6) [3 bytes]
           L(-10):   0x7D, 0xF6, 0xFF                            [3 bytes]
         Total NODE bytes = 3 + 7 + 3 = 13 bytes (padded to 16).
       - SET: 2 clm_set_v2 entries (nbits=10, nloose=0, bits=0; nbits=33, nloose=1, bits=1) -> 16 bytes
       - BITS: 4 uint32_t words -> 16 bytes
       - RECOFF: 3 uint32_t {0, 2, 5} -> 12 bytes
       - RECVAL: 5 int16_t {10, -20, 300, -400, 5000} -> 10 bytes (padded to 12)
       Total CLMB size = 128 + 16 + 16 + 16 + 12 + 12 = 200 bytes. */
    static const uint8_t want_node[13] = {
        0x82, 0x00, 0x06,
        0xBF, 35, 0x08, 0x00,
        0x05,
        0x30, 52,
        0x7D, 0xF6, 0xFF,
    };
    uint8_t clm[200];
    uint8_t raw_pool[208]; /* 8-byte RAW ("hello") + 200-byte CLMB */
    uint8_t cf[512];
    size_t cflen = 0;
    uint8_t out[208];

    memset(clm, 0, sizeof clm);
    memcpy(clm, CLM_MAGIC, 4);
    put32(clm + 4, CLARUS_CLM_FORMAT);
    put32(clm + 8, sizeof clm);
    put32(clm + 12, 0x12345678u);
    /* NODE at 128, n=13 */
    put32(clm + 16 + CLM_T_NODE * 8, 128);   put32(clm + 20 + CLM_T_NODE * 8, 13);
    /* SET at 144, n=2 */
    put32(clm + 16 + CLM_T_SET * 8, 144);    put32(clm + 20 + CLM_T_SET * 8, 2);
    /* BITS at 160, n=4 */
    put32(clm + 16 + CLM_T_BITS * 8, 160);   put32(clm + 20 + CLM_T_BITS * 8, 4);
    /* RECOFF at 176, n=3 */
    put32(clm + 16 + CLM_T_RECOFF * 8, 176); put32(clm + 20 + CLM_T_RECOFF * 8, 3);
    /* RECVAL at 188, n=5 */
    put32(clm + 16 + CLM_T_RECVAL * 8, 188); put32(clm + 20 + CLM_T_RECVAL * 8, 5);

    memcpy(clm + 128, want_node, sizeof want_node);
    put16(clm + 144, 10); put16(clm + 146, 0); put32(clm + 148, 0);
    put16(clm + 152, 33); put16(clm + 154, 1); put32(clm + 156, 1);
    put32(clm + 160, 0x55u); put32(clm + 164, 0xAAu); put32(clm + 168, 0x01u); put32(clm + 172, 9999u);
    put32(clm + 176, 0); put32(clm + 180, 2); put32(clm + 184, 5);
    {
        static const int16_t rv[5] = { 10, -20, 300, -400, 5000 };

        for (int i = 0; i < 5; i++)
            put16(clm + 188 + (size_t)i * 2u, (uint16_t)rv[i]);
    }

    memset(raw_pool, 0, sizeof raw_pool);
    memcpy(raw_pool, "hello", 5);
    memcpy(raw_pool + 8, clm, sizeof clm);

    /* Build corresponding CF01 stream manually (2 sections: RAW(5) + CLM2(200)). */
    {
        uint8_t clm2[300];
        size_t p = 0;

        memcpy(clm2 + p, clm, 128); p += 128;
        put32(clm2 + p, 5); p += 4; /* n_nodes = 5 (2 internal, 3 leaves) */
        put32(clm2 + p, 2); p += 4; /* n_int = 2 */
        put32(clm2 + p, 3); p += 4; /* len_op: 0x82, 0xBF, 35 */
        put32(clm2 + p, 1); p += 4; /* len_in: 0x00 */
        put32(clm2 + p, 1); p += 4; /* len_lt: 0x08 */
        put32(clm2 + p, 0); p += 4; /* len_eq */
        put32(clm2 + p, 6); p += 4; /* len_lf: 0x05, 0x30, 52, 0x7D, 0xF6, 0xFF */
        /* is_leaf_bits: 0, 0, 1, 1, 1 -> 0b00111000 = 0x38 */
        clm2[p++] = 0x38;
        /* op_p */
        clm2[p++] = 0x82; clm2[p++] = 0xBF; clm2[p++] = 35;
        /* in_p, lt_p */
        clm2[p++] = 0x00;
        clm2[p++] = 0x08;
        /* lf_p */
        clm2[p++] = 0x05; clm2[p++] = 0x30; clm2[p++] = 52;
        clm2[p++] = 0x7D; clm2[p++] = 0xF6; clm2[p++] = 0xFF;
        /* SET: nbits=[10, 33], nloose=[0, 1] */
        clm2[p++] = 10; clm2[p++] = 33; clm2[p++] = 0; clm2[p++] = 1;
        /* RECOFF deltas: 0, 2, 3 */
        clm2[p++] = 0; clm2[p++] = 2; clm2[p++] = 3;
        /* RECVAL split: lo[5], hi[5] */
        for (int i = 0; i < 5; i++)
            clm2[p++] = clm[188 + (size_t)i * 2u];
        for (int i = 0; i < 5; i++)
            clm2[p++] = clm[188 + (size_t)i * 2u + 1u];
        /* Remaining tables: BITS (16 bytes) */
        memcpy(clm2 + p, clm + 160, 16); p += 16;

        memcpy(cf + cflen, CLARUS_PK_FILT_MAGIC, 4); cflen += 4;
        put32(cf + cflen, 2); cflen += 4;
        cf[cflen++] = CLARUS_PK_CODEC_RAW;  put32(cf + cflen, 5);   cflen += 4; put32(cf + cflen, 5);            cflen += 4;
        cf[cflen++] = CLARUS_PK_CODEC_CLM2; put32(cf + cflen, 200); cflen += 4; put32(cf + cflen, (uint32_t)p);  cflen += 4;
        memcpy(cf + cflen, "hello", 5); cflen += 5;
        memcpy(cf + cflen, clm2, p);    cflen += p;
    }

    /* Argument checks */
    CHECK_EQ(clarus_pk_unfilter(NULL, 10, out, sizeof out), CLARUS_E_ARG);
    CHECK_EQ(clarus_pk_unfilter(cf, cflen, NULL, sizeof out), CLARUS_E_ARG);
    CHECK_EQ(clarus_pk_unfilter(cf, cflen, out, sizeof out - 1), CLARUS_E_DATA);

    /* Exact roundtrip */
    memset(out, 0xCC, sizeof out);
    CHECK_EQ(clarus_pk_unfilter(cf, cflen, out, sizeof out), CLARUS_OK);
    CHECK(memcmp(out, raw_pool, sizeof raw_pool) == 0);

    /* Bad magic & bad codec */
    {
        uint8_t bad[512];

        memcpy(bad, cf, cflen);
        bad[0] = 'X';
        CHECK_EQ(clarus_pk_unfilter(bad, cflen, out, sizeof out), CLARUS_E_DATA);

        memcpy(bad, cf, cflen);
        bad[8] = 99;
        CHECK_EQ(clarus_pk_unfilter(bad, cflen, out, sizeof out), CLARUS_E_DATA);
    }

    /* Every truncation must fail cleanly */
    for (size_t cut = 0; cut < cflen; cut++)
        CHECK_EQ(clarus_pk_unfilter(cf, cut, out, sizeof out), CLARUS_E_DATA);

    /* Random single-bit damage fuzzing */
    {
        uint8_t dmg[512];

        for (int round = 0; round < 1000; round++) {
            int rc;

            memcpy(dmg, cf, cflen);
            dmg[rnd() % cflen] ^= (uint8_t)(1u << (rnd() % 8));
            rc = clarus_pk_unfilter(dmg, cflen, out, sizeof out);
            CHECK(rc == CLARUS_OK || rc == CLARUS_E_DATA);
        }
    }

    return clarus_test_end();
}
