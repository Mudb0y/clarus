/*
 * tests/unit/t_pack_filter.c -- unit tests for CF01 and CF02 decoding (pack/filter.h).
 *
 * Tests RAW, CLM2 and TREE (models of formats 2 through 7), TABLE_V2 (including matrix,
 * compact-dict and semipipe), and LEX_V2 reconstruction, exact byte-for-byte fidelity, alignment
 * padding, truncation at every offset, invalid codec/magic handling, and bit-flip damage fuzzing.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "pack/clm_int.h"
#include "pack/filter.h"
#include "pack/lex_letters.h"
#include "pack/lex_rewrite.h"
#include "pack/schema.h"
#include "pack/tree.h"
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

static void fuzz_cf01(const uint8_t *cf, size_t cflen, const uint8_t *want, size_t want_len, int rounds)
{
    uint8_t *out = malloc(want_len);
    uint8_t *dmg = malloc(cflen);

    CHECK(out != NULL && dmg != NULL);
    memset(out, 0xCC, want_len);
    CHECK_EQ(clarus_pk_unfilter(cf, cflen, out, want_len), CLARUS_E_OK);
    CHECK(memcmp(out, want, want_len) == 0);

    for (size_t cut = 0; cut < cflen; cut++)
        CHECK_EQ(clarus_pk_unfilter(cf, cut, out, want_len), CLARUS_E_DATA);

    for (int r = 0; r < rounds; r++) {
        int rc;

        memcpy(dmg, cf, cflen);
        dmg[rnd() % cflen] ^= (uint8_t)(1u << (rnd() % 8));
        rc = clarus_pk_unfilter(dmg, cflen, out, want_len);
        CHECK(rc == CLARUS_E_OK || rc == CLARUS_E_DATA);
    }
    free(dmg);
    free(out);
}

/* Formats 3 through 5 extend the format 2 header by eight bytes and add
   CLM_T_YES. The filter leaves that table out and the decoder restores it. */
static void test_clm2(uint32_t format)
{
    const size_t D = clm_hdr_size(format) - 128u;         /* how much later the tables lie */
    const bool rows = format == CLARUS_CLM_FORMAT_ROWS;
    const uint32_t ranks = rows ? 3u : format == CLARUS_CLM_FORMAT ? 2u : format == CLARUS_CLM_FORMAT_INDEXED ? 1u : 0u;
    const size_t clm_len = 200u + D + 4u * ranks;
    const size_t pool_len = 8u + ((clm_len + 7u) & ~(size_t)7u);
    static const uint8_t want_node[13] = {
        0x82, 0x00, 0x06,
        0xBF, 35, 0x08, 0x00,
        0x05,
        0x30, 52,
        0x7D, 0xF6, 0xFF,
    };
    static const uint8_t want_rows[] = {
        0x82, 0x00, 0xBF, 35, 0x08, 0x05, 0x30, 52, 0x7D, 0xF6, 0xFF,
    };
    uint8_t clm[224], raw_pool[232], cf[512], out[232];
    size_t cflen = 0;

    memset(clm, 0, sizeof clm);
    memcpy(clm, CLM_MAGIC, 4);
    put32(clm + 4, format);
    put32(clm + 8, (uint32_t)clm_len);
    put32(clm + 12, 0x12345678u);
    put32(clm + 16 + CLM_T_NODE * 8, (uint32_t)(128 + D)); put32(clm + 20 + CLM_T_NODE * 8, rows ? 11 : 13);
    put32(clm + 16 + CLM_T_SET * 8, (uint32_t)(144 + D)); put32(clm + 20 + CLM_T_SET * 8, 2);
    put32(clm + 16 + CLM_T_BITS * 8, (uint32_t)(160 + D)); put32(clm + 20 + CLM_T_BITS * 8, 4);
    put32(clm + 16 + CLM_T_RECOFF * 8, (uint32_t)(176 + D)); put32(clm + 20 + CLM_T_RECOFF * 8, 3);
    put32(clm + 16 + CLM_T_RECVAL * 8, (uint32_t)(188 + D)); put32(clm + 20 + CLM_T_RECVAL * 8, 5);

    if (rows) {
        memcpy(clm + D + 128, want_rows, sizeof want_rows);
        /* The two guards end in this block. Only the skip distance is nonzero. */
        put16(clm + D + 210, 1);
    } else {
        memcpy(clm + D + 128, want_node, sizeof want_node);
    }
    put16(clm + D + 144, 10); put16(clm + D + 146, 0); put32(clm + D + 148, 0);
    put16(clm + D + 152, 33); put16(clm + D + 154, 1); put32(clm + D + 156, 1);
    put32(clm + D + 160, 0x55u); put32(clm + D + 164, 0xAAu); put32(clm + D + 168, 0x01u); put32(clm + D + 172, 9999u);
    put32(clm + D + 176, 0); put32(clm + D + 180, 2); put32(clm + D + 184, 5);
    {
        static const int16_t rv[5] = { 10, -20, 300, -400, 5000 };

        for (int i = 0; i < 5; i++)
            put16(clm + D + 188 + (size_t)i * 2u, (uint16_t)rv[i]);
    }
    if (ranks) {
        put32(clm + 16 + CLM_T_YES * 8, (uint32_t)(200 + D)); put32(clm + 20 + CLM_T_YES * 8, ranks);
    }
    if (format == CLARUS_CLM_FORMAT) {
        /* The root's "yes" subtree holds two leaves, the test in it one. */
        put32(clm + D + 200, 2); put32(clm + D + 204, 1);
    }

    memset(raw_pool, 0, sizeof raw_pool);
    memcpy(raw_pool, "hello", 5);
    memcpy(raw_pool + 8, clm, clm_len);

    {
        uint8_t clm2[300];
        size_t p = 0;

        memcpy(clm2 + p, clm, 128 + D); p += 128 + D;
        put32(clm2 + p, 5); p += 4;
        put32(clm2 + p, 2); p += 4;
        put32(clm2 + p, 3); p += 4;
        put32(clm2 + p, 1); p += 4;
        put32(clm2 + p, 1); p += 4;
        put32(clm2 + p, 0); p += 4;
        put32(clm2 + p, 6); p += 4;
        clm2[p++] = 0x38;
        clm2[p++] = 0x82; clm2[p++] = 0xBF; clm2[p++] = 35;
        clm2[p++] = 0x00;
        clm2[p++] = 0x08;
        clm2[p++] = 0x05; clm2[p++] = 0x30; clm2[p++] = 52;
        clm2[p++] = 0x7D; clm2[p++] = 0xF6; clm2[p++] = 0xFF;
        clm2[p++] = 10; clm2[p++] = 33; clm2[p++] = 0; clm2[p++] = 1;
        clm2[p++] = 0; clm2[p++] = 2; clm2[p++] = 3;
        for (int i = 0; i < 5; i++)
            clm2[p++] = clm[D + 188 + (size_t)i * 2u];
        for (int i = 0; i < 5; i++)
            clm2[p++] = clm[D + 188 + (size_t)i * 2u + 1u];
        memcpy(clm2 + p, clm + D + 160, 16); p += 16;

        memcpy(cf + cflen, CLARUS_PK_FILT_MAGIC, 4); cflen += 4;
        put32(cf + cflen, 2); cflen += 4;
        cf[cflen++] = CLARUS_PK_CODEC_RAW;  put32(cf + cflen, 5);   cflen += 4; put32(cf + cflen, 5);           cflen += 4;
        cf[cflen++] = CLARUS_PK_CODEC_CLM2; put32(cf + cflen, (uint32_t)clm_len); cflen += 4; put32(cf + cflen, (uint32_t)p); cflen += 4;
        memcpy(cf + cflen, "hello", 5); cflen += 5;
        memcpy(cf + cflen, clm2, p);    cflen += p;
    }

    CHECK_EQ(clarus_pk_unfilter(NULL, 10, out, pool_len), CLARUS_E_ARG);
    CHECK_EQ(clarus_pk_unfilter(cf, cflen, NULL, pool_len), CLARUS_E_ARG);
    CHECK_EQ(clarus_pk_unfilter(cf, cflen, out, pool_len - 1), CLARUS_E_DATA);
    {
        uint8_t bad[512];

        memcpy(bad, cf, cflen);
        bad[0] = 'X';
        CHECK_EQ(clarus_pk_unfilter(bad, cflen, out, pool_len), CLARUS_E_DATA);

        memcpy(bad, cf, cflen);
        bad[8] = 99;
        CHECK_EQ(clarus_pk_unfilter(bad, cflen, out, pool_len), CLARUS_E_DATA);
        if (ranks) {
            /* The unfilter must reject any mismatch before reconstructing ranks. */
            size_t hdr = 8u + 2u * 9u + 5u;         /* where the model's header begins in cf */

            memcpy(bad, cf, cflen);
            put32(bad + hdr + 20 + CLM_T_YES * 8, ranks - 1);
            CHECK_EQ(clarus_pk_unfilter(bad, cflen, out, pool_len), CLARUS_E_DATA);
            memcpy(bad, cf, cflen);
            put32(bad + hdr + 20 + CLM_T_YES * 8, ranks + 1);
            CHECK_EQ(clarus_pk_unfilter(bad, cflen, out, pool_len), CLARUS_E_DATA);
        }
    }
    fuzz_cf01(cf, cflen, raw_pool, pool_len, 600);

    /* Same two tests and three leaves using the predictive representation.
       Replace the twelve node bytes with a length and a separate rANS stream. */
    static const uint8_t tree[] = {
        0x01, 0x9F, 0x91, 0x00, 0x03, 0x23, 0x14, 0x46, 0x0E,
        0x84, 0x0D, 0xCF, 0x2F, 0x5A, 0xFF, 0x04, 0xF8
    };
    size_t model = 8 + 2 * 9 + 5, header = clm_hdr_size(format) + 28u;
    uint8_t damaged[sizeof tree + 1];

    cf[17] = CLARUS_PK_CODEC_TREE;
    memmove(cf + model + 4, cf + model, header);
    memmove(cf + model + 4 + header, cf + model + header + 12, cflen - model - header - 12);
    cflen -= 8;
    put32(cf + 22, (uint32_t)(cflen - model));
    put32(cf + model, sizeof tree);
    CHECK_EQ(clarus_pk_unfilter_split(cf, cflen, tree, sizeof tree, out, pool_len), CLARUS_E_OK);
    CHECK(memcmp(out, raw_pool, pool_len) == 0);
    CHECK_EQ(clarus_pk_unfilter(cf, cflen, out, pool_len), CLARUS_E_DATA);
    cf[17] |= CLARUS_PK_BANDS;  /* No band program in this model. */
    CHECK_EQ(clarus_pk_unfilter_split(cf, cflen, tree, sizeof tree, out, pool_len), CLARUS_E_DATA);
    cf[17] = CLARUS_PK_CODEC_TREE;
    for (size_t cut = 0; cut < sizeof tree; cut++) {
        put32(cf + model, (uint32_t)cut);
        CHECK_EQ(clarus_pk_unfilter_split(cf, cflen, tree, cut, out, pool_len), CLARUS_E_DATA);
    }
    put32(cf + model, sizeof tree);
    memcpy(damaged, tree, sizeof tree);
    damaged[sizeof tree] = 0;
    CHECK_EQ(clarus_pk_unfilter_split(cf, cflen, damaged, sizeof damaged, out, pool_len), CLARUS_E_DATA);
    for (size_t k = 0; k < sizeof tree * 8; k++) {
        memcpy(damaged, tree, sizeof tree);
        damaged[k / 8] ^= (uint8_t)(1u << (k % 8));
        int rc = clarus_pk_unfilter_split(cf, cflen, damaged, sizeof tree, out, pool_len);
        CHECK(rc == CLARUS_E_OK || rc == CLARUS_E_DATA);
    }

    /* A literal 10-bit set and a 33-bit mask with high bit and 65535
       implied. The lower 31 bits of the key 0xAA000000 are 0x2A000000. */
    size_t masks = cflen - 16;
    cf[17] = CLARUS_PK_CODEC_TREE_SETS;
    cf[masks] = SET_LITERAL;
    cf[masks + 1] = 32;
    put32(cf + masks + 2, 0x55);
    put32(cf + masks + 6, 0x2A000000u);
    put32(raw_pool + 8 + D + 172, 65535);
    cflen = masks + 10;
    put32(cf + 22, (uint32_t)(cflen - model));
    CHECK_EQ(clarus_pk_unfilter_split(cf, cflen, tree, sizeof tree, out, pool_len), CLARUS_E_OK);
    CHECK(memcmp(out, raw_pool, pool_len) == 0);
    cf[masks + 1] = 33;
    CHECK_EQ(clarus_pk_unfilter_split(cf, cflen, tree, sizeof tree, out, pool_len), CLARUS_E_DATA);
    cf[masks + 1] = 32;
    cf[masks + 9] |= 128;  /* nonzero padding */
    CHECK_EQ(clarus_pk_unfilter_split(cf, cflen, tree, sizeof tree, out, pool_len), CLARUS_E_DATA);

    /* Two 33-bit sets. The next mask inherits the prefix, flips bit 1
       and takes the last bit of the same stream as its low bit. */
    cf[model + 4 + header] = 33;
    cf[model + 4 + header + 3] = 0;
    put16(raw_pool + 8 + D + 144, 33);
    put16(raw_pool + 8 + D + 154, 0);
    put32(raw_pool + 8 + D + 156, 2);
    put32(raw_pool + 8 + D + 160, 0xAA);
    put32(raw_pool + 8 + D + 164, 1);
    put32(raw_pool + 8 + D + 168, 0x030000AA);
    put32(raw_pool + 8 + D + 172, 1);
    cf[masks] = 32;
    cf[masks + 1] = 2;
    put32(cf + masks + 2, 0xAA000000u);
    cflen = masks + 6;
    put32(cf + 22, (uint32_t)(cflen - model));
    CHECK_EQ(clarus_pk_unfilter_split(cf, cflen, tree, sizeof tree, out, pool_len), CLARUS_E_OK);
    CHECK(memcmp(out, raw_pool, pool_len) == 0);
    put32(cf + 22, (uint32_t)(cflen - model - 1));
    CHECK_EQ(clarus_pk_unfilter_split(cf, cflen - 1, tree, sizeof tree, out, pool_len), CLARUS_E_DATA);
}

#ifdef CLARUS_RULE_VM
/* The block tests IDs 127 and 0, then the trace tests 127. Rebuild
   the block from ID 0 (predicted) back to ID 127 (two bytes).
   The trace reads forwards with a fresh prediction history. */
static void test_joined_ids(void)
{
    static const uint8_t directory[] = {
        0, 0, 5, 128, 1, 128, 1, 128, 1, 128, 1, 1, 3, 0, 0, 0, 1, 5, 1, 0
    };
    static const uint8_t header[] = { 129, 128, 3, 2, 8 };
    static const uint8_t code[] = { 253, 3, 1, 2, 1, 1, 4, 6, 253, 3, 0 };
    static const uint8_t encoded[] = { 0x99, 3, 2, 1, 3, 128, 1, 0, 128, 1, 1 };
    enum { H = sizeof(clm_hdr), D = sizeof(clm_out), COL = 17 + H + 28 + D,
           TESTS = 128 * 4, DATA = COL + sizeof directory + sizeof header + TESTS };
    uint8_t raw[H + D + TESTS + 16 + 4] = { 0 }, out[sizeof raw], cf[DATA + sizeof encoded] = { 0 };
    memcpy(raw, CLM_MAGIC, 4);
    put32(raw + 4, CLARUS_CLM_FORMAT);
    put32(raw + 8, sizeof raw);
    put32(raw + 16 + 8 * CLM_T_OUT, H);
    put32(raw + 20 + 8 * CLM_T_OUT, 1);
    put32(raw + 16 + 8 * CLM_T_INT, H + D);
    put32(raw + 20 + 8 * CLM_T_INT, TESTS / 4 + 4);
    raw[H + 4] = CLM_O_PLACE;
    put32(raw + H + 12, TESTS / 4 + 4);
    put32(raw + H + 16, 2);
    memcpy(raw + H + D, header, 4);
    raw[H + D + 4 + TESTS] = 8;
    memcpy(raw + H + D + 5 + TESTS, code, sizeof code);
    memcpy(cf, CLARUS_PK_FILT_MAGIC, 4);
    put32(cf + 4, 1);
    cf[8] = CLARUS_PK_CODEC_CONTOURS;
    put32(cf + 9, sizeof raw);
    put32(cf + 13, sizeof cf - 17);
    memcpy(cf + 17, raw, H);
    memcpy(cf + 17 + H + 28, raw + H, D);
    memcpy(cf + COL, directory, sizeof directory);
    memcpy(cf + COL + sizeof directory, header, sizeof header);
    memcpy(cf + DATA, encoded, sizeof encoded);
    fuzz_cf01(cf, sizeof cf, raw, sizeof raw, 4000);

    /* No run can steal the next trace's bytes or leave its own unread.
       Reject out-of-range IDs, missing terminators and overlong zeros. */
    const unsigned bad[][2] = {
        { DATA + 4, 0 }, { DATA + 4, 1 }, { DATA + 4, 2 }, { DATA + 4, 4 }, { DATA + 4, 6 },
        { DATA + 5, 1 }, { DATA + 5, 129 }, { DATA + 6, 0 }, { DATA + 7, 128 }, { DATA + 8, 129 }
    };
    for (unsigned j = 0; j < sizeof bad / sizeof bad[0]; j++) {
        unsigned pos = bad[j][0];
        uint8_t v = cf[pos];
        cf[pos] = (uint8_t)bad[j][1];
        CHECK_EQ(clarus_pk_unfilter(cf, sizeof cf, out, sizeof out), CLARUS_E_DATA);
        cf[pos] = v;
    }
}

/* Synthesis tests 128, 0. Diagnostics read 0 by jumping forward,
   name 127 literally, jump back to 128, then reuse the next 0.
   The literal must leave the cursor at the end of the run. */
static void test_relative_ids(void)
{
    static const uint8_t directory[] = {
        0, 0, 0, 5, 129, 1, 129, 1, 129, 1, 129, 1, 1, 3, 0, 0, 6, 1, 3, 2, 0
    };
    static const uint8_t header[] = { 129, 129, 3, 5, 8 };
    static const uint8_t code[] = { 129, 4, 1, 2, 1, 1, 4, 6, 1, 253, 3, 129, 4, 1, 0 };
    static const uint8_t encoded[] = {
        0x99, 3, 2, 1, 4, 255, 128, 2, 5, 0, 3, 128, 1, 0, 0x11, 0x11
    };
    enum { H = sizeof(clm_hdr), D = sizeof(clm_out), COL = 17 + H + 28 + D,
           TESTS = 129 * 4, DATA = COL + sizeof directory + sizeof header + TESTS };
    uint8_t raw[H + D + TESTS + 20 + 4] = { 0 }, out[sizeof raw], cf[DATA + sizeof encoded] = { 0 };
    memcpy(raw, CLM_MAGIC, 4);
    put32(raw + 4, CLARUS_CLM_FORMAT);
    put32(raw + 8, sizeof raw);
    put32(raw + 16 + 8 * CLM_T_OUT, H);
    put32(raw + 20 + 8 * CLM_T_OUT, 1);
    put32(raw + 16 + 8 * CLM_T_INT, H + D);
    put32(raw + 20 + 8 * CLM_T_INT, TESTS / 4 + 5);
    raw[H + 4] = CLM_O_PLACE;
    put32(raw + H + 12, TESTS / 4 + 5);
    put32(raw + H + 16, 5);
    memcpy(raw + H + D, header, 4);
    raw[H + D + 4 + TESTS] = 8;
    memcpy(raw + H + D + 5 + TESTS, code, sizeof code);
    memcpy(cf, CLARUS_PK_FILT_MAGIC, 4);
    put32(cf + 4, 1);
    cf[8] = CLARUS_PK_CODEC_CONTOURS;
    put32(cf + 9, sizeof raw);
    put32(cf + 13, sizeof cf - 17);
    memcpy(cf + 17, raw, H);
    memcpy(cf + 17 + H + 28, raw + H, D);
    memcpy(cf + COL, directory, sizeof directory);
    memcpy(cf + COL + sizeof directory, header, sizeof header);
    memcpy(cf + DATA, encoded, sizeof encoded);
    fuzz_cf01(cf, sizeof cf, raw, sizeof raw, 4000);

    /* Reject offsets before, inside an integer, or past the run.
       Also check invalid literals, a truncated reference, bad run
       boundaries, out-of-range synthesis IDs and unknown layouts. */
    const unsigned bad[][2] = {
        { DATA + 4, 1 }, { DATA + 4, 2 }, { DATA + 4, 6 }, { DATA + 8, 7 },
        { DATA + 6, 129 }, { DATA + 9, 128 }, { DATA + 10, 2 }, { DATA + 10, 4 },
        { DATA + 11, 129 }, { COL + 3, 0 }, { COL + 16, 5 }
    };
    for (unsigned j = 0; j < sizeof bad / sizeof bad[0]; j++) {
        unsigned pos = bad[j][0];
        uint8_t v = cf[pos];
        cf[pos] = (uint8_t)bad[j][1];
        CHECK_EQ(clarus_pk_unfilter(cf, sizeof cf, out, sizeof out), CLARUS_E_DATA);
        cf[pos] = v;
    }

    /* Layout four keeps the same references. Four single drops
       occupy one byte, making room for the extra prefix byte. */
    enum { DROP_LEN = COL + sizeof directory - 1, DROPS = sizeof cf - 1 };
    uint8_t compact[sizeof cf + 11] = { 0 };
    memcpy(compact, cf, COL);
    memcpy(compact + COL + 1, cf + COL, sizeof cf - COL - 2);
    compact[DROP_LEN] = 1;
    compact[DROPS] = 0x55;
    fuzz_cf01(compact, sizeof cf, raw, sizeof raw, 2000);

    /* A multiple of three needs a terminating zero, here in a
       second byte. The original trace has one byte of padding. */
    compact[DROPS] = 0xd5;
    CHECK_EQ(clarus_pk_unfilter(compact, sizeof cf, out, sizeof out), CLARUS_E_DATA);
    compact[DROP_LEN] = 2;
    put32(compact + 13, sizeof cf + 1 - 17);
    uint8_t *last = raw + H + D + TESTS + 5 + sizeof code - 2;
    last[0] = 3;
    fuzz_cf01(compact, sizeof cf + 1, raw, sizeof raw, 1000);
    compact[DROPS + 1] = 4; /* Nonzero unused pair. */
    CHECK_EQ(clarus_pk_unfilter(compact, sizeof cf + 1, out, sizeof out), CLARUS_E_DATA);

    /* 42 continuations and a final 2 give the largest legal drop. */
    compact[DROP_LEN] = 12;
    put32(compact + 13, sizeof compact - 17);
    memset(compact + DROPS + 1, 0xff, 10);
    compact[DROPS + 11] = 0x0b;
    last[1] = 125;
    fuzz_cf01(compact, sizeof compact, raw, sizeof raw, 1000);
    compact[DROPS + 11] = 0x0f;
    CHECK_EQ(clarus_pk_unfilter(compact, sizeof compact, out, sizeof out), CLARUS_E_DATA);
}

/* All 128 tests end at the same return. The inner 64 jumps fit
   one byte and the outer 64 need two. The final result is 3. */
static void test_nested_blocks(void)
{
    static const uint8_t directory[] = {
        0, 6, 1, 1, 1, 1, 64, 2, 0, 0, 128, 1, 0, 0, 0, 0
    };
    static const uint8_t header[] = { 129, 1, 2, 1, 194, 2, 0, 2, 9, 0 };
    enum { H = sizeof(clm_hdr), D = sizeof(clm_out), COL = 17 + H + 28 + D,
           TAG = COL + sizeof directory + sizeof header, ID = TAG + 64 + 2 };
    uint8_t raw[H + D + 332] = { 0 }, out[sizeof raw], cf[ID + 128] = { 0 };
    memcpy(raw, CLM_MAGIC, 4);
    put32(raw + 4, CLARUS_CLM_FORMAT);
    put32(raw + 8, sizeof raw);
    put32(raw + 16 + 8 * CLM_T_OUT, H);
    put32(raw + 20 + 8 * CLM_T_OUT, 1);
    put32(raw + 16 + 8 * CLM_T_INT, H + D);
    put32(raw + 20 + 8 * CLM_T_INT, 83);
    raw[H + 4] = CLM_O_PLACE;
    put32(raw + H + 12, 83);
    put32(raw + H + 16, 1);
    uint8_t *p = raw + H + D;
    memcpy(p, header, 4);
    memcpy(p + 4, header + 6, 4);
    memcpy(p + 8, header + 4, 2);
    unsigned at = 10;
    for (unsigned i = 0; i < 128; i++) {
        p[at++] = (i & 1) ? 3 : 1;
        unsigned span = 331 - at - (i < 64 ? 2 : 1);
        p[at++] = (uint8_t)(span < 128 ? span : (span & 127) | 128);
        if (span >= 128)
            p[at++] = (uint8_t)(span >> 7);
    }
    CHECK_EQ(at, 330);
    p[330] = 2;
    p[331] = 6;

    memcpy(cf, CLARUS_PK_FILT_MAGIC, 4);
    put32(cf + 4, 1);
    cf[8] = CLARUS_PK_CODEC_CONTOURS;
    put32(cf + 9, sizeof raw);
    put32(cf + 13, sizeof cf - 17);
    memcpy(cf + 17, raw, H);
    memcpy(cf + 17 + H + 28, raw + H, D);
    memcpy(cf + COL, directory, sizeof directory);
    memcpy(cf + COL + sizeof directory, header, sizeof header);
    cf[TAG + 31] = 64;              /* 127 shared closes, then one return */
    memset(cf + TAG + 32, 0xBB, 32); /* negated then positive in reverse */
    cf[ID - 2] = 3;
    cf[ID - 1] = 1;
    memset(cf + ID + 1, 1, 127);
    fuzz_cf01(cf, sizeof cf, raw, sizeof raw, 4000);

    /* No destination, empty body, excess depth, truncated block,
       invalid predicate and a return which leaves a dangling close. */
    const unsigned bad[][2] = {
        { TAG, 2 }, { TAG + 31, 0 }, { TAG + 32, 0xB9 },
        { COL + sizeof directory + 4, 193 }, { ID, 2 }, { TAG + 63, 0x7B }
    };
    for (unsigned j = 0; j < sizeof bad / sizeof bad[0]; j++) {
        unsigned pos = bad[j][0];
        uint8_t v = cf[pos];
        cf[pos] = (uint8_t)bad[j][1];
        CHECK_EQ(clarus_pk_unfilter(cf, sizeof cf, out, sizeof out), CLARUS_E_DATA);
        cf[pos] = v;
    }
}

/* A compact three-column table and a two-column table. Each has
   independent level and span blocks. The last span tests predicate 0
   and the diagnostic stream refers to the same predicate. */
static void test_band_columns(void)
{
    static const uint8_t ints[] = {
        128, 0, 2, 1, 1, 0, 1, 0, 4, 0, 0, 0, 5, 0, 0, 0, 6, 0, 0, 0, 1, 0, 1, 0,
        128, 1, 3, 2, 0, 2, 9, 0, 1, 0, 0, 0, 1, 0, 2, 0, 7, 0, 0, 0, 8, 0, 0, 0,
        1, 0, 4, 1, 1, 0, 2, 0
    };
    static const uint8_t columns[] = {
        44, 1, 1, 1, 1, 2, 5, 0, 0, 1, 1, 1, 1, 0,
        128, 0, 2, 1, 1, 0, 1, 0, 4, 0, 0, 0, 5, 0, 0, 0, 6, 0, 0, 0, 1, 1,
        128, 1, 3, 2, 1, 0, 0, 0, 1, 0, 2, 0, 7, 0, 0, 0, 8, 0, 0, 0, 1, 4,
        0, 2, 9, 0, 64, 0, 0, 0, 0, 0, 1, 0, 1, 0, 0
    };
    enum { H = sizeof(clm_hdr), D = 2 * sizeof(clm_out), COL = 17 + H + 28 + D, META = COL + PC_COLUMNS };
    uint8_t raw[H + D + sizeof ints] = { 0 }, out[sizeof raw], cf[COL + sizeof columns] = { 0 };
    memcpy(raw, CLM_MAGIC, 4);
    put32(raw + 4, CLARUS_CLM_FORMAT);
    put32(raw + 8, sizeof raw);
    put32(raw + 16 + 8 * CLM_T_OUT, H);
    put32(raw + 20 + 8 * CLM_T_OUT, 2);
    put32(raw + 16 + 8 * CLM_T_INT, H + D);
    put32(raw + 20 + 8 * CLM_T_INT, sizeof ints / 4);
    for (unsigned i = 0; i < 2; i++) {
        uint8_t *o = raw + H + i * sizeof(clm_out);
        o[4] = CLM_O_BAND;
        put32(o + 8, i * 6);
        put32(o + 12, 6 + 2 * i);
        put32(o + 16, 1 + i);
    }
    memcpy(raw + H + D, ints, sizeof ints);
    memcpy(cf, CLARUS_PK_FILT_MAGIC, 4);
    put32(cf + 4, 1);
    cf[8] = CLARUS_PK_CODEC_CONTOURS | CLARUS_PK_BANDS;
    put32(cf + 9, sizeof raw);
    put32(cf + 13, sizeof cf - 17);
    memcpy(cf + 17, raw, H);
    memcpy(cf + 17 + H + 28, raw + H, D);
    memcpy(cf + COL, columns, sizeof columns);
    fuzz_cf01(cf, sizeof cf, raw, sizeof raw, 4000);

    /* A missing flag, invalid dimensions, a truncated second block,
       a zero skip and an invalid diagnostic ID must all fail. */
    const unsigned bad[][2] = {
        { 8, CLARUS_PK_CODEC_CONTOURS }, { 8, CLARUS_PK_CODEC_CLM2 | CLARUS_PK_BANDS },
        { META + 6, 255 }, { META + 30, 0 }, { META + 32, 0 }, { META + 33, 255 },
        { META + 21, 0 }, { META + 43, 3 }, { META + 56, 0 }, { META + 57, 2 }
    };
    for (unsigned j = 0; j < sizeof bad / sizeof bad[0]; j++) {
        unsigned pos = bad[j][0];
        uint8_t v = cf[pos];
        cf[pos] = (uint8_t)bad[j][1];
        CHECK_EQ(clarus_pk_unfilter(cf, sizeof cf, out, sizeof out), CLARUS_E_DATA);
        cf[pos] = v;
    }
}

/* Two references to the same signed height, a placement and a
   count. The height negates its test, then diagnostics use the
   same predicate 15 times and drop the whole prefix in one step.
   The first and last INT words belong to other outputs. */
static void test_contours(void)
{
    static const uint8_t ints[] = {
        11, 12, 13, 14,
        129, 1, 2, 16, 0, 2, 9, 0, 6, 3, 2, 138, 1, 216, 4,
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 12, 0,
        128, 0, 1, 1, 1, 2, 0, 0,
        128, 0, 1, 1, 1, 4, 0, 0,
        15, 16, 17, 18
    };
    static const uint8_t columns[] = {
        25, 1, 1, 1, 1, 2, 2, 2, 2, 1, 1, 15, 8, 1,
        11, 12, 13, 14, 129, 1, 2, 16, 6,
        128, 0, 1, 1, 1, 128, 0, 1, 1, 1, 0, 0, 15, 16, 17, 18,
        0, 2, 9, 0, 2, 0, 1, 4, 69, 44, 0, 1, 0, 2,
        0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
        0, 0, 0, 0, 0, 0, 0, 15, 15
    };
    static const unsigned programs[][4] = {
        { CLM_O_HEIGHT, 1, 8, 16 }, { CLM_O_HEIGHT, 1, 8, 16 },
        { CLM_O_PLACE, 9, 2, 1 }, { CLM_O_COUNT, 11, 2, 1 }
    };
    enum { H = sizeof(clm_hdr), D = 4 * sizeof(clm_out), COL = 17 + H + 28 + D };
    uint8_t raw[H + D + sizeof ints] = { 0 }, out[sizeof raw], cf[COL + sizeof columns] = { 0 };
    memcpy(raw, CLM_MAGIC, 4);
    put32(raw + 4, CLARUS_CLM_FORMAT);
    put32(raw + 8, sizeof raw);
    put32(raw + 16 + 8 * CLM_T_OUT, H);
    put32(raw + 20 + 8 * CLM_T_OUT, 4);
    put32(raw + 16 + 8 * CLM_T_INT, H + D);
    put32(raw + 20 + 8 * CLM_T_INT, sizeof ints / 4);
    for (unsigned i = 0; i < 4; i++) {
        uint8_t *o = raw + H + i * sizeof(clm_out);
        o[4] = (uint8_t)programs[i][0];
        for (unsigned j = 1; j < 4; j++)
            put32(o + 4 + 4 * j, programs[i][j]);
    }
    memcpy(raw + H + D, ints, sizeof ints);
    memcpy(cf, CLARUS_PK_FILT_MAGIC, 4);
    put32(cf + 4, 1);
    cf[8] = CLARUS_PK_CODEC_CONTOURS;
    put32(cf + 9, sizeof raw);
    put32(cf + 13, sizeof cf - 17);
    memcpy(cf + 17, raw, H);
    memcpy(cf + 17 + H + 28, raw + H, D);
    memcpy(cf + COL, columns, sizeof columns);
    fuzz_cf01(cf, sizeof cf, raw, sizeof raw, 4000);

    /* A short column cannot borrow bytes from the next. Check the
       descriptor bounds, block length, op tags, IDs and spans too. */
    const unsigned bad[][2] = {
        { 17 + 16 + 8 * CLM_T_INT, H }, { 17 + H + 28 + 8, 15 },
        { 17 + H + 28 + 12, 1 }, { 17 + H + 28 + 16, 0 },
        { 17 + H + 28 + sizeof(clm_out) + 12, 9 },
        { COL, 24 }, { COL + 1, 0 }, { COL + 22, 100 }, { COL + 43, 3 },
        { COL + 44, 4 }, { COL + 46, 9 }, { COL + 51, 2 }, { COL + 52, 6 },
        { COL + 53, 2 }, { COL + 68, 15 }, { COL + 75, 255 },
        { COL + 76, 14 }, { COL + 76, 129 }
    };
    for (unsigned j = 0; j < sizeof bad / sizeof bad[0]; j++) {
        unsigned pos = bad[j][0];
        uint8_t v = cf[pos];
        cf[pos] = (uint8_t)bad[j][1];
        CHECK_EQ(clarus_pk_unfilter(cf, sizeof cf, out, sizeof out), CLARUS_E_DATA);
        cf[pos] = v;
    }
}
#endif

static void test_leaf_steps(void)
{
    /* Four runs of 32 constant roots (6, 9, ..., 99), crossing the change
       from a one-byte to a two-byte leaf. A single learned step of three. */
    uint8_t encoded[] = {
        0x81, 0x03, 0x00, 0x00, 0x91, 0x28, 0x0C, 0x00, 0x68, 0xAC,
        0x15, 0x68, 0xAA, 0xB3, 0x3E, 0x6A, 0x86, 0xB1, 0x7A, 0x0F
    };
    uint8_t shape[16], leaves[200], expected[200];
    size_t pos = 0;
    clarus_tree_streams streams = {
        .nodes = 128,
        .data = { shape, NULL, NULL, NULL, NULL, leaves },
        .size = { sizeof shape, 0, 0, 0, 0, sizeof leaves }
    };

    for (unsigned i = 0; i < 128; i++) {
        unsigned y = 6 + (i % 32) * 3;
        if (y >= 48)
            expected[pos++] = 48;
        expected[pos++] = (uint8_t)(y < 48 ? y : y - 48);
    }
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_OK);
    CHECK(memcmp(leaves, expected, sizeof expected) == 0);
    for (size_t i = 0; i < sizeof shape; i++)
        CHECK_EQ(shape[i], 255);
    for (size_t i = 0; i < sizeof encoded; i++)
        CHECK_EQ(clarus_tree_decode(streams, encoded, i), CLARUS_E_DATA);
    encoded[1] = 0;
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
    encoded[0] = 0xFF;
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);

}

static void check_branch_predictions(uint8_t *encoded, size_t size)
{
    const uint8_t shape[] = { 0x36, 0x6C, 0xD9, 0xB3, 0x66, 0xCD, 0x9B };
    const uint8_t ops[] = { 128, 160, 223, 47 };
    uint8_t bits[7], op[32], in[8], lt[8], eq[8], leaf[32];
    clarus_tree_streams streams = {
        .nodes = 56,
        .data = { bits, op, in, lt, eq, leaf },
        .size = { sizeof bits, sizeof op, sizeof in, sizeof lt, sizeof eq, sizeof leaf }
    };

    CHECK_EQ(clarus_tree_decode(streams, encoded, size), CLARUS_E_OK);
    CHECK(memcmp(bits, shape, sizeof bits) == 0);
    for (unsigned i = 0; i < 8; i++) {
        CHECK(memcmp(op + 4 * i, ops, sizeof ops) == 0);
        CHECK(in[i] == 1 && lt[i] == 16 && eq[i] == 2);
    }
    for (unsigned i = 0; i < sizeof leaf; i++)
        CHECK_EQ(leaf[i], i + 1);
    for (size_t i = 0; i < size; i++)
        CHECK_EQ(clarus_tree_decode(streams, encoded, i), CLARUS_E_DATA);
    uint8_t header = encoded[0];

    encoded[0] |= 0x20;
    CHECK_EQ(clarus_tree_decode(streams, encoded, size), CLARUS_E_DATA);
    encoded[0] = 0xC1;  /* pooled prediction requires branch history */
    CHECK_EQ(clarus_tree_decode(streams, encoded, size), CLARUS_E_DATA);
    encoded[0] = header;
    streams.size[TREE_OP]--;
    CHECK_EQ(clarus_tree_decode(streams, encoded, size), CLARUS_E_DATA);
}

static void test_branch_predictions(void)
{
    /* Eight binary trees. Each set test has a threshold on the left,
       an extended equality test on the right, and leaves rising by 1. */
    uint8_t encoded[] = {
        0x91, 0x01, 0x00, 0x00, 0xAD, 0x70, 0x06, 0x03, 0xF9, 0xEE, 0x0F, 0xA0,
        0xF0, 0x07, 0xEE, 0x81, 0x81, 0xA5, 0x2C, 0xC9, 0xC0, 0xD5, 0x5B, 0x2A,
        0xA1, 0x57, 0x1F, 0x46, 0x7A, 0xC1, 0x2A, 0x0E, 0x22, 0x22
    };
    uint8_t pooled[] = {
        0xD1, 0x01, 0x00, 0x49, 0xC0, 0x04, 0x01, 0x05, 0x42, 0x1F, 0xBD, 0xE7,
        0xB6, 0x7C, 0xA3, 0x47, 0x6A, 0x29, 0xEE, 0xF8, 0xA2, 0x25, 0x29, 0x92,
        0x89, 0x81, 0x74, 0xDA
    };

    check_branch_predictions(encoded, sizeof encoded);
    check_branch_predictions(pooled, sizeof pooled);
}

/* Only one of two locales needs this section. Its encoded prefix lives
   in a temporary buffer. The instruction suffix remains in the binary. */
static void check_deferred(const uint8_t *cf, size_t len, const uint8_t *stream, size_t size,
                           const uint8_t *ref, size_t raw)
{
    uint8_t dst[512], tmp[512], damaged[128];
    clarus_pk_pending *pending = NULL;
    clarus_pk_dirent entry = { .offset = (uint32_t)raw, .size = 8 };
    clarus_pack wanted = { .dir = &entry, .nsection = 1 };

    CHECK(len <= sizeof tmp && raw <= sizeof dst && size <= sizeof damaged);
    memcpy(tmp, cf, len);
    memset(dst, 0x7E, sizeof dst);
    CHECK_EQ(clarus_pk_unfilter_family(tmp, len, stream, size, dst, raw, &wanted, &pending), CLARUS_E_OK);
    CHECK(pending != NULL);
    CHECK_EQ(dst[0], 0x7E);
    memset(tmp, 0, len);
    CHECK_EQ(clarus_pk_load_pending(&pending, &wanted), CLARUS_E_OK);
    CHECK(pending != NULL);
    /* A request for even part of the interval must publish it in full. */
    entry.offset -= 8;
    CHECK_EQ(clarus_pk_load_pending(&pending, &wanted), CLARUS_E_OK);
    CHECK(pending == NULL);
    CHECK(memcmp(dst, ref, raw) == 0);

    memcpy(damaged, stream, size);
    damaged[0] = 0xFF;
    wanted.nsection = 0;
    CHECK_EQ(clarus_pk_unfilter_family(cf, len, damaged, size, dst, raw, &wanted, &pending), CLARUS_E_OK);
    wanted.nsection = 1;
    CHECK_EQ(clarus_pk_load_pending(&pending, &wanted), CLARUS_E_DATA);
    CHECK(pending != NULL);
    clarus_pk_discard_pending(&pending);
    CHECK(pending == NULL);
    CHECK_EQ(clarus_pk_unfilter_family(cf, len, damaged, size, dst, raw, &wanted, &pending), CLARUS_E_DATA);
    CHECK(pending == NULL);
}

/* The same eight direct masks stored in transposed byte columns and
   in the instruction suffix. Only columns present in the union are
   coded, including the upper bits in the last byte. */
static void check_mask_columns(const uint8_t *plain, size_t plain_size)
{
    static const uint8_t packed[] = {
        0xD1, 0x01, 0x00, 0x03, 0x9C, 0x36, 0x03, 0x2B, 0x0E, 0x93, 0xEF, 0x31,
        0x18, 0xFD, 0xA2, 0xDA, 0x41, 0xBF, 0x8D, 0xE9, 0xF8, 0x66, 0xDF, 0x81,
        0x81, 0x81, 0x81, 0x81, 0x81, 0xE0, 0x0E, 0x06, 0xDB, 0x9D, 0x43, 0x01,
        0x2B, 0x3C, 0xD5, 0xB6, 0x88, 0x5C, 0xC5, 0x1B, 0x70, 0x84, 0xA1
    };
    enum { PAY = 17 + 4 + 136 + 28, SETS = 136 + 64, YES = SETS + 64, RAW = YES + 24 };
    uint8_t cf[PAY + 64] = { 0 }, masks[64] = { 0 }, out[RAW], ref[RAW];
    uint8_t *h = cf + 21;

    memcpy(cf, CLARUS_PK_FILT_MAGIC, 4);
    put32(cf + 4, 1);
    cf[8] = CLARUS_PK_CODEC_TREE;
    put32(cf + 9, RAW);
    put32(cf + 13, sizeof cf - 17);
    put32(cf + 17, (uint32_t)plain_size);
    memcpy(h, CLM_MAGIC, 4);
    put32(h + 4, CLARUS_CLM_FORMAT_MASKS);
    put32(h + 8, RAW);
    put32(h + 16 + CLM_T_NODE * 8, 136);
    put32(h + 20 + CLM_T_NODE * 8, 64);
    put32(h + 16 + CLM_T_SET * 8, SETS);
    put32(h + 20 + CLM_T_SET * 8, 8);
    put32(h + 16 + CLM_T_YES * 8, YES);
    put32(h + 20 + CLM_T_YES * 8, 6);
    put32(h + 136, 56);
    put32(h + 140, 24);
    put32(h + 144, 24);
    put32(h + 152, 8);
    put32(h + 160, 32);
    for (unsigned i = 0; i < 8; i++) {
        masks[8 * i] = (uint8_t)i;
        masks[8 * i + i] = 0x81;
        masks[8 * i + 7] |= 0xE0;
        for (unsigned j = 0; j < 8; j++)
            cf[PAY + 8 * j + i] = masks[8 * i + j];
    }
    CHECK_EQ(clarus_pk_unfilter_split(cf, sizeof cf, plain, plain_size, ref, RAW), CLARUS_E_OK);
    CHECK(memcmp(ref + SETS, masks, sizeof masks) == 0);
    put32(cf + 13, PAY - 17);
    CHECK_EQ(clarus_pk_unfilter_split(cf, PAY, plain, plain_size, out, RAW), CLARUS_E_DATA);
    cf[8] = CLARUS_PK_CODEC_TREE_SETS;
    put32(cf + 17, sizeof packed);
    CHECK_EQ(clarus_pk_unfilter_split(cf, PAY, packed, sizeof packed, out, RAW), CLARUS_E_OK);
    CHECK(memcmp(ref, out, RAW) == 0);
    check_deferred(cf, PAY, packed, sizeof packed, ref, RAW);
    for (unsigned i = 0; i < sizeof packed; i++) {
        put32(cf + 17, i);
        CHECK_EQ(clarus_pk_unfilter_split(cf, PAY, packed, i, out, RAW), CLARUS_E_DATA);
    }
    put32(cf + 17, sizeof packed);
    put32(h + 20 + CLM_T_SET * 8, 7);
    CHECK_EQ(clarus_pk_unfilter_split(cf, PAY, packed, sizeof packed, out, RAW), CLARUS_E_DATA);
}

/* Nine five-bit masks. The final three bits are padding. */
static void test_packed_categories(void)
{
    static const uint8_t encoded[] = { 0x05, 0x2C, 0x29, 0x0A, 0x76, 0x09, 0x47, 0xCC, 0xE6, 0x7C };
    static const uint8_t masks[] = { 0x55, 0x84, 0x30, 0xAE, 0x1B, 0x1F };
    uint8_t out[sizeof masks + 1];
    clarus_tree_streams streams = {
        .compact = true, .mask_count = 9, .mask_bits = 5, .mask_dst = out
    };
    memset(out, 255, sizeof out);
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_OK);
    CHECK(memcmp(out, masks, sizeof masks) == 0);
    CHECK_EQ(out[sizeof masks], 255);
    for (size_t cut = 0; cut < sizeof encoded; cut++)
        CHECK_EQ(clarus_tree_decode(streams, encoded, cut), CLARUS_E_DATA);
    streams.mask_count = 8;
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
    streams.mask_count = UINT32_MAX;
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
    streams.mask_count = 9;
    streams.mask_bits = 64;
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
}

/* One short guard, then two different answers. The three streams
   each take one byte and require four trailing zeros for word loads. */
static void test_bit_rows(bool values)
{
    enum { H = sizeof(clm_hdr), LENGTHS = 17 + H, NODE = H + 20, YES = NODE + 28 };
    uint8_t raw[YES + 8] = { 0 }, out[sizeof raw], cf[LENGTHS + 36 + 4] = { 0 };
    memcpy(raw, CLM_MAGIC, 4);
    put32(raw + 4, CLARUS_CLM_FORMAT_CHECKS | CLARUS_CLM_GUARD_INDEX | CLARUS_CLM_BIT_ROWS |
                   (values ? CLARUS_CLM_VALUES : 0));
    put32(raw + 8, sizeof raw);
    put32(raw + 16 + 8 * CLM_T_BITS, H);
    put32(raw + 20 + 8 * CLM_T_BITS, values ? 5 : 3);
    put32(raw + 16 + 8 * CLM_T_NODE, NODE);
    put32(raw + 20 + 8 * CLM_T_NODE, 27);
    put32(raw + 16 + 8 * CLM_T_YES, YES);
    put32(raw + 20 + 8 * CLM_T_YES, 2);
    if (values) {
        /* Two literals make direct deltas cheaper than a list. */
        put32(raw + H, 8);
        put32(raw + H + 4, 16);
        put16(raw + H + 8, 7);
        raw[H + 14] = 2;
    } else {
        put32(raw + H, 4);
        put32(raw + H + 4, 6);
        put16(raw + H + 8, 7);
        put16(raw + H + 10, 9);
    }
    put32(raw + NODE, 3);
    put32(raw + NODE + 4, 7);
    put32(raw + NODE + 8, values ? 4 : 2);
    raw[NODE + 16] = 127;
    raw[NODE + 18] = values ? 2 : 1;
    raw[NODE + 20] = 1;
    raw[NODE + 21] = 24;
    raw[NODE + 22] = values ? 8 : 2;
    put32(raw + YES, 1u << CLM_SKIP_SHIFT);
    memcpy(cf, CLARUS_PK_FILT_MAGIC, 4);
    put32(cf + 4, 1);
    cf[8] = CLARUS_PK_CODEC_CLM2;
    put32(cf + 9, sizeof raw);
    put32(cf + 13, sizeof cf - 17);
    memcpy(cf + 17, raw, H);
    const uint32_t sizes[] = { 3, 1, 1, 0, 0, 0, 2, 7, values ? 4 : 2 };
    memcpy(cf + LENGTHS, sizes, sizeof sizes);
    const uint8_t payload[] = { 0x60, 152, 7, 9 };
    memcpy(cf + LENGTHS + sizeof sizes, payload, sizeof payload);
    fuzz_cf01(cf, sizeof cf, raw, sizeof raw, 2000);
    for (unsigned j = 7; j <= 8; j++) {
        for (unsigned i = 0; i <= 9; i++) {
            if (i == sizes[j])
                continue;
            put32(cf + LENGTHS + 4 * j, i);
            CHECK_EQ(clarus_pk_unfilter(cf, sizeof cf, out, sizeof out), CLARUS_E_DATA);
        }
        put32(cf + LENGTHS + 4 * j, sizes[j]);
    }
    if (values) {
        /* Two one-bit symbols fill the decode table. Only the first
           one is used. Its shortened code is the single bit zero. */
        uint8_t expected[sizeof raw + 512] = { 0 }, decoded[sizeof expected];
        uint8_t compact[sizeof cf + CLM_CODE_BYTES] = { 0 };
        memcpy(expected, raw, NODE + 20);
        for (unsigned j = 0; j < 256; j++)
            put16(expected + NODE + 20 + 2 * j, (uint16_t)(j & 1u));
        memcpy(expected + NODE + 532, raw + NODE + 20, sizeof raw - NODE - 20);
        expected[NODE + 533] = 0;
        put32(expected + NODE + 4, 1);
        put32(expected + 4, CLARUS_CLM_FORMAT_CHECKS | CLARUS_CLM_GUARD_INDEX |
                            CLARUS_CLM_BIT_ROWS | CLARUS_CLM_VALUES | CLARUS_CLM_PREFIX);
        put32(expected + 8, sizeof expected);
        put32(expected + 20 + 8 * CLM_T_NODE, 539);
        put32(expected + 16 + 8 * CLM_T_YES, YES + 512);
        memcpy(compact, cf, LENGTHS + sizeof sizes);
        put32(compact + 9, sizeof expected);
        put32(compact + 13, sizeof compact - 17);
        memcpy(compact + 17, expected, H);
        put32(compact + LENGTHS + 28, 1);
        memcpy(compact + sizeof compact - 4, payload, 4);
        compact[LENGTHS + 36] = 0x11;
        fuzz_cf01(compact, sizeof compact, expected, sizeof expected, 1500);
        const uint8_t bad[] = { 0, 1, 0x12, 0x19, 0xff };
        for (unsigned j = 0; j < sizeof bad; j++) {
            compact[LENGTHS + 36] = bad[j];
            CHECK_EQ(clarus_pk_unfilter(compact, sizeof compact, decoded, sizeof decoded), CLARUS_E_DATA);
        }
        compact[LENGTHS + 36] = 0x11;
        compact[sizeof compact - 3] = 154;
        CHECK_EQ(clarus_pk_unfilter(compact, sizeof compact, decoded, sizeof decoded), CLARUS_E_DATA);
    }
    cf[sizeof cf - 1] = 7;
    CHECK_EQ(clarus_pk_unfilter(cf, sizeof cf, out, sizeof out), CLARUS_E_DATA);
}

static void test_shape_lengths(void)
{
    enum { H = sizeof(clm_hdr), LENGTHS = 17 + H + 28 };
    uint8_t raw[H + 8 + 8] = { 0 }, out[sizeof raw], cf[LENGTHS + 3 + 6] = { 0 };
    memcpy(raw, CLM_MAGIC, 4);
    put32(raw + 4, CLARUS_CLM_FORMAT_PAGE_CHECKS | CLARUS_CLM_TIME16);
    put32(raw + 8, sizeof raw);
    put32(raw + 16 + 8 * CLM_T_SHAPE, H);
    put32(raw + 20 + 8 * CLM_T_SHAPE, 3);
    put32(raw + 16 + 8 * CLM_T_TFORM, H + 8);
    put32(raw + 20 + 8 * CLM_T_TFORM, 3);
    put16(raw + H, 1);
    put16(raw + H + 2, 1);
    put16(raw + H + 4, 3);
    put16(raw + H + 8, 63);
    put16(raw + H + 10, 64);
    put16(raw + H + 12, 65);
    memcpy(cf, CLARUS_PK_FILT_MAGIC, 4);
    put32(cf + 4, 1);
    cf[8] = CLARUS_PK_CODEC_CLM2;
    put32(cf + 9, sizeof raw);
    put32(cf + 13, sizeof cf - 17);
    memcpy(cf + 17, raw, H);
    cf[LENGTHS] = 1;
    cf[LENGTHS + 2] = 2;
    memcpy(cf + LENGTHS + 3, raw + H + 8, 6);
    fuzz_cf01(cf, sizeof cf, raw, sizeof raw, 200);
    for (unsigned i = 0; i <= 9; i++) {
        cf[LENGTHS + 2] = (uint8_t)i;
        if (i != 2)
            CHECK_EQ(clarus_pk_unfilter(cf, sizeof cf, out, sizeof out), CLARUS_E_DATA);
    }
}

static void test_short_guards(void)
{
    /* Eight groups of four answers. Only the middle guard has an
       operand, even though the last short code ends in five one bits. */
    static const uint8_t encoded[] = {
        0xD1, 0x01, 0x00, 0x00, 0xB3, 0x64, 0x1A, 0x00, 0x27, 0x5A, 0xA5, 0x5E,
        0x0C, 0xD4, 0x30, 0xDB, 0x28, 0x74, 0x0A, 0x84, 0xEC, 0xCD, 0x44
    };
    const uint8_t shape[] = { 0x36, 0x6C, 0xD9, 0xB3, 0x66, 0xCD, 0x9B };
    const uint8_t ops[] = { 224, 160, 255 };
    uint8_t bits[7], op[24], lt[8], leaf[32];
    clarus_tree_streams streams = {
        .nodes = 56,
        .data = { bits, op, NULL, lt, NULL, leaf },
        .size = { sizeof bits, sizeof op, 0, sizeof lt, 0, sizeof leaf },
        .indexed = true, .compact = true
    };
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_OK);
    CHECK(memcmp(bits, shape, sizeof bits) == 0);
    for (unsigned i = 0; i < 8; i++) {
        CHECK(memcmp(op + 3 * i, ops, sizeof ops) == 0);
        CHECK_EQ(lt[i], 16);
    }
    for (unsigned i = 0; i < sizeof leaf; i++)
        CHECK_EQ(leaf[i], i + 1);
    for (size_t cut = 0; cut < sizeof encoded; cut++)
        CHECK_EQ(clarus_tree_decode(streams, encoded, cut), CLARUS_E_DATA);
    streams.compact = false;
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
    check_mask_columns(encoded, sizeof encoded);

    /* Same conditions with answers cycling through 1..7. The depth
       predictor is reserved for guard-indexed packs. */
    static const uint8_t grouped[] = {
        0xC1, 0x01, 0x00, 0x16, 0x12, 0x30, 0x02, 0x69, 0x66, 0xDF, 0x5A, 0x30,
        0xB5, 0xEB, 0x44, 0x75, 0xA7, 0x51, 0xFA, 0xAA, 0x7D, 0x21, 0x82
    };
    streams.compact = true;
    CHECK_EQ(clarus_tree_decode(streams, grouped, sizeof grouped), CLARUS_E_DATA);
    streams.guard_index = true;
    memset(op, 0, sizeof op);
    memset(lt, 0, sizeof lt);
    CHECK_EQ(clarus_tree_decode(streams, grouped, sizeof grouped), CLARUS_E_OK);
    CHECK(memcmp(bits, shape, sizeof bits) == 0);
    for (unsigned i = 0; i < 8; i++) {
        CHECK(memcmp(op + 3 * i, ops, sizeof ops) == 0);
        CHECK_EQ(lt[i], 16);
    }
    for (unsigned i = 0; i < sizeof leaf; i++)
        CHECK_EQ(leaf[i], i % 7 + 1);
    for (size_t cut = 0; cut < sizeof grouped; cut++)
        CHECK_EQ(clarus_tree_decode(streams, grouped, cut), CLARUS_E_DATA);
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_OK);
}

static void test_guard_discount(void)
{
    /* 256 simultaneously open copies of the final short opcode. A
       repeat stays possible, including over eight count periods.
       The run of answers closes all 256 guards in turn. */
    uint8_t encoded[] = {
        0xA0, 0x00, 0x9A, 0x13, 0xFE, 0x92, 0x81, 0x3B, 0x31, 0xD6, 0x36, 0xD1,
        0x2D, 0x45, 0xF5, 0x6F, 0x85, 0xA4, 0xCB, 0xA9, 0xAE, 0x22, 0x28, 0x5D,
        0x39, 0x95, 0x5B, 0x8A, 0xB1, 0x2D, 0x31, 0x70, 0xB5, 0xF6, 0x6A, 0x70
    };
    uint8_t shape[65], op[256], leaf[257];
    clarus_tree_streams streams = {
        .nodes = 513, .compact = true, .indexed = true, .dense = true,
        .data = { shape, op, NULL, NULL, NULL, leaf },
        .size = { sizeof shape, sizeof op, 0, 0, 0, sizeof leaf }
    };
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
    streams.guard_index = true;
    for (unsigned mode = 0; mode < 2; mode++) {
        encoded[0] = (uint8_t)(0xA0 + mode * 16);
        memset(op, 0, sizeof op);
        memset(leaf, 1, sizeof leaf);
        CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_OK);
        for (unsigned i = 0; i < sizeof shape; i++)
            CHECK_EQ(shape[i], i < 32 ? 0 : i < 64 ? 255 : 128);
        for (unsigned i = 0; i < sizeof op; i++)
            CHECK_EQ(op[i], 255);
        for (unsigned i = 0; i < sizeof leaf; i++)
            CHECK_EQ(leaf[i], 0);
        for (size_t cut = 0; cut < sizeof encoded; cut++)
            CHECK_EQ(clarus_tree_decode(streams, encoded, cut), CLARUS_E_DATA);
        encoded[sizeof encoded - 1] ^= 1;
        CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
        encoded[sizeof encoded - 1] ^= 1;
    }
    streams.dense = false;
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
}

/* A known equality fixes feature 4. A nested signed threshold and
   even a repeated explicit equality on that feature must still decode.
   Later guards exercise the other side and restoration of the counts. */
static void test_guard_limits(void)
{
    uint8_t encoded[] = {
        0xA1, 0x0D, 0x50, 0x01, 0x80, 0x29, 0xA0, 0xC6, 0x45, 0xA4, 0x8C, 0xF3,
        0x0F, 0x98, 0x1D, 0x40, 0xD4, 0x62, 0x57, 0x31, 0x8C, 0x75, 0x62, 0xB0,
        0x51
    };
    static const uint8_t guards[440] = {
        [16] = 4, [24] = 4, 3, 1, 0, 4, 2, 255, 255, 4, 2, 1, 0
    };
    const uint8_t tests[] = { 152, 153, 154, 144, 152, 144, 153, 154 };
    uint8_t shape[3], op[8], eq[2], leaf[9];
    clarus_tree_streams streams = {
        .nodes = 17, .compact = true, .indexed = true, .dense = true, .guard_index = true,
        .data = { shape, op, NULL, NULL, eq, leaf },
        .size = { sizeof shape, sizeof op, 0, 0, sizeof eq, sizeof leaf }
    };
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
    streams.guards = guards;
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_OK);
    CHECK(memcmp(op, tests, sizeof tests) == 0);
    CHECK(shape[0] == 15 && shape[1] == 51 && shape[2] == 128);
    CHECK(eq[0] == 2 && eq[1] == 2);
    for (unsigned i = 0; i < sizeof leaf; i++)
        CHECK_EQ(leaf[i], 0);
    for (size_t cut = 0; cut < sizeof encoded; cut++)
        CHECK_EQ(clarus_tree_decode(streams, encoded, cut), CLARUS_E_DATA);
    encoded[1] &= 0xfe;  /* the cache shares space with the ending counts */
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
}

/* A short equality with a nested threshold on each side. The
   outer-guard counts see both sides and two mass rescalings. */
static void test_outer_guards(void)
{
    uint8_t encoded[] = {
        0xA1, 0x8D, 0x50, 0x01, 0x80, 0x1B, 0xD4, 0x65, 0x05, 0x22, 0x0E, 0x85,
        0x68, 0x41, 0xF5, 0x92, 0xD2, 0xD9, 0xD6, 0x91, 0xEE, 0xD3, 0xC9, 0xB6,
        0x2E, 0x78, 0x21, 0xC8, 0x7C, 0x20, 0x74, 0x6D, 0x6F, 0xCC, 0x91, 0x0B,
        0xA3, 0x02, 0xA7, 0x93, 0xFF, 0x2F, 0x90, 0xCB, 0xA4, 0x37, 0x1B, 0x82,
        0xEC, 0x76, 0x3D, 0x05, 0x73, 0x72, 0xE9, 0xCF, 0x76
    };
    static const uint8_t guards[440] = {
        [16] = 4, [24] = 4, 3, 1, 0, 4, 2, 255, 255, 4, 2, 1, 0
    };
    uint8_t shape[24], op[72], leaf[120];
    clarus_tree_streams streams = {
        .nodes = 192, .compact = true, .indexed = true, .dense = true, .guard_index = true,
        .guards = guards,
        .data = { shape, op, NULL, NULL, NULL, leaf },
        .size = { sizeof shape, sizeof op, 0, 0, 0, sizeof leaf }
    };
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_OK);
    for (unsigned i = 0; i < sizeof shape; i++)
        CHECK_EQ(shape[i], 0x37);
    for (unsigned i = 0; i < sizeof op; i++)
        CHECK_EQ(op[i], 152 + i % 3);
    for (unsigned i = 0; i < sizeof leaf; i++)
        CHECK_EQ(leaf[i], i % 4);
    for (size_t cut = 0; cut < sizeof encoded; cut++)
        CHECK_EQ(clarus_tree_decode(streams, encoded, cut), CLARUS_E_DATA);
    encoded[1] = 0x89;  /* needs calibration */
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
    encoded[1] = 0x85;  /* needs implied comparisons */
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
    encoded[1] = 0x8D;
    streams.guards = NULL;
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
}

/* Repeat one equality 128 levels deep, twice. The short guards all
   test the same feature. Their discounts overlap across rescalings,
   and all of them must be available again at the second root. */
static void test_discount_overlap(void)
{
    static const uint8_t encoded[] = {
        0xA1, 0x8D, 0x50, 0x01, 0x80, 0x00, 0xA8, 0xA4, 0x93, 0xAD, 0xE8, 0xA3,
        0x72, 0x2E, 0x8D, 0xA6, 0x27, 0xBF, 0x05, 0x5C, 0xF7, 0x09, 0x11, 0x47,
        0x71, 0x71, 0xD5, 0x23, 0xBF, 0x3F, 0x81, 0xF1, 0x41, 0xEF, 0x68, 0xA9,
        0x0A, 0x1D, 0x67, 0x12, 0xC1, 0x48, 0x7A, 0x22, 0xC0, 0x58, 0x5D, 0xDC,
        0x99, 0xA5, 0xD7, 0x9F, 0x89, 0xB0, 0x8D, 0x5E, 0x2D, 0xE4, 0x56, 0x4A,
        0xF6, 0x04, 0xF9, 0x4A, 0xD6, 0xB5, 0x63, 0x8F, 0x1F, 0x2A, 0x95, 0x11,
        0x8E, 0x8D, 0xA7, 0x05
    };
    uint8_t shape[65], op[256], leaf[258], guards[440] = {0};
    for (unsigned i = 25; i < sizeof guards; i += 4)
        guards[i] = 3;
    clarus_tree_streams streams = {
        .nodes = 514, .compact = true, .indexed = true, .dense = true, .guard_index = true,
        .guards = guards,
        .data = { shape, op, NULL, NULL, NULL, leaf },
        .size = { sizeof shape, sizeof op, 0, 0, 0, sizeof leaf }
    };
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_OK);
    for (unsigned i = 0; i < streams.nodes; i++)
        CHECK_EQ((shape[i / 8] >> (7 - i % 8)) & 1u, i % 257 >= 128);
    for (unsigned i = 0; i < sizeof op; i++)
        CHECK_EQ(op[i], 152);
    for (unsigned i = 0; i < sizeof leaf; i++)
        CHECK_EQ(leaf[i], 0);
    for (size_t cut = 0; cut < sizeof encoded; cut++)
        CHECK_EQ(clarus_tree_decode(streams, encoded, cut), CLARUS_E_DATA);
}

static void test_guard_resume(void)
{
    /* Descend through the first side of the root and the second side
       of each intervening guard. After the two answers at depth 256
       the next test belongs to the root's second side. One further
       pair starts a new root, with all discounts cleared. */
    static const uint8_t encoded[] = {
        0xA1, 0x01, 0x51, 0x01, 0x00, 0x13, 0xC0, 0xC3, 0xB3, 0xC1, 0x34, 0x0F,
        0xA8, 0xDA, 0xDE, 0xBA, 0xCA, 0xF6, 0x80, 0xE9, 0x4D, 0xC9, 0x53, 0x1C,
        0xF1, 0xF2, 0xAF, 0xF1, 0x9A, 0x74, 0xC9, 0x60, 0xFF, 0x38, 0x35, 0xC6,
        0x5D, 0x0F, 0x7C
    };
    uint8_t shape[65], op[258], leaf[260];
    clarus_tree_streams streams = {
        .nodes = 518, .compact = true, .indexed = true, .dense = true, .guard_index = true,
        .data = { shape, op, NULL, NULL, NULL, leaf },
        .size = { sizeof shape, sizeof op, 0, 0, 0, sizeof leaf }
    };
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_OK);
    CHECK_EQ(shape[0], 0x2A);
    for (unsigned i = 1; i < 63; i++)
        CHECK_EQ(shape[i], 0xAA);
    CHECK_EQ(shape[63], 0xAB);
    CHECK_EQ(shape[64], 0x6C);
    for (unsigned i = 0; i < sizeof op; i++)
        CHECK_EQ(op[i], 152);
    for (unsigned i = 0; i < sizeof leaf; i++)
        CHECK_EQ(leaf[i], 0);
    for (size_t cut = 0; cut < sizeof encoded; cut++)
        CHECK_EQ(clarus_tree_decode(streams, encoded, cut), CLARUS_E_DATA);
}

static void test_shape_context(void)
{
    /* The longest supported chain, then 257 answers cycling 1..8.
       The marker precedes a real step with the older-list flag. */
    uint8_t encoded[] = {
        0xC1, 0x01, 0x50, 0x01, 0x80, 0x00, 0xC9, 0x93, 0xF8, 0xAD, 0x65, 0xB2,
        0xD3, 0x6F, 0x85, 0xA1, 0xD0, 0xB2, 0x11, 0xF0
    };
    uint8_t shape[65], op[256], leaf[257];
    clarus_tree_streams streams = {
        .nodes = 513, .compact = true, .indexed = true, .dense = true, .guard_index = true,
        .data = { shape, op, NULL, NULL, NULL, leaf },
        .size = { sizeof shape, sizeof op, 0, 0, 0, sizeof leaf }
    };
    /* The repeated short guard fills the frequency counts under
       discounting and exercises both sides of the calibrated bits. */
    uint8_t adjusted[] = {
        0xA1, 0x05, 0x50, 0x01, 0x80, 0x14, 0x95, 0xF6, 0x9E, 0x95, 0x93, 0x36,
        0xE2, 0x5E, 0xD1, 0xFC, 0xC1, 0xE9, 0xAB, 0x7B, 0x9B, 0xC4, 0x72, 0x4F,
        0x71, 0x6F, 0x85, 0xA1, 0xD0, 0xB2, 0x11, 0xF0
    };
    for (unsigned mode = 0; mode < 2; mode++) {
        const uint8_t *src = mode ? adjusted : encoded;
        size_t size = mode ? sizeof adjusted : sizeof encoded;
        memset(op, 0, sizeof op);
        memset(leaf, 0, sizeof leaf);
        CHECK_EQ(clarus_tree_decode(streams, src, size), CLARUS_E_OK);
        for (unsigned i = 0; i < sizeof shape; i++)
            CHECK_EQ(shape[i], i < 32 ? 0 : i < 64 ? 255 : 128);
        for (unsigned i = 0; i < sizeof op; i++)
            CHECK_EQ(op[i], 255);
        for (unsigned i = 0; i < sizeof leaf; i++)
            CHECK_EQ(leaf[i], i % 8 + 1);
        for (size_t cut = 0; cut < size; cut++)
            CHECK_EQ(clarus_tree_decode(streams, src, cut), CLARUS_E_DATA);
    }
    adjusted[0] = 0xC1;  /* calibration requires open-guard discounts */
    CHECK_EQ(clarus_tree_decode(streams, adjusted, sizeof adjusted), CLARUS_E_DATA);
    encoded[3] = 0;  /* zero step */
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
    encoded[3] = 1;
    encoded[1] = 0xff;  /* missing prerequisites for other extensions */
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
    encoded[1] = 1;
    encoded[0] = 0xD1;  /* no depth groups */
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
    encoded[0] = 0xC1;
    streams.compact = false;
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
}

static void test_word_streams(void)
{
    /* A high initial bit is part of the state even without discounts.
       Two big-endian refills follow the big-endian state. */
    uint8_t encoded[] = {
        0xC1, 0x01, 0x51, 0x01, 0x00, 0x82, 0xD0, 0x1B, 0x62, 0x58, 0xDF, 0xB0, 0x4A,
        0, 0
    };
    size_t size = sizeof encoded - 2;
    uint8_t shape[4], leaf[27];
    clarus_tree_streams streams = {
        .nodes = 27, .compact = true, .indexed = true, .dense = true, .guard_index = true,
        .data = { shape, NULL, NULL, NULL, NULL, leaf },
        .size = { sizeof shape, 0, 0, 0, 0, sizeof leaf }
    };
    CHECK_EQ(clarus_tree_decode(streams, encoded, size), CLARUS_E_OK);
    for (unsigned i = 0; i < sizeof shape; i++)
        CHECK_EQ(shape[i], i == 3 ? 0xE0 : 0xFF);
    for (unsigned i = 0; i < sizeof leaf; i++)
        CHECK_EQ(leaf[i], i % 7 + 1);
    for (size_t cut = 0; cut < size; cut++)
        CHECK_EQ(clarus_tree_decode(streams, encoded, cut), CLARUS_E_DATA);
    CHECK_EQ(clarus_tree_decode(streams, encoded, size + 1), CLARUS_E_DATA);
    CHECK_EQ(clarus_tree_decode(streams, encoded, size + 2), CLARUS_E_DATA);
    encoded[2] = 0x52;  /* scoped masks require discounts */
    CHECK_EQ(clarus_tree_decode(streams, encoded, size), CLARUS_E_DATA);
    encoded[2] = 0x53;  /* unknown extension */
    CHECK_EQ(clarus_tree_decode(streams, encoded, size), CLARUS_E_DATA);

    /* With no decisions the initial and final states must both be 2^16. */
    streams.nodes = streams.size[TREE_SHAPE] = streams.size[TREE_LEAF] = 0;
    uint8_t empty[] = { 0xC1, 1, 0x51, 1, 0, 0, 1, 0, 0 };
    CHECK_EQ(clarus_tree_decode(streams, empty, sizeof empty), CLARUS_E_OK);
    empty[8] = 1;
    CHECK_EQ(clarus_tree_decode(streams, empty, sizeof empty), CLARUS_E_DATA);
    empty[6] = 0;
    empty[7] = empty[8] = 255;
    CHECK_EQ(clarus_tree_decode(streams, empty, sizeof empty), CLARUS_E_DATA);
}

static void test_relative_thresholds(void)
{
    /* Nested thresholds 100, 90, 95 (a reversed bound) and another
       90. Then INT32_MAX and INT32_MIN. IN at the same feature must
       leave the nearest LT visible. The second root starts fresh. */
    static const uint8_t separate[] = {
        0xC1, 0x02, 0x50, 0x01, 0x00, 0x73, 0xC0, 0x20, 0x9C, 0x00, 0x98, 0x15,
        0xF8, 0x9C, 0x96, 0x81, 0x7E, 0xA1, 0x65, 0x18, 0xFD, 0x34, 0x8D, 0x20,
        0xB2, 0x35, 0x6C, 0x02, 0xF6, 0x75, 0xC0, 0x5E, 0x5A, 0x2B, 0x8B
    };
    static const uint8_t combined[] = {
        0xA1, 0x03, 0x50, 0x01, 0x80, 0x02, 0x6D, 0xC3, 0x10, 0x12, 0x85, 0xBE,
        0xB6, 0x41, 0x8D, 0x37, 0xE2, 0x19, 0x23, 0xB7, 0xBE, 0x86, 0x17, 0xF8,
        0x50, 0x6D, 0x00, 0xE9, 0xDF, 0xE0, 0x8A, 0x7B, 0xFD, 0x46
    };
    static const uint8_t bits[] = { 0x0E, 0xCD, 0x9C };
    static const uint8_t sets[] = { 127, 128, 1, 126 };
    static const uint8_t limits[] = {
        200, 1, 180, 1, 190, 1, 180, 1, 254, 255, 255, 255, 15, 255, 255, 255, 255, 15, 130, 1
    };
    uint8_t shape[3], op[11], in[4], lt[20], leaf[12];

    for (unsigned dense = 0; dense < 2; dense++) {
        const uint8_t *src = dense ? combined : separate;
        size_t size = dense ? sizeof combined : sizeof separate;
        uint8_t tag = dense ? 136 : 160;
        const uint8_t ops[] = { tag, tag, 128, tag, tag, tag, tag, 128, (uint8_t)(tag - 1), 0, tag };
        clarus_tree_streams streams = {
            .nodes = 22, .compact = true, .indexed = true, .dense = dense != 0, .guard_index = true,
            .data = { shape, op, in, lt, NULL, leaf },
            .size = { sizeof shape, sizeof op, sizeof in, sizeof lt, 0, sizeof leaf }
        };
        CHECK_EQ(clarus_tree_decode(streams, src, size), CLARUS_E_OK);
        CHECK(memcmp(shape, bits, sizeof shape) == 0);
        CHECK(memcmp(op, ops, sizeof op) == 0);
        CHECK(memcmp(in, sets, sizeof in) == 0);
        CHECK(memcmp(lt, limits, sizeof lt) == 0);
        for (unsigned i = 0; i < sizeof leaf; i++)
            CHECK_EQ(leaf[i], i + 1);
        for (size_t cut = 0; cut < size; cut++)
            CHECK_EQ(clarus_tree_decode(streams, src, cut), CLARUS_E_DATA);
        for (unsigned i = 0; i < sizeof lt; i++) {
            streams.size[TREE_LT] = i;
            CHECK_EQ(clarus_tree_decode(streams, src, size), CLARUS_E_DATA);
        }
        streams.size[TREE_LT] = sizeof lt;
        streams.size[TREE_IN] = 0;
        CHECK_EQ(clarus_tree_decode(streams, src, size), CLARUS_E_DATA);
    }
}

static void test_masks_in_scope(void)
{
    /* Nine-bit sound groups. The first is 0x103. In the matching
       branch group 127 is a subset (0x101), but 128 needs an
       exception (5). Group 129 is 4 on the opposite branch. The
       final argument reuses 127 through a two-byte index. */
    static const uint8_t encoded[] = {
        0xB0, 0xA2, 0xD8, 0x1D, 0x10, 0x2E, 0x31, 0xA8, 0x6C, 0xE5, 0x3B, 0xFF,
        0xB1, 0x25, 0x0E, 0x5C, 0x62, 0x30, 0xAC, 0x03, 0x34, 0x87
    };
    static const uint8_t expected[147] = {
        [0] = 3, [1] = 1, [142] = 128, [143] = 128, [144] = 5, [145] = 8
    };
    static const uint8_t args[] = { 0, 127, 127, 127, 128, 1 };
    uint8_t shape[2], op[5], in[6], leaf[6], masks[148];
    clarus_tree_streams streams = {
        .nodes = 11, .compact = true, .indexed = true, .dense = true, .guard_index = true,
        .data = { shape, op, in, NULL, NULL, leaf },
        .size = { sizeof shape, sizeof op, sizeof in, 0, 0, sizeof leaf },
        .mask_count = 130, .mask_bits = 9, .mask_dst = masks
    };
    memset(masks, 0xFF, sizeof masks);
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_OK);
    CHECK(memcmp(masks, expected, sizeof expected) == 0);
    CHECK_EQ(masks[147], 255);
    CHECK_EQ(shape[0], 0x1C);
    CHECK_EQ(shape[1], 0xE0);
    CHECK(memcmp(in, args, sizeof in) == 0);
    for (unsigned i = 0; i < sizeof op; i++)
        CHECK_EQ(op[i], 128);
    for (unsigned i = 0; i < sizeof leaf; i++)
        CHECK_EQ(leaf[i], 0);
    for (size_t cut = 0; cut < sizeof encoded; cut++)
        CHECK_EQ(clarus_tree_decode(streams, encoded, cut), CLARUS_E_DATA);
    streams.mask_count = 131;
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
    streams.mask_count = 129;
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
    streams.mask_count = 127;
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
    streams.mask_count = UINT32_MAX;
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
    streams.mask_count = 130;
    streams.mask_bits = 64;
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
    streams.mask_bits = 9;
    streams.mask_dst = NULL;
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);

    /* Replace the outer test with a short comparison. The same
       mask and feature still apply on both sides, including the
       exceptional member. The dictionary contains the literal ID
       for slot zero as well as the short IN test on that feature. */
    static const uint8_t guards[440] = { [0] = 8, [24] = 8, 1, 0, 0 };
    uint8_t narrowed[] = {
        0xB1, 0x1D, 0x50, 0x01, 0x00, 0x81, 0x60, 0x9A, 0x00, 0x58, 0xA6, 0xD6,
        0x01, 0x4B, 0x58, 0x3F, 0xFD, 0xBB, 0xB0, 0xE2, 0x16, 0x07, 0x72, 0x4B,
        0x46, 0x53
    };
    /* The scoped word marker carries the flag even with a clear high bit. */
    uint8_t words[] = {
        0xB1, 0x1D, 0x52, 0x01, 0x00, 0x02, 0x88, 0x19, 0xE4, 0x05, 0xC6, 0x70,
        0x0C, 0x44, 0x9D, 0x4F, 0xFF, 0x04, 0x3F, 0x84, 0x95, 0x71, 0x98, 0x03,
        0xDC
    };
    streams.mask_dst = masks;
    streams.guards = guards;
    streams.size[TREE_IN]--;
    for (unsigned mode = 0; mode < 2; mode++) {
        const uint8_t *src = mode ? words : narrowed;
        size_t size = mode ? sizeof words : sizeof narrowed;
        memset(masks, 0xFF, sizeof masks);
        CHECK_EQ(clarus_tree_decode(streams, src, size), CLARUS_E_OK);
        CHECK(memcmp(masks, expected, sizeof expected) == 0);
        CHECK_EQ(masks[147], 255);
        CHECK(memcmp(in, args + 1, sizeof args - 1) == 0);
        CHECK_EQ(op[0], 152);
        for (unsigned i = 1; i < sizeof op; i++)
            CHECK_EQ(op[i], 128);
        for (size_t cut = 0; cut < size; cut++)
            CHECK_EQ(clarus_tree_decode(streams, src, cut), CLARUS_E_DATA);
    }
    words[2] = 0x51;  /* set contexts require masks in scope */
    CHECK_EQ(clarus_tree_decode(streams, words, sizeof words), CLARUS_E_DATA);
    narrowed[1] &= 0xf7;  /* needs the dense guard context */
    CHECK_EQ(clarus_tree_decode(streams, narrowed, sizeof narrowed), CLARUS_E_DATA);
    narrowed[1] |= 8;
    narrowed[5] &= 127;  /* needs masks in scope */
    CHECK_EQ(clarus_tree_decode(streams, narrowed, sizeof narrowed), CLARUS_E_DATA);
}

static void test_wide_mask(void)
{
    /* A zero width denotes the full 64 sounds. The first test limits
       the next group (127) to the top bit. Group 1 uses all 64 bits. */
    static const uint8_t guards[440] = { [0] = 8, [24] = 8, 1, 0, 0 };
    static const uint8_t encoded[] = {
        0xB1, 0x1D, 0x52, 0x01, 0x00, 0xA8, 0xBB, 0xC0, 0x8A, 0xFF, 0xB9, 0x78,
        0xDC, 0x30, 0xC2, 0x03, 0x19, 0x55, 0x32, 0xDD, 0xE3
    };
    static const uint8_t expected[1024] = {
        [7] = 128, [8] = 255, 255, 255, 255, 255, 255, 255, 255, [1023] = 128
    };
    uint8_t shape[1], op[2], in[2], leaf[3], masks[1025];
    clarus_tree_streams streams = {
        .nodes = 5, .compact = true, .indexed = true, .dense = true, .guard_index = true,
        .data = { shape, op, in, NULL, NULL, leaf },
        .size = { sizeof shape, sizeof op, sizeof in, 0, 0, sizeof leaf },
        .mask_count = 128, .mask_dst = masks, .guards = guards
    };
    memset(masks, 0xFF, sizeof masks);
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_OK);
    CHECK(memcmp(masks, expected, sizeof expected) == 0);
    CHECK_EQ(masks[sizeof expected], 255);
    CHECK_EQ(shape[0], 0x38);
    CHECK_EQ(op[0], 128);
    CHECK_EQ(op[1], 128);
    CHECK_EQ(in[0], 0);
    CHECK_EQ(in[1], 127);
    for (size_t cut = 0; cut < sizeof encoded; cut++)
        CHECK_EQ(clarus_tree_decode(streams, encoded, cut), CLARUS_E_DATA);
}

static void test_popular_answers(void)
{
    /* Populate both histories. Alternate two answers, then revisit the
       entire first list. The repeated positions cross several periods. */
    uint8_t encoded[] = {
        0xA1, 0x20, 0x50, 0x01, 0x80, 0x38, 0xA0, 0x79, 0xEB, 0x83, 0x8C, 0x76,
        0xFF, 0x45, 0xB7, 0xD7, 0x7B, 0x61, 0x8D, 0x0D, 0x7A, 0x3D, 0x41, 0x39
    };
    uint8_t shape[12], leaf[96];
    clarus_tree_streams streams = {
        .nodes = 96, .compact = true, .indexed = true, .dense = true, .guard_index = true,
        .data = { shape, NULL, NULL, NULL, NULL, leaf },
        .size = { sizeof shape, 0, 0, 0, 0, sizeof leaf }
    };
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_OK);
    for (unsigned i = 0; i < sizeof shape; i++)
        CHECK_EQ(shape[i], 255);
    for (unsigned i = 0; i < sizeof leaf; i++) {
        unsigned answer = i < 24 ? i : i < 64 ? (i - 24) % 2 : (i - 64) % 16;
        CHECK_EQ(leaf[i], answer + 1);
    }
    for (size_t cut = 0; cut < sizeof encoded; cut++)
        CHECK_EQ(clarus_tree_decode(streams, encoded, cut), CLARUS_E_DATA);
    encoded[4] = 0;  /* no second list */
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
    encoded[4] = 0x80;
    encoded[0] = 0xC1;  /* no odds tables */
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
}

/* Each byte encodes a pair of nested comparisons on both sides of
   guard 255 and one answer at the root. Fill the first list,
   spill into the older one and revisit both common and rare ranks. */
static void test_parent_rank(void)
{
    uint8_t encoded[] = {
        0xA1, 0x60, 0x50, 0x01, 0x80, 0x00, 0xB6, 0x37, 0xFA, 0x5F, 0x99, 0xFE,
        0xBA, 0xED, 0xE6, 0x04, 0x69, 0xC6, 0xD1, 0x32, 0x9E, 0x5E, 0x1E, 0x34,
        0x6C, 0xC5, 0x03, 0xCD, 0xBA, 0xD1, 0x02, 0xE2, 0x84, 0xA2, 0x51, 0xB5,
        0x18, 0x77, 0xD9, 0xC8, 0x1F, 0xE0, 0x2E, 0x16, 0x7E, 0x49, 0xCB, 0xCA,
        0x75, 0xC1, 0x0D, 0x72, 0xC2, 0x27, 0x9D, 0x25, 0x05, 0x2E, 0xD0, 0xEC,
        0x98, 0x4A, 0x06, 0xFB, 0xA6, 0xC5, 0x9F, 0x48, 0xD0, 0x16, 0x53, 0x4F,
        0x67
    };
    uint8_t shape[24], op[72], leaf[120];
    clarus_tree_streams streams = {
        .nodes = 192, .compact = true, .indexed = true, .dense = true, .guard_index = true,
        .data = { shape, op, NULL, NULL, NULL, leaf },
        .size = { sizeof shape, sizeof op, 0, 0, 0, sizeof leaf }
    };
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_OK);
    for (unsigned i = 0; i < sizeof shape; i++)
        CHECK_EQ(shape[i], 0x37);
    for (unsigned i = 0; i < sizeof op; i++)
        CHECK_EQ(op[i], i % 3 == 1 ? 152 : 255);
    for (unsigned i = 0; i < sizeof leaf; i++) {
        unsigned answer = i < 24 ? i : i % 3 ? i % 16 : i % 2;
        CHECK_EQ(leaf[i], answer + 1);
    }
    for (size_t cut = 0; cut < sizeof encoded; cut++)
        CHECK_EQ(clarus_tree_decode(streams, encoded, cut), CLARUS_E_DATA);
    encoded[1] = 0x40;  /* needs recent answer counts */
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
    encoded[1] = 0xE0;  /* no calibration or implied comparisons */
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
    encoded[1] = 0x60;
    encoded[4] = 0;  /* no second list */
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
    encoded[4] = 0x80;
    encoded[0] = 0xC1;  /* no odds tables */
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
}

/* Encoded with the original per-interval sums. Each run of 32 drives
   a hit count to its limit. Cycle through twice the recent capacity to
   move entries across the middle of the list and into the older one. */
static void test_rank_sums(void)
{
    static const uint8_t encoded[] = {
        0xA1, 0x61, 0x51, 0x01, 0x80, 0x00, 0x2D, 0xFB, 0x4B, 0x4D, 0x3B, 0x49,
        0xE7, 0xFB, 0xBF, 0x04, 0xF8, 0xB4, 0x69, 0xE0, 0x60, 0x9B, 0xB8, 0x44,
        0x3D, 0x48, 0x0C, 0xB5, 0xDC, 0xEA, 0x70, 0x3D, 0xA9, 0x64, 0xAA, 0xA5,
        0x01, 0x72, 0x86, 0xD5, 0xC6, 0x4A, 0x10, 0x6E, 0xF9, 0x5A, 0xFC, 0x26,
        0x2D, 0x63, 0x71, 0xE6, 0x3E, 0x72, 0x53, 0x7B, 0x4A, 0x74, 0xDC, 0x21,
        0xE0, 0xF3, 0x7F, 0x29, 0x35, 0x14, 0xEE, 0xCC, 0x7B, 0xCC, 0xAD, 0xBC,
        0x87
    };
    uint8_t shape[64], leaf[512];
    clarus_tree_streams streams = {
        .nodes = 512, .compact = true, .indexed = true, .dense = true, .guard_index = true,
        .data = { shape, NULL, NULL, NULL, NULL, leaf },
        .size = { sizeof shape, 0, 0, 0, 0, sizeof leaf }
    };
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_OK);
    for (unsigned i = 0; i < sizeof shape; i++)
        CHECK_EQ(shape[i], 255);
    for (unsigned i = 0; i < sizeof leaf; i++) {
        unsigned k = i % 64;
        unsigned expected = k < 32 ? 1 + i / 64 : k < 48 ? 1 + (k - 32) : 32 - (k - 48);
        CHECK_EQ(leaf[i], expected);
    }
}

static void test_older_answers(void)
{
    /* Four passes over 24 distinct answers, eight with two bytes.
       The first list alone misses every time. On the second pass
       the older list recovers both lengths. */
    static const uint8_t encoded[] = {
        0xC1, 0x01, 0x80, 0x06, 0x7D, 0x3C, 0xA3, 0x4B, 0xBC, 0x18, 0x10, 0xDE,
        0x0F, 0x2A, 0x4D, 0xE2, 0x59
    };
    uint8_t shape[12], leaf[128];
    clarus_tree_streams streams = {
        .nodes = 96, .compact = true, .indexed = true, .dense = true, .guard_index = true,
        .data = { shape, NULL, NULL, NULL, NULL, leaf },
        .size = { sizeof shape, 0, 0, 0, 0, sizeof leaf }
    };
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_OK);
    for (unsigned i = 0; i < sizeof shape; i++)
        CHECK_EQ(shape[i], 255);
    unsigned pos = 0;
    for (unsigned i = 0; i < streams.nodes; i++) {
        unsigned x = i % 24;
        CHECK_EQ(leaf[pos], x < 16 ? x + 1 : 48);
        pos++;
        if (x >= 16) {
            CHECK_EQ(leaf[pos], x);
            pos++;
        }
    }
    for (size_t cut = 0; cut < sizeof encoded; cut++)
        CHECK_EQ(clarus_tree_decode(streams, encoded, cut), CLARUS_E_DATA);
    streams.size[TREE_LEAF]--;
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
    streams.size[TREE_LEAF]++;
    streams.target_pairs = true;
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
    streams.target_pairs = false;
    streams.compact = false;
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
}

/* 48 trees. The argument streams have 2, 3 and 5 bytes per test.
   Feature 251 uses an extended opcode and the counts cross the
   adaptation threshold several times. */
static void test_feature_tail(void)
{
    uint8_t encoded[] = {
        0xF0, 0x04, 0xF6, 0x02, 0x80, 0x55, 0x43, 0xBD, 0x86, 0x1B, 0x05, 0x2C,
        0x03, 0x82, 0x1C, 0xFF, 0xFF, 0xFA, 0xCF, 0xE0, 0x52, 0xE0, 0x56, 0x54,
        0x88, 0x7C, 0x1A, 0x12, 0xDA, 0xC5, 0xBD, 0xD9, 0x3E, 0x8D, 0x39, 0xBB,
        0x63, 0x7F, 0x12, 0x63, 0x88, 0x9E, 0x90, 0xBD, 0x96, 0x63, 0x31, 0xEB,
        0x68, 0x2D, 0x7A, 0x64, 0x07, 0xBD, 0xA1, 0xA8, 0x12, 0x6E, 0xFB, 0x55,
        0x4E, 0x7A, 0xFA, 0xC7, 0x51, 0xF0, 0x42, 0xD5, 0xA7, 0x67, 0x6A, 0xF9,
        0xB8, 0x7C, 0x58, 0x97, 0x83, 0x56, 0xFC, 0x28, 0x6A, 0x46, 0x67, 0x69,
        0x01, 0xBC, 0xBC, 0x21, 0x84, 0xA3, 0xB0, 0x40, 0x4D, 0xE7, 0x95, 0x70,
        0x8C, 0x80, 0xCD, 0x10
    };
    const uint8_t shape[] = { 0x36, 0x6C, 0xD9, 0xB3, 0x66, 0xCD, 0x9B };
    const uint8_t ops[] = { 128, 160, 223, 251 }, answers[] = { 1, 2, 3, 4 };
    const uint8_t set[] = { 165, 1 }, threshold[] = { 128, 172, 1 }, value[] = { 255, 255, 255, 255, 15 };
    uint8_t bits[42], op[192], in[96], lt[144], eq[240], leaf[192];
    clarus_tree_streams streams = {
        .nodes = 336,
        .data = { bits, op, in, lt, eq, leaf },
        .size = { sizeof bits, sizeof op, sizeof in, sizeof lt, sizeof eq, sizeof leaf },
        .indexed = true
    };

    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_OK);
    for (unsigned i = 0; i < 6; i++)
        CHECK(memcmp(bits + 7 * i, shape, sizeof shape) == 0);
    for (unsigned i = 0; i < 48; i++) {
        CHECK(memcmp(op + 4 * i, ops, sizeof ops) == 0);
        CHECK(memcmp(in + 2 * i, set, sizeof set) == 0);
        CHECK(memcmp(lt + 3 * i, threshold, sizeof threshold) == 0);
        CHECK(memcmp(eq + 5 * i, value, sizeof value) == 0);
        CHECK(memcmp(leaf + 4 * i, answers, sizeof answers) == 0);
    }
    for (size_t cut = 0; cut < sizeof encoded; cut++)
        CHECK_EQ(clarus_tree_decode(streams, encoded, cut), CLARUS_E_DATA);
    encoded[0] = 0xB0;  /* missing shared predictions */
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
    encoded[0] = 0xE0;  /* missing branch history */
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
    encoded[0] = 0xF0;
    streams.indexed = false;
    CHECK_EQ(clarus_tree_decode(streams, encoded, sizeof encoded), CLARUS_E_DATA);
}

static void test_table_v2(void)
{
    /* 2 rows, 4 cols testing:
       col 0: BLOCKED_FC ("cat", "cats")
       col 1: FIXED_B64_DELTA (6 chars = 2 triplets: values {1, 3} -> "001003", {2, 2} -> "002002")
       col 2: DICT_COMPACT (16-bit split indices, 2 unique strings "x", "yy")
       col 3: BLOCKED_SEMIPIPE ("10|10|-5|ab", "20|20|3000|abc;21|21|0|abd") */
    uint8_t tbl[512], raw_pool[512], enc[512], cf[600];
    size_t tlen, ep = 0, cflen = 0, padded;

    memset(tbl, 0, sizeof tbl);
    put32(tbl + 0, 2);
    put32(tbl + 4, 4);
    put32(tbl + 8, CLARUS_PK_TABLE_V2);
    put32(tbl + 12, 16);
    {
        size_t at = 16 + 4 * 16;
        uint8_t *cd;

        /* col 0: BLOCKED (shift=4 -> 1 block), data = "\3cat\4cats" (9 bytes) */
        cd = tbl + 16;
        cd[0] = CLARUS_PK_COL_BLOCKED; cd[1] = 4; put16(cd + 2, 0);
        put32(cd + 4, (uint32_t)at); put32(tbl + at, 0); at += 4;
        put32(cd + 8, (uint32_t)at); put32(cd + 12, 9);
        tbl[at++] = 3; memcpy(tbl + at, "cat", 3); at += 3;
        tbl[at++] = 4; memcpy(tbl + at, "cats", 4); at += 4;

        /* col 1: FIXED (nuniq=6) */
        cd = tbl + 32;
        cd[0] = CLARUS_PK_COL_FIXED; cd[1] = 0; put16(cd + 2, 6);
        put32(cd + 4, 0); put32(cd + 8, (uint32_t)at); put32(cd + 12, 0);
        memcpy(tbl + at, "001003002002", 12); at += 12;

        /* col 2: DICT (bits=16, nuniq=2: "x", "yy"; row ids 1, 0) */
        cd = tbl + 48;
        cd[0] = CLARUS_PK_COL_DICT; cd[1] = 16; put16(cd + 2, 2);
        put32(cd + 4, (uint32_t)at);
        put16(tbl + at, 1); put16(tbl + at + 2, 0); at += 4;
        put32(cd + 8, (uint32_t)at);
        put32(tbl + at, 0); put32(tbl + at + 4, 1); put32(tbl + at + 8, 3); at += 12;
        put32(cd + 12, (uint32_t)at);
        memcpy(tbl + at, "xyy", 3); at += 3;

        /* col 3: BLOCKED (shift=4 -> 1 block), semipipe */
        {
            static const char r0[] = "10|10|-5|ab";
            static const char r1[] = "20|20|3000|abc;21|21|0|abd";
            uint32_t ssz = (uint32_t)(1 + sizeof r0 - 1 + 1 + sizeof r1 - 1);

            cd = tbl + 64;
            cd[0] = CLARUS_PK_COL_BLOCKED; cd[1] = 4; put16(cd + 2, 0);
            put32(cd + 4, (uint32_t)at); put32(tbl + at, 0); at += 4;
            put32(cd + 8, (uint32_t)at); put32(cd + 12, ssz);
            tbl[at++] = (uint8_t)(sizeof r0 - 1);
            memcpy(tbl + at, r0, sizeof r0 - 1); at += sizeof r0 - 1;
            tbl[at++] = (uint8_t)(sizeof r1 - 1);
            memcpy(tbl + at, r1, sizeof r1 - 1); at += sizeof r1 - 1;
        }
        tlen = at;
    }

    /* Build TABLE_V2 encoded payload matching src/pack/filter.c */
    memcpy(enc + ep, tbl, 80); ep += 80;
    enc[ep++] = 2; /* TCOL_BLOCKED_FC */
    enc[ep++] = 3; /* TCOL_FIXED_B64_DELTA */
    enc[ep++] = 4; /* TCOL_DICT_COMPACT */
    enc[ep++] = 5; /* TCOL_BLOCKED_SEMIPIPE */

    /* col 0 FC: (0,3,"cat"), (3,1,"s") = 8 bytes */
    put32(enc + ep, 8); ep += 4;
    enc[ep++] = 0; enc[ep++] = 3; memcpy(enc + ep, "cat", 3); ep += 3;
    enc[ep++] = 3; enc[ep++] = 1; enc[ep++] = 's';

    /* col 1 B64_DELTA: row0 deltas (1, 2), row1 deltas (2, 0) -> lo=[1,2,2,0], hi=[0,0,0,0] */
    enc[ep++] = 1; enc[ep++] = 2; enc[ep++] = 2; enc[ep++] = 0;
    enc[ep++] = 0; enc[ep++] = 0; enc[ep++] = 0; enc[ep++] = 0;

    /* col 2 DICT_COMPACT: lens=[1,2], pool="xyy", split lo=[1,0], hi=[0,0] */
    enc[ep++] = 1; enc[ep++] = 2;
    memcpy(enc + ep, "xyy", 3); ep += 3;
    enc[ep++] = 1; enc[ep++] = 0; enc[ep++] = 0; enc[ep++] = 0;

    /* col 3 SEMIPIPE: K=4, nent=3, row_cnt=[1,2], fmode=[S16_LE, COPY_PREV, S16_SPLIT, STR_FC] */
    enc[ep++] = 4;
    put32(enc + ep, 3); ep += 4;
    enc[ep++] = 1; enc[ep++] = 2;
    enc[ep++] = 1; enc[ep++] = 2; enc[ep++] = 4; enc[ep++] = 3;
    /* f0 S16_LE: 10, 20, 21 */
    put16(enc + ep, 10); ep += 2; put16(enc + ep, 20); ep += 2; put16(enc + ep, 21); ep += 2;
    /* f1 COPY_PREV: 0 bytes */
    /* f2 S16_SPLIT: -5 (0xFFFB), 3000 (0x0BB8), 0 (0x0000) */
    enc[ep++] = 0xFB; enc[ep++] = 0xB8; enc[ep++] = 0x00;
    enc[ep++] = 0xFF; enc[ep++] = 0x0B; enc[ep++] = 0x00;
    /* f3 STR_FC: (0,"ab\0"), (2,"c\0"), (2,"d\0") = 10 bytes */
    put32(enc + ep, 10); ep += 4;
    enc[ep++] = 0; enc[ep++] = 'a'; enc[ep++] = 'b'; enc[ep++] = 0;
    enc[ep++] = 2; enc[ep++] = 'c'; enc[ep++] = 0;
    enc[ep++] = 2; enc[ep++] = 'd'; enc[ep++] = 0;

    padded = (tlen + 7u) & ~(size_t)7u;
    memset(raw_pool, 0, padded);
    memcpy(raw_pool, tbl, tlen);

    memcpy(cf + cflen, CLARUS_PK_FILT_MAGIC, 4); cflen += 4;
    put32(cf + cflen, 1); cflen += 4;
    cf[cflen++] = CLARUS_PK_CODEC_TABLE_V2;
    put32(cf + cflen, (uint32_t)tlen); cflen += 4;
    put32(cf + cflen, (uint32_t)ep);   cflen += 4;
    memcpy(cf + cflen, enc, ep);       cflen += ep;

    fuzz_cf01(cf, cflen, raw_pool, padded, 600);
}

/* The first and third entries share a class and an accent. Grouping
   visits entries 1, 0, 2. Keep the two rows in their original order. */
static void test_utf8_page(void)
{
    /* カキ, empty, カン. The final field keeps the first character
       of the first field, skipping the intervening empty reading. */
    static const uint8_t words[] =
        "\0101|\xe3\x82\xab\xe3\x82\xad" "\0022|" "\0103|\xe3\x82\xab\xe3\x83\xb3";
    static const uint8_t payload[] = {
        2, 3, 0, 0, 0, 1, 1, 1, FMODE_S16_LE, FMODE_UTF8_PAGE,
        1, 0, 2, 0, 3, 0,
        8, 0, 0, 0, 0x61, 0, 0x80, 0x2b, 0x2d, 255, 0x81, 0x73
    };
    uint8_t raw[64] = { 0 }, out[64], cf[50 + sizeof payload] = { 0 };
    put32(raw, 3);
    put32(raw + 4, 1);
    put32(raw + 8, CLARUS_PK_TABLE_V2);
    put32(raw + 12, 16);
    raw[16] = CLARUS_PK_COL_BLOCKED;
    raw[17] = 2;
    put32(raw + 20, 32);
    put32(raw + 24, 36);
    put32(raw + 28, sizeof words - 1);
    memcpy(raw + 36, words, sizeof words - 1);
    memcpy(cf, CLARUS_PK_FILT_MAGIC, 4);
    put32(cf + 4, 1);
    cf[8] = CLARUS_PK_CODEC_TABLE_V2;
    put32(cf + 9, 36 + sizeof words - 1);
    put32(cf + 13, sizeof cf - 17);
    memcpy(cf + 17, raw, 32);
    cf[49] = TCOL_BLOCKED_SEMIPIPE;
    memcpy(cf + 50, payload, sizeof payload);
    fuzz_cf01(cf, sizeof cf, raw, sizeof raw, 500);

    static const uint8_t invalid[][2] = {
        { 16, 1 }, { 20, 0 }, { 21, 2 }, { 22, 127 }, { 22, 129 },
        { 22, 255 }, { 26, 131 }, { 27, 128 }
    };
    for (unsigned i = 0; i < CLARUS_COUNT(invalid); i++) {
        unsigned off = invalid[i][0];
        cf[50 + off] = invalid[i][1];
        CHECK_EQ(clarus_pk_unfilter(cf, sizeof cf, out, sizeof out), CLARUS_E_DATA);
        cf[50 + off] = payload[off];
    }
}

static void test_kana_endings(void)
{
    /* 日, 日は, 日も, 日もね. Take ニチ literally, then reuse it
       through a pair, a prefix and an escaped prefix respectively. */
    static const uint8_t keys[] = {
        1, 0x65, 0xe5, 0x12, 0x30, 0x6f, 0x12, 0x30, 0x82, 0x23, 0x30, 0x6d
    };
    static const uint8_t words[] = {
        8, 0, 16, 0, 0, 0, 0, 75, 65,
        9, 0, 24, 0, 0, 0, 0, 75, 65, 79,
        9, 0, 24, 0, 0, 0, 0, 75, 65, 98,
        10, 0, 32, 0, 0, 0, 0, 75, 65, 98, 77,
        0, 0, 2, 0, '|', '|'
    };
    static const uint8_t sorted[] = {
        4, 0, 0, 0, 1, 0, 0, 0, 3, 0,
        1, 0x12, 0x12, 0x23, 19, 0xe5, 0x65, 0x6f, 0x30, 0x6d, 0x30, 0, 1, 2
    };
    static const uint8_t modes[] = {
        5 | SEMIPIPE_PACKED, 4, 0, 0, 0, FMODE_S16_LE, FMODE_COPY_PREV,
        FMODE_COST_DELTA, FMODE_KANA_ENDING, FMODE_GROUPED_TAIL
    };
    static const uint8_t kana[] = { 128, 75, 65, 129, 0, 145, 254, 3, 2 };
    static const uint8_t parts[] = {
        4, 0, 6, 0, 128, 0xcd, 0x30, 2, 19, 128, 3, 0x35,
        1, 1, 1, 2,
        128 + 77, 128 + 79, 128 + 98, 128 + 75, 128 + 75, 65,
        KANA_DEFAULT + 1, KANA_DEFAULT, KANA_LITERAL, KANA_LIST,
        3, 75, 65, 98, 0, 0, 0
    };
    enum { FIELDS = 67 + sizeof sorted, MAP = FIELDS + sizeof modes, COST = MAP + 8 + 2 * SEMIPIPE_CODES,
           PAGE = COST + 8 + 2 * SEMIPIPE_CLASSES, TAIL = PAGE + 4 + sizeof kana,
           FIRST = TAIL + 20, SECOND = FIRST - sizeof kana + sizeof parts };
    uint8_t cf[SECOND + 4] = { 0 }, raw[120] = { 0 }, out[120];

    put32(raw, 4);
    put32(raw + 4, 2);
    put32(raw + 8, CLARUS_PK_TABLE_V2);
    put32(raw + 12, 16);
    raw[16] = CLARUS_PK_COL_FRONT;
    raw[17] = 2;
    put32(raw + 20, 48);
    put32(raw + 24, 52);
    put32(raw + 28, sizeof keys);
    raw[32] = CLARUS_PK_COL_ANALYSES;
    raw[33] = 2;
    put16(raw + 34, 1);
    put32(raw + 36, 64);
    put32(raw + 40, 68);
    put32(raw + 44, sizeof words - 6);
    memcpy(raw + 52, keys, sizeof keys);
    memcpy(raw + 68, words, sizeof words);

    memcpy(cf, CLARUS_PK_FILT_MAGIC, 4);
    put32(cf + 4, 1);
    cf[8] = CLARUS_PK_CODEC_TABLE_V2;
    put32(cf + 9, 68 + sizeof words);
    put32(cf + 13, FIRST - 17);
    memcpy(cf + 17, raw, 48);
    cf[65] = TCOL_BLOCKED_SORTED;
    cf[66] = TCOL_BLOCKED_SEMIPIPE;
    memcpy(cf + 67, sorted, sizeof sorted);
    memcpy(cf + FIELDS, modes, sizeof modes);
    put32(cf + MAP, 2 * SEMIPIPE_CODES + 4);
    put32(cf + COST, 2 * SEMIPIPE_CLASSES + 4);
    put32(cf + PAGE, sizeof kana);
    memcpy(cf + PAGE + 4, kana, sizeof kana);
    put32(cf + TAIL, 16);
    put16(cf + TAIL + 4, 1);
    put16(cf + TAIL + 8, 2);
    cf[TAIL + 10] = cf[TAIL + 11] = '|';
    fuzz_cf01(cf, FIRST, raw, sizeof raw, 500);

    /* Missing pair, invalid literal, prefix longer than the previous
       reading, non-kana ending, short escape, nonexistent pair slot. */
    static const uint8_t bad[][2] = { { 1, 0 }, { 2, 17 }, { 7, 4 }, { 8, 4 }, { 5, 254 }, { 4, 1 } };
    for (unsigned i = 0; i < CLARUS_COUNT(bad); i++) {
        unsigned at = PAGE + 4 + bad[i][0];
        cf[at] = bad[i][1];
        CHECK_EQ(clarus_pk_unfilter(cf, FIRST, out, sizeof out), CLARUS_E_DATA);
        cf[at] = kana[bad[i][0]];
    }

    /* The same readings, this time using lists for ネ, ハ, モ, 日.
       Choose the second option ニチ for 日 and reuse that choice in
       the same position. A literal leaves the previous choices intact. */
    memmove(cf + PAGE + 4 + sizeof parts, cf + TAIL, FIRST - TAIL);
    put32(cf + 13, SECOND - 17);
    cf[FIELDS + 8] = FMODE_KANA_PARTS;
    put32(cf + PAGE, sizeof parts);
    memcpy(cf + PAGE + 4, parts, sizeof parts);
    fuzz_cf01(cf, SECOND, raw, sizeof raw, 1600);

    /* Missing key, overflowing key gap, bad count, missing fragment
       start, position outside the spelling, unknown rank and bad tail. */
    static const uint8_t invalid[][2] = {
        { 7, 0 }, { 11, 255 }, { 12, 16 }, { 16, 77 }, { 22, KANA_DEFAULT + 16 + 1 },
        { 22, KANA_DEFAULT + 2 }, { 26, 7 }, { 27, 128 }, { 32, 1 }
    };
    for (unsigned i = 0; i < CLARUS_COUNT(invalid); i++) {
        unsigned at = PAGE + 4 + invalid[i][0];
        cf[at] = invalid[i][1];
        CHECK_EQ(clarus_pk_unfilter(cf, SECOND, out, sizeof out), CLARUS_E_DATA);
        cf[at] = parts[invalid[i][0]];
    }

    /* A small vowel in the third reading moves it into the first
       length group. Its second accent ID now precedes the second row. */
    enum { ACCENTS = SECOND - 20, THIRD = 68 + 9 + 10, POOL = 68 + sizeof words - 6 };
    static const uint8_t accents[] = { 0, 0, 2, 0, 4, 0, '|', '|', '1', '|' };
    cf[PAGE + 4 + 29] = raw[THIRD + 9] = 33; /* ァ */
    cf[FIELDS + 9] = FMODE_MORA_TAIL;
    put16(cf + 17 + 34, 2);
    put16(raw + 34, 2);
    raw[THIRD + 5] = 1;
    memcpy(raw + POOL, accents, sizeof accents);
    put32(cf + 9, POOL + sizeof accents);
    put32(cf + 13, sizeof cf - 17);
    put32(cf + ACCENTS, 20);
    put16(cf + ACCENTS + 4, 2);
    memcpy(cf + ACCENTS + 6, accents, sizeof accents);
    cf[ACCENTS + 17] = 1;
    fuzz_cf01(cf, sizeof cf, raw, sizeof raw, 800);
    cf[ACCENTS + 17] = 2;
    CHECK_EQ(clarus_pk_unfilter(cf, sizeof cf, out, sizeof out), CLARUS_E_DATA);
    cf[ACCENTS + 17] = 1;
    cf[FIELDS + 8] = FMODE_UTF8_PAGE;
    CHECK_EQ(clarus_pk_unfilter(cf, sizeof cf, out, sizeof out), CLARUS_E_DATA);

    /* The first cost comes from the kanji class, the rest from the
       previous row plus one. Cross both signed limits in corrections. */
    enum { BY_CLASS = COST + 4 + 2 * COST_PAIRS, CODES = BY_CLASS + 2 * COST_BY_SCRIPT,
           SIZE = CODES + 4 + sizeof cf - PAGE };
    uint8_t *script = calloc(1, SIZE);
    CHECK(script != NULL);
    memcpy(script, cf, COST);
    put32(script + 13, SIZE - 17);
    script[FIELDS + 7] = FMODE_COST_SCRIPT;
    script[FIELDS + 8] = FMODE_KANA_PARTS;
    put32(script + COST, CODES - COST);
    put16(script + COST + 4 + 2 * clarus_cost_pair(0, 0, true), COST_ABSOLUTE);
    put16(script + COST + 4 + 2 * clarus_cost_pair(1, 0, true), 1);
    put16(script + BY_CLASS + 2 * 3 * SEMIPIPE_CLASSES, 32767);
    script[CODES + 2] = 3; /* -2 */
    script[CODES + 3] = 2; /* +1 */
    memcpy(script + CODES + 4, cf + PAGE, sizeof cf - PAGE);
    put16(raw + 68 + 3, 32767);
    put16(raw + 68 + 9 + 3, 32768);
    put16(raw + THIRD + 3, 32767);
    put16(raw + THIRD + 10 + 3, 32769);
    fuzz_cf01(script, SIZE, raw, sizeof raw, 500);
    /* Only the first cost uses a direct correction. A length that
       moves even one byte across the boundary must be rejected. */
    enum { DIRECTORY = 4 * COST_GROUPS };
    uint8_t *groups = calloc(1, SIZE + DIRECTORY);
    CHECK(groups != NULL);
    memcpy(groups, script, CODES);
    memcpy(groups + CODES + DIRECTORY, script + CODES, SIZE - CODES);
    put32(groups + 13, SIZE + DIRECTORY - 17);
    groups[FIELDS + 7] = FMODE_COST_GROUPS;
    put32(groups + COST, CODES - COST + DIRECTORY);
    put32(groups + CODES, 1);
    fuzz_cf01(groups, SIZE + DIRECTORY, raw, sizeof raw, 400);
    put32(groups + CODES, 0);
    CHECK_EQ(clarus_pk_unfilter(groups, SIZE + DIRECTORY, out, sizeof out), CLARUS_E_DATA);
    put32(groups + CODES, 2);
    CHECK_EQ(clarus_pk_unfilter(groups, SIZE + DIRECTORY, out, sizeof out), CLARUS_E_DATA);
    put32(groups + CODES, UINT32_MAX);
    CHECK_EQ(clarus_pk_unfilter(groups, SIZE + DIRECTORY, out, sizeof out), CLARUS_E_DATA);
    put32(groups + COST, CODES - COST + DIRECTORY - 5);
    CHECK_EQ(clarus_pk_unfilter(groups, SIZE + DIRECTORY, out, sizeof out), CLARUS_E_DATA);
    free(groups);

    put32(script + COST, CODES - COST - 5);
    CHECK_EQ(clarus_pk_unfilter(script, SIZE, out, sizeof out), CLARUS_E_DATA);
    free(script);
    CHECK_EQ(clarus_cost_script(0x3042), SEMIPIPE_CLASSES);
    CHECK_EQ(clarus_cost_script(0x30a2), 2 * SEMIPIPE_CLASSES);
    CHECK_EQ(clarus_cost_script('a'), 0);
}

static void test_grouped_tail(void)
{
    static const uint8_t words[] = "\0102|-5|x|a" "\0210|3000|y|;2|0|x|a";
    static const uint8_t payload[] = {
        3, 3, 0, 0, 0, 1, 2,
        FMODE_S16_LE, FMODE_S16_SPLIT, FMODE_GROUPED_TAIL,
        2, 0, 0, 0, 2, 0,               /* classes */
        0xb8, 0xfb, 0, 0x0b, 0xff, 0,   /* costs in class order */
        19, 0, 0, 0, 2, 0,              /* payload bytes, distinct endings */
        0, 0, 3, 0, 5, 0,
        'x', '|', 'a', 'y', '|',
        1, 0, 0, 0, 0, 0                /* indices in class order */
    };
    uint8_t raw[64] = { 0 }, out[64], cf[50 + sizeof payload] = { 0 };

    put32(raw, 2);
    put32(raw + 4, 1);
    put32(raw + 8, CLARUS_PK_TABLE_V2);
    put32(raw + 12, 16);
    raw[16] = CLARUS_PK_COL_BLOCKED;
    raw[17] = 1;
    put32(raw + 20, 32);
    put32(raw + 24, 36);
    put32(raw + 28, sizeof words - 1);
    memcpy(raw + 36, words, sizeof words - 1);
    memcpy(cf, CLARUS_PK_FILT_MAGIC, 4);
    put32(cf + 4, 1);
    cf[8] = CLARUS_PK_CODEC_TABLE_V2;
    put32(cf + 9, 36 + sizeof words - 1);
    put32(cf + 13, sizeof cf - 17);
    memcpy(cf + 17, raw, 32);
    cf[49] = TCOL_BLOCKED_SEMIPIPE;
    memcpy(cf + 50, payload, sizeof payload);
    fuzz_cf01(cf, sizeof cf, raw, sizeof raw, 500);

    /* Group without a class, wrong field position, class out of range,
       short header, invalid directory and out-of-range indices. */
    static const uint8_t invalid[][2] = {
        { 7, FMODE_S16_SPLIT }, { 8, FMODE_GROUPED_TAIL }, { 11, 8 },
        { 22, 3 }, { 26, 0 }, { 26, 255 }, { 28, 1 }, { 30, 6 }, { 32, 4 },
        { 39, 2 }, { 43, 1 }
    };
    for (unsigned i = 0; i < CLARUS_COUNT(invalid); i++) {
        unsigned offset = invalid[i][0];

        cf[50 + offset] = invalid[i][1];
        CHECK_EQ(clarus_pk_unfilter(cf, sizeof cf, out, sizeof out), CLARUS_E_DATA);
        cf[50 + offset] = payload[offset];
    }

    /* Drop both row counts and the six class bytes. A table code
       gives class 2 at row end, a literal gives class 0 with another
       analysis to follow. Cost and ending order stay unchanged. */
    enum { MAP = 62, START = MAP + 2 * SEMIPIPE_CODES, REST = START + 4 };
    uint8_t packed[REST + sizeof payload - 16] = { 0 };
    memcpy(packed, cf, 55);
    put32(packed + 13, sizeof packed - 17);
    packed[50] |= SEMIPIPE_PACKED;
    memcpy(packed + 55, payload + 7, 3);
    put32(packed + 58, 2 * SEMIPIPE_CODES + 4);
    put16(packed + MAP, 4);
    packed[START + 1] = SEMIPIPE_CODES;
    packed[START + 2] = 1;
    memcpy(packed + REST, payload + 16, sizeof payload - 16);
    fuzz_cf01(packed, sizeof packed, raw, sizeof raw, 500);

    /* A class-2 baseline near INT16_MAX exercises wraparound. Residuals
       32765, 32764, -32766 give the original costs -5, 3000 and 0. */
    enum { BASE = REST + 4, COST = BASE + 2 * SEMIPIPE_CLASSES };
    static uint8_t delta[COST + 5 + sizeof payload - 22];
    memcpy(delta, packed, REST);
    put32(delta + 13, sizeof delta - 17);
    delta[56] = FMODE_COST_DELTA;
    put32(delta + REST, 2 * SEMIPIPE_CLASSES + 5);
    put16(delta + BASE, (uint16_t)-29764);
    put16(delta + BASE + 4, 32766);
    memcpy(delta + COST, "\xfa\xff\x03\x01\x0c", 5);
    memcpy(delta + COST + 5, payload + 22, sizeof payload - 22);
    fuzz_cf01(delta, sizeof delta, raw, sizeof raw, 500);
    /* The same costs as changes between classes. Row one starts at
       class 2, row two goes from 0 to 2. Account for the previous
       spelling's first cost (-5) only on the first entry of row two. */
    enum { PAIR_DATA = BASE + 2 * COST_PAIRS };
    static uint8_t pairs[PAIR_DATA + 3 + sizeof payload - 22];
    memcpy(pairs, delta, BASE);
    put32(pairs + 13, sizeof pairs - 17);
    pairs[56] = FMODE_COST_PAIRS;
    put32(pairs + REST, 2 * COST_PAIRS + 3);
    put16(pairs + BASE + 2 * clarus_cost_pair(0, 2, true), (uint16_t)-4);
    put16(pairs + BASE + 2 * clarus_cost_pair(3, 0, true), 3003);
    put16(pairs + BASE + 2 * clarus_cost_pair(1, 2, false), (uint16_t)-3000);
    pairs[PAIR_DATA] = 1;
    pairs[PAIR_DATA + 1] = 4;
    memcpy(pairs + PAIR_DATA + 3, payload + 22, sizeof payload - 22);
    fuzz_cf01(pairs, sizeof pairs, raw, sizeof raw, 500);
    put32(pairs + REST, 2 * COST_PAIRS - 1);
    CHECK_EQ(clarus_pk_unfilter(pairs, sizeof pairs, out, sizeof out), CLARUS_E_DATA);

    /* A one-character reading, an empty reading, then the same
       character via the retained prefix. The two accent strings are
       shared even when the row has more than one analysis. */
    enum { PAGE = COST + 5 + 2, TAIL = PAGE + 10 };
    /* Keep the two 4 KiB class baselines off the test stack. */
    static uint8_t compact[TAIL + sizeof payload - 22];
    uint8_t decoded[72] = { 0 }, buf[72];
    static const uint8_t analyses[] = {
        7, 2, 8, 251, 255, 0, 0, 34,
        13, 0, 0, 184, 11, 1, 0, 2, 8, 0, 0, 0, 0, 34
    };
    memcpy(decoded, raw, 36);
    decoded[16] = CLARUS_PK_COL_ANALYSES;
    put16(decoded + 18, 2);
    put32(decoded + 28, sizeof analyses);
    memcpy(decoded + 36, analyses, sizeof analyses);
    memcpy(decoded + 36 + sizeof analyses, payload + 28, 11);
    memcpy(compact, delta, 55);
    put32(compact + 9, 36 + sizeof analyses + 11);
    put32(compact + 13, sizeof compact - 17);
    memcpy(compact + 17, decoded, 32);
    compact[50] = 5 | SEMIPIPE_PACKED;
    compact[55] = FMODE_S16_LE;
    compact[56] = FMODE_COPY_PREV;
    compact[57] = FMODE_COST_DELTA;
    compact[58] = FMODE_UTF8_PAGE;
    compact[59] = FMODE_GROUPED_TAIL;
    memcpy(compact + 60, delta + 58, PAGE - 60);
    static const uint8_t kana[] = { 6, 0, 0, 0, 97, 0, 128, 34, 255, 129 };
    memcpy(compact + PAGE, kana, sizeof kana);
    memcpy(compact + TAIL, payload + 22, sizeof payload - 22);
    fuzz_cf01(compact, sizeof compact, decoded, sizeof decoded, 500);
    static const unsigned bad[] = { 9, 17 + 18, 17 + 28, 56, PAGE + 4, PAGE + 6, TAIL + 17 };
    for (unsigned i = 0; i < CLARUS_COUNT(bad); i++) {
        unsigned at = bad[i];
        compact[at] ^= 4;
        CHECK_EQ(clarus_pk_unfilter(compact, sizeof compact, buf, sizeof buf), CLARUS_E_DATA);
        compact[at] ^= 4;
    }

    delta[COST + 2] = 4;  /* exceeds 16 bits */
    CHECK_EQ(clarus_pk_unfilter(delta, sizeof delta, out, sizeof out), CLARUS_E_DATA);
    delta[COST + 2] = 3;
    delta[COST + 4] |= 128;  /* incomplete delta */
    CHECK_EQ(clarus_pk_unfilter(delta, sizeof delta, out, sizeof out), CLARUS_E_DATA);
    put32(delta + REST, 2 * SEMIPIPE_CLASSES - 1);
    CHECK_EQ(clarus_pk_unfilter(delta, sizeof delta, out, sizeof out), CLARUS_E_DATA);

    packed[START + 2] = 0;  /* three rows instead of two */
    CHECK_EQ(clarus_pk_unfilter(packed, sizeof packed, out, sizeof out), CLARUS_E_DATA);
    packed[START + 2] = 1;
    packed[START + 3] = 255;  /* short literal */
    CHECK_EQ(clarus_pk_unfilter(packed, sizeof packed, out, sizeof out), CLARUS_E_DATA);
    packed[START + 3] = 0;
    put16(packed + MAP, 4096);
    CHECK_EQ(clarus_pk_unfilter(packed, sizeof packed, out, sizeof out), CLARUS_E_DATA);
    put16(packed + MAP, 5);  /* no end of row */
    CHECK_EQ(clarus_pk_unfilter(packed, sizeof packed, out, sizeof out), CLARUS_E_DATA);
}

/* a, aa, aaa, b. The dictionary indices are packed in a, b, aa, aaa
   order. Include equal lengths, an extended span and both index widths. */
static void test_length_columns(void)
{
    static const uint8_t words[] = { 1, 'a', 2, 'a', 'a', 3, 'a', 'a', 'a', 1, 'b' };
    static const uint8_t payload[] = {
        6, 0, 0, 0, 1, 0, 0, 0, 1, 0,
        1, 0x12, 255, 2, 3, 1,
        1, 'a', 0, 0, 0, 0,
        1, 1, 'A', 'B', 1, 0, 0, 1,
        1, 1, 'C', 'D', 0, 1, 1, 0, 0, 0, 0, 0
    };
    uint8_t raw[128] = { 0 }, out[128], cf[84 + sizeof payload] = { 0 };
    put32(raw, 4);
    put32(raw + 4, 3);
    put32(raw + 8, CLARUS_PK_TABLE_V2);
    put32(raw + 12, 16);
    raw[16] = CLARUS_PK_COL_BLOCKED;
    raw[17] = 1;
    put32(raw + 20, 64);
    put32(raw + 24, 72);
    put32(raw + 28, sizeof words);
    put32(raw + 68, 5);
    memcpy(raw + 72, words, sizeof words);
    for (unsigned j = 0; j < 2; j++) {
        unsigned index = j ? 104 : 84, data = j ? 112 : 88;
        uint8_t *col = raw + 32 + 16 * j;
        col[0] = CLARUS_PK_COL_DICT;
        col[1] = j ? 16 : 8;
        put16(col + 2, 2);
        put32(col + 4, index);
        put32(col + 8, data);
        put32(col + 12, data + 12);
        put32(raw + data + 4, 1);
        put32(raw + data + 8, 2);
        memcpy(raw + data + 12, j ? "CD" : "AB", 2);
    }
    raw[84] = raw[86] = raw[106] = raw[110] = 1;
    memcpy(cf, CLARUS_PK_FILT_MAGIC, 4);
    put32(cf + 4, 1);
    cf[8] = CLARUS_PK_CODEC_TABLE_V2;
    put32(cf + 9, sizeof raw);
    put32(cf + 13, sizeof cf - 17);
    memcpy(cf + 17, raw, 64);
    cf[81] = TCOL_BLOCKED_SORTED;
    cf[82] = cf[83] = TCOL_DICT_LENGTH;
    memcpy(cf + 84, payload, sizeof payload);
    fuzz_cf01(cf, sizeof cf, raw, sizeof raw, 750);
    cf[17 + 33] = 4;
    CHECK_EQ(clarus_pk_unfilter(cf, sizeof cf, out, sizeof out), CLARUS_E_DATA);
    cf[17 + 33] = 8;
    cf[84 + 10] = 0;
    CHECK_EQ(clarus_pk_unfilter(cf, sizeof cf, out, sizeof out), CLARUS_E_DATA);

    /* Share the second index, with score ids 1,0,1,1 and tag ids
       0,1,0,1 in spelling order. For tag 1 the score of b comes
       before the score of aa in the length-grouped input. */
    enum { PAIR = 84 + 22 + 4, LEN = PAIR + 8 + 4 };
    raw[32] = raw[48] = CLARUS_PK_COL_PAIRED;
    raw[33] = 0;
    raw[49] = CLARUS_PK_SCORE_BITS;
    put32(raw + 36, 104);
    raw[84] = raw[86] = 0;
    memcpy(raw + 104, "\001\0\0\002\001\0\001\002", 8);
    memcpy(cf + 17, raw, 64);
    put32(cf + 13, LEN - 17);
    cf[82] = cf[83] = TCOL_PAIRED;
    memcpy(cf + 84, payload, PAIR - 84);
    memcpy(cf + PAIR, "\001\001\001\0\0\002\002\0\001\001CD", 12);
    fuzz_cf01(cf, LEN, raw, sizeof raw, 500);
    static const unsigned bad[] = { 17 + 33, 17 + 49, 17 + 52, 83, PAIR, PAIR + 4, PAIR + 5 };
    for (unsigned j = 0; j < CLARUS_COUNT(bad); j++) {
        cf[bad[j]] ^= 4;
        CHECK_EQ(clarus_pk_unfilter(cf, LEN, out, sizeof out), CLARUS_E_DATA);
        cf[bad[j]] ^= 4;
    }

    /* The same scores and tags, now with compressed spelling blocks
       and a single tag stream in spelling order. */
    static const uint8_t front[] = { 1, 0, 'a', 0x12, 0, 'a', 0x23, 0, 'a', 1, 0, 'b' };
    static const uint8_t stream[] = { 0, 128, 9, 80, 0 };
    uint8_t coded[PAIR + 8 + sizeof stream + 4];
    raw[16] = CLARUS_PK_COL_FRONT;
    raw[17] = 2;
    put32(raw + 24, 68);
    put32(raw + 28, sizeof front);
    memset(raw + 68, 0, 16);
    memcpy(raw + 68, front, sizeof front);
    memcpy(coded, cf, PAIR + 4);
    memcpy(coded + 17, raw, 64);
    put32(coded + 13, sizeof coded - 17);
    coded[82] = coded[83] = TCOL_TAGS;
    put32(coded + PAIR + 4, sizeof stream);
    memcpy(coded + PAIR + 8, stream, sizeof stream);
    memcpy(coded + PAIR + 8 + sizeof stream, cf + PAIR + 8, 4);
    fuzz_cf01(coded, sizeof coded, raw, sizeof raw, 500);
    static const unsigned invalid[] = { PAIR + 4, PAIR + 8, PAIR + 9, PAIR + 12, 17 + 24 };
    for (unsigned j = 0; j < CLARUS_COUNT(invalid); j++) {
        coded[invalid[j]] ^= 128;
        CHECK_EQ(clarus_pk_unfilter(coded, sizeof coded, out, sizeof out), CLARUS_E_DATA);
        coded[invalid[j]] ^= 128;
    }

    /* With the new coding these four rows use just the two short
       codes. The spelling blocks and score bytes stay unchanged. */
    static const uint8_t short_tags[] = { 131, 139, 155, 31, 117 };
    memcpy(coded + PAIR + 8, short_tags, sizeof short_tags);
    fuzz_cf01(coded, sizeof coded, raw, sizeof raw, 500);

    /* The ninth score bit can extend a tag code to seventeen bits. */
    static const uint8_t wide[] = { 1, 178, 162, 3, 7, 244, 36, 9, 230, 203, 250 };
    clarus_tag_keys keys = { front, sizeof front, 4, 2 };
    memset(out, 0, 8);
    CHECK_EQ(clarus_tags_decode(&keys, out, wide, sizeof wide), CLARUS_E_OK);
    CHECK(memcmp(out, "\0\377\0\003\0\301\0\142", 8) == 0);
    for (size_t n = 0; n < sizeof wide; n++)
        CHECK_EQ(clarus_tags_decode(&keys, out, wide, n), CLARUS_E_DATA);
    static const uint8_t mixed[] = { 150, 7, 205, 103, 230, 174, 102 };
    memset(out, 0x55, 8);
    CHECK_EQ(clarus_tags_decode(&keys, out, mixed, sizeof mixed), CLARUS_E_OK);
    CHECK(memcmp(out, "\125\0\125\002\125\004\125\377", 8) == 0);
    for (size_t n = 0; n < sizeof mixed; n++)
        CHECK_EQ(clarus_tags_decode(&keys, out, mixed, n), CLARUS_E_DATA);
    static const uint8_t refills[] = { 0, 0, 44, 124, 171, 80, 74, 189 };
    memset(out, 0x55, 8);
    CHECK_EQ(clarus_tags_decode(&keys, out, refills, sizeof refills), CLARUS_E_OK);
    CHECK(memcmp(out, "\125\0\125\002\125\004\125\377", 8) == 0);
    for (size_t n = 0; n < sizeof refills; n++)
        CHECK_EQ(clarus_tags_decode(&keys, out, refills, n), CLARUS_E_DATA);
    keys.shift = 7;
    CHECK_EQ(clarus_tags_decode(&keys, out, mixed, sizeof mixed), CLARUS_E_DATA);
    keys.shift = 2;
    keys.size--;
    CHECK_EQ(clarus_tags_decode(&keys, out, wide, sizeof wide), CLARUS_E_DATA);
    CHECK_EQ(clarus_tags_decode(&keys, out, mixed, sizeof mixed), CLARUS_E_DATA);
}

static void test_alternates(void)
{
    /* Two rows with primary pronunciations b2 and a1. Only the first
       row has an additional reading. Its list expands to b2,c3. */
    uint8_t raw[80] = { 0 }, out[80], cf[81] = { 0 };
    put32(raw, 2);
    put32(raw + 4, 2);
    put32(raw + 8, CLARUS_PK_TABLE_V2);
    put32(raw + 12, 16);
    raw[16] = CLARUS_PK_COL_DICT;
    raw[17] = 16;
    put16(raw + 18, 2);
    put32(raw + 20, 48);
    put32(raw + 24, 52);
    put32(raw + 28, 64);
    raw[32] = CLARUS_PK_COL_BLOCKED;
    raw[33] = 1;
    put32(raw + 36, 68);
    put32(raw + 40, 72);
    put32(raw + 44, 8);
    put16(raw + 48, 1);
    put32(raw + 56, 2);
    put32(raw + 60, 4);
    memcpy(raw + 64, "a1b2", 4);
    memcpy(raw + 72, "\005b2,c3\001-", 8);
    memcpy(cf, CLARUS_PK_FILT_MAGIC, 4);
    put32(cf + 4, 1);
    cf[8] = CLARUS_PK_CODEC_TABLE_V2;
    put32(cf + 9, sizeof raw);
    put32(cf + 13, sizeof cf - 17);
    memcpy(cf + 17, raw, 48);
    cf[65] = TCOL_DICT_COMPACT;
    cf[66] = TCOL_ALTERNATES;
    memcpy(cf + 67, "\002\002a1b2\001\0\0\0c3\0\0", 14);
    fuzz_cf01(cf, sizeof cf, raw, sizeof raw, 500);
    /* Bad primary width, overlapping index, short output, invalid
       primary id, missing separator and missing final terminator. */
    static const unsigned bad[] = { 34, 53, 61, 73, 79, 80 };
    for (unsigned j = 0; j < CLARUS_COUNT(bad); j++) {
        cf[bad[j]] ^= 4;
        CHECK_EQ(clarus_pk_unfilter(cf, sizeof cf, out, sizeof out), CLARUS_E_DATA);
        cf[bad[j]] ^= 4;
    }
}

static void test_hex_keys(void)
{
    uint8_t raw[56] = { 0 }, out[56], cf[62] = { 0 };
    put32(raw, 4);
    put32(raw + 4, 1);
    put32(raw + 8, CLARUS_PK_TABLE_V2);
    put32(raw + 12, 16);
    raw[16] = CLARUS_PK_COL_HEX;
    raw[17] = 5;
    put16(raw + 18, 3);
    put32(raw + 20, 32);
    put32(raw + 24, 38);
    put16(raw + 34, 3);
    put16(raw + 36, 3);
    put32(raw + 38, 0x80000005u);
    put32(raw + 46, 1u << 10);
    memcpy(cf, CLARUS_PK_FILT_MAGIC, 4);
    put32(cf + 4, 1);
    cf[8] = CLARUS_PK_CODEC_TABLE_V2;
    put32(cf + 9, 50);
    put32(cf + 13, sizeof cf - 17);
    memcpy(cf + 17, raw, 32);
    cf[49] = TCOL_HEX_KEYS;
    memcpy(cf + 50, raw + 38, 12);
    fuzz_cf01(cf, sizeof cf, raw, sizeof raw, 500);
    static const unsigned bad[] = { 17, 33, 34, 35, 37, 41, 50, 61 };
    for (unsigned j = 0; j < CLARUS_COUNT(bad); j++) {
        cf[bad[j]] ^= 128;
        CHECK_EQ(clarus_pk_unfilter(cf, sizeof cf, out, sizeof out), CLARUS_E_DATA);
        cf[bad[j]] ^= 128;
    }
}

/* Four sorted words. Exercise a shared prefix, an extension, a new block,
   a two-byte character and a three-byte delta in scalar space. */
static void test_sorted(void)
{
    static const uint8_t words[] =
        "\004a\xe4\xb8\x80" "\004a\xe4\xb8\x81" "\006a\xe4\xb8\x81\xc3\xa1" "\003\xe4\xb8\x80";
    static const uint8_t payload[] = {
        6, 0, 0, 0, 4, 0, 0, 0, 3, 0,    /* spans, gaps, letters */
        2, 0x12, 255, 2, 3, 1,            /* include extended lengths */
        1, 0x9f, 0x9b, 1,                 /* +1 and U+4E00 minus 'a' */
        'a', 0, 0, 0x4e, 0xe1, 0,         /* alphabet */
        0, 1, 2
    };
    uint8_t raw[64] = { 0 }, out[64], cf[50 + sizeof payload] = { 0 };

    put32(raw, 4);
    put32(raw + 4, 1);
    put32(raw + 8, CLARUS_PK_TABLE_V2);
    put32(raw + 12, 16);
    raw[16] = CLARUS_PK_COL_BLOCKED;
    raw[17] = 1;
    put32(raw + 20, 32);
    put32(raw + 24, 40);
    put32(raw + 28, sizeof words - 1);
    put32(raw + 36, 10);
    memcpy(raw + 40, words, sizeof words - 1);
    memcpy(cf, CLARUS_PK_FILT_MAGIC, 4);
    put32(cf + 4, 1);
    cf[8] = CLARUS_PK_CODEC_TABLE_V2;
    put32(cf + 9, 40 + sizeof words - 1);
    put32(cf + 13, sizeof cf - 17);
    memcpy(cf + 17, raw, 32);
    cf[49] = TCOL_BLOCKED_SORTED;
    memcpy(cf + 50, payload, sizeof payload);
    fuzz_cf01(cf, sizeof cf, raw, sizeof raw, 500);

    /* Malformed lengths, prefix past the last word, oversized word,
       non-increasing gap, overflow, surrogate and missing letter. */
    static const uint8_t invalid[][2] = {
        { 0, 255 }, { 4, 255 }, { 11, 0x34 }, { 14, SORTED_MAX + 1 },
        { 16, 0 }, { 19, 4 }, { 23, 0xd8 }, { 28, 3 }
    };
    for (unsigned i = 0; i < sizeof invalid / sizeof invalid[0]; i++) {
        unsigned offset = invalid[i][0];

        cf[50 + offset] = invalid[i][1];
        CHECK_EQ(clarus_pk_unfilter(cf, sizeof cf, out, sizeof out), CLARUS_E_DATA);
        cf[50 + offset] = payload[offset];
    }

    /* The third spelling starts a block, so repeat its first two
       letters even though they are implicit in the filtered input. */
    static const uint8_t front[] = {
        2, 0, 'a', 0x4e, 0,
        0x12, 0x4e, 1,
        3, 0, 'a', 0x4e, 1, 0, 0xe1,
        1, 0x4e, 0
    };
    raw[16] = cf[17 + 16] = CLARUS_PK_COL_FRONT;
    put32(cf + 9, 40 + sizeof front);
    put32(cf + 17 + 28, sizeof front);
    put32(raw + 28, sizeof front);
    put32(raw + 36, 8);
    memset(raw + 40, 0, sizeof raw - 40);
    memcpy(raw + 40, front, sizeof front);
    fuzz_cf01(cf, sizeof cf, raw, sizeof raw, 500);
    put32(cf + 17 + 28, sizeof front - 1);
    CHECK_EQ(clarus_pk_unfilter(cf, sizeof cf, out, sizeof out), CLARUS_E_DATA);
}

static void test_ranked(void)
{
    /* The three alphabets contain 1..512, 513..2048, 2049..4096.
       The first code in each band picks the first *eligible* letter.
       Finally use a literal difference and an initial change. */
    static const uint8_t words[] =
        "\002aA" "\002aB" "\003a\xc8\x81" "\004a\xe0\xa0\x81" "\004a\xe0\xa0\x82" "\001b";
    static const uint8_t spans[] = { 2, 0x12, 0x12, 0x12, 0x12, 1 };
    static const uint8_t codes[] = { 0, 0x80, 4, 0x80, 16, 0x80, 32, 0 };
    enum { BODY = 4098 + 7, GAPS = 4 + BODY + 1, LEN = 50 + 10 + 6 + GAPS + 6 };
    enum { SIZES = 4 * GAP_GROUPS };
    uint8_t raw[72] = { 0 }, out[72], *cf = calloc(LEN + SIZES, 1);
    CHECK(cf != NULL);
    put32(raw, 6);
    put32(raw + 4, 1);
    put32(raw + 8, CLARUS_PK_TABLE_V2);
    put32(raw + 12, 16);
    raw[16] = CLARUS_PK_COL_BLOCKED;
    raw[17] = 1;
    put32(raw + 20, 32);
    put32(raw + 24, 44);
    put32(raw + 28, sizeof words - 1);
    put32(raw + 36, 6);
    put32(raw + 40, 15);
    memcpy(raw + 44, words, sizeof words - 1);

    memcpy(cf, CLARUS_PK_FILT_MAGIC, 4);
    put32(cf + 4, 1);
    cf[8] = CLARUS_PK_CODEC_TABLE_V2;
    put32(cf + 9, 44 + sizeof words - 1);
    put32(cf + 13, LEN - 17);
    memcpy(cf + 17, raw, 32);
    cf[49] = TCOL_BLOCKED_RANKED;
    put32(cf + 50, 6);
    put32(cf + 54, GAPS);
    put16(cf + 58, 2);
    memcpy(cf + 60, spans, sizeof spans);
    put32(cf + 66, BODY);
    uint8_t *letters = cf + 70;
    memset(letters, 1, 4098);
    letters[512] = 0x81;
    letters[513] = 4;
    letters[2049] = 0x81;
    letters[2050] = 16;
    memcpy(letters + 4098, codes, sizeof codes);
    memcpy(cf + LEN - 6, "a\0A\0\0\1", 6);
    fuzz_cf01(cf, LEN, raw, sizeof raw, 500);
    /* A band overflow, zero delta, gap count mismatch, extra initial
       change, and truncated band boundary must all fail. */
    const unsigned offsets[] = { 70 + 4098 + 6, 70 + 2048, 66, 54, 70 + 512 };
    const uint8_t bad[] = { 4, 0, 0, 255, 0 };
    for (unsigned i = 0; i < sizeof bad; i++) {
        uint8_t saved = cf[offsets[i]];
        cf[offsets[i]] = bad[i];
        CHECK_EQ(clarus_pk_unfilter(cf, LEN, out, sizeof out), CLARUS_E_DATA);
        cf[offsets[i]] = saved;
    }

    /* Five continuations of a, so the four gaps go in group 3.
       Keep the change to b outside the groups. */
    uint8_t *sizes = letters + 4098;
    memmove(sizes + SIZES, sizes, sizeof codes + 6);
    memset(sizes, 0, SIZES);
    cf[49] = TCOL_BLOCKED_GROUPED;
    put32(cf + 13, LEN + SIZES - 17);
    put32(cf + 54, GAPS + SIZES);
    put32(cf + 66, BODY + SIZES);
    put32(sizes + 12, 7);
    fuzz_cf01(cf, LEN + SIZES, raw, sizeof raw, 500);
    /* An undersized group, an overrun and a correct total with a
       gap assigned to the wrong group must each be rejected. */
    put32(sizes + 12, 6);
    CHECK_EQ(clarus_pk_unfilter(cf, LEN + SIZES, out, sizeof out), CLARUS_E_DATA);
    put32(sizes + 12, 8);
    CHECK_EQ(clarus_pk_unfilter(cf, LEN + SIZES, out, sizeof out), CLARUS_E_DATA);
    put32(sizes + 12, 6);
    put32(sizes + 16, 1);
    CHECK_EQ(clarus_pk_unfilter(cf, LEN + SIZES, out, sizeof out), CLARUS_E_DATA);
    free(cf);
}

static void test_shared_words(void)
{
    /* cat, cats, dog, dog's. The second list deletes cats and
       changes the drop count for dog, keeping the final suffix. */
    static const uint8_t words[] = { 160, 'c','a','t', 128,'s', 132,'d','o','g', 128,'\'','s' };
    static const uint8_t other[] = { 160, 'c','a','t', 131,'d','o','g', 128,'\'','s' };
    static const uint8_t coded[] = { 86, 121, 194, 229, 153, 127, 247, 119, 81, 17, 241 };
    uint8_t out[sizeof words];
    for (size_t i = 0; i < sizeof coded; i++)
        CHECK_EQ(clarus_words_decode(out, sizeof out, coded, i, NULL, 0), CLARUS_E_DATA);
    CHECK_EQ(clarus_words_decode(out, sizeof out, coded, sizeof coded, NULL, 0), CLARUS_E_OK);
    CHECK(memcmp(out, words, sizeof out) == 0);

    static const uint8_t ranked[] = { 132, 213, 41, 153, 216, 139, 154, 231, 246, 14, 2 };
    for (size_t i = 0; i < sizeof ranked; i++)
        CHECK_EQ(clarus_words_decode(out, sizeof out, ranked, i, NULL, 0), CLARUS_E_DATA);
    CHECK_EQ(clarus_words_decode(out, sizeof out, ranked, sizeof ranked, NULL, 0), CLARUS_E_OK);
    CHECK(memcmp(out, words, sizeof out) == 0);
    CHECK_EQ(clarus_words_decode(out, sizeof out - 1, ranked, sizeof ranked, NULL, 0), CLARUS_E_DATA);
    CHECK_EQ(clarus_words_decode(out, sizeof out, (const uint8_t[]){ 128, 0, 0, 0 }, 4, NULL, 0),
             CLARUS_E_DATA);

    static const uint8_t refills[] = { 0, 0, 9, 132, 60, 199, 126, 56, 179, 36, 241, 57, 0, 0 };
    for (size_t n = 0; n <= sizeof refills; n++) {
        int rc = clarus_words_decode(out, sizeof out, refills, n, NULL, 0);
        CHECK_EQ(rc, n == sizeof refills - 2 ? CLARUS_E_OK : CLARUS_E_DATA);
        if (rc == CLARUS_E_OK)
            CHECK(memcmp(out, words, sizeof out) == 0);
    }
    /* With word refills the top bit is part of the state. */
    static const uint8_t high[] = { 0, 0, 138, 75, 11, 166 };
    CHECK_EQ(clarus_words_decode(out, 3, high, sizeof high, NULL, 0), CLARUS_E_OK);
    CHECK(memcmp(out, (uint8_t[]){ 192, 'd', 'g' }, 3) == 0);
    CHECK_EQ(clarus_words_decode(out, 3, (uint8_t[]){ 0, 0, 0, 0, 255, 255 }, 6, NULL, 0),
             CLARUS_E_DATA);

    /* A 31-letter suffix containing every rank, a full drop, all
       four variant codes and a final change to the letter z. */
    static const uint8_t longest[] = {
        128, '\'', 'a','b','c','d','e','f','g','h','i','j','k','l','m','n','o','p',
        'q','r','s','t','u','v','w','x','y','z','\'','y','z','a', 255,'a', 192,'b', 161,'z'
    };
    static const uint8_t full[] = {
        136, 83, 72, 164, 71, 210, 154, 144, 117, 9, 249, 140, 86, 53, 194,
        78, 54, 198, 173, 10, 212, 245, 148, 45, 40, 240, 83, 201, 183, 178
    };
    uint8_t restored[sizeof longest];
    CHECK_EQ(clarus_words_decode(restored, sizeof restored, full, sizeof full, NULL, 0), CLARUS_E_OK);
    CHECK(memcmp(restored, longest, sizeof longest) == 0);

    /* Insert one more word at the end of the second list. */
    enum { A = 12, B = A + sizeof words, END = B + sizeof other + 2 };
    uint8_t cf[END + 9 + WORD_TRAILER] = { 0 }, tmp[sizeof cf];
    memcpy(cf, CLARUS_PK_WORD_MAGIC, 4);
    memcpy(cf + B, coded, sizeof coded);
    memcpy(cf + END, (uint8_t[]){ 4, 3, 1, 131, 6, 0, 2, 133, 'x' }, 9);
    uint8_t *t = cf + END + 9;
    put32(t, END);
    put32(t + 4, A);
    put32(t + 8, sizeof words);
    put32(t + 12, B);
    put32(t + 16, sizeof other + 2);
    put32(t + 20, sizeof coded);
    size_t size = sizeof cf;
    memcpy(tmp, cf, size);
    CHECK_EQ(clarus_pk_restore_words(tmp, &size), CLARUS_E_OK);
    CHECK_EQ(size, END);
    /* A large destination can lend space before the first write.
       An unaligned, short or out-of-range entry must be left alone. */
    enum { ROOM = 512 * 1024 };
    uint8_t *pool = malloc(ROOM + 16);
    CHECK(pool != NULL);
    clarus_pk_dirent entry = { .offset = 8, .size = ROOM };
    clarus_pack wanted = { .dir = &entry, .nsection = 1 };
    for (unsigned i = 0; i < 4; i++) {
        memset(pool, 0xCC, ROOM + 16);
        memcpy(tmp, cf, sizeof tmp);
        size = sizeof tmp;
        entry.offset = i == 1 ? 7 : i == 2 ? 24 : 8;
        entry.size = i == 3 ? 16 : ROOM;
        CHECK_EQ(clarus_pk_restore_words_in(tmp, &size, pool, ROOM + 16, &wanted), CLARUS_E_OK);
        CHECK(memcmp(tmp + A, words, sizeof words) == 0);
        CHECK(memcmp(tmp + B, other, sizeof other) == 0);
        CHECK_EQ(pool[7], 0xCC);
        CHECK_EQ(pool[ROOM + 8], 0xCC);
        CHECK_EQ(pool[8] == 0xCC, i != 0);
    }
    free(pool);
    CHECK(memcmp(tmp, CLARUS_PK_FILT_MAGIC, 4) == 0);
    CHECK(memcmp(tmp + A, words, sizeof words) == 0);
    CHECK(memcmp(tmp + B, other, sizeof other) == 0);
    CHECK_EQ(tmp[END - 2], 133);
    CHECK_EQ(tmp[END - 1], 'x');
    CHECK_EQ(clarus_pk_restore_words(tmp, &size), CLARUS_E_OK);
    CHECK_EQ(size, END);
    for (size_t i = 4; i < sizeof cf; i++) {
        size = i;
        memcpy(tmp, cf, size);
        CHECK_EQ(clarus_pk_restore_words(tmp, &size), CLARUS_E_DATA);
    }
    /* Overlapping columns, out-of-bounds lengths and bad edit counts. */
    memcpy(tmp, cf, sizeof tmp);
    size = sizeof tmp;
    put32(tmp + END + 9 + 12, B - 1);
    CHECK_EQ(clarus_pk_restore_words(tmp, &size), CLARUS_E_DATA);
    const unsigned off[] = { 0, 1, 2, 4, 5, 6, 9, 13, 17, 21, 25, 29 };
    for (unsigned i = 0; i < sizeof off / sizeof off[0]; i++) {
        size = sizeof cf;
        memcpy(tmp, cf, size);
        tmp[END + off[i]] = 127;
        CHECK_EQ(clarus_pk_restore_words(tmp, &size), CLARUS_E_DATA);
    }
}

static void test_suffix(void)
{
    /* Each word changes its initial letter. The a in the last word
       has recently ended in a and before that in b. Pick the older b.
       The internal a's keep a separate history. */
    static const char words[] = "\005abaab" "\005baaaa" "\003cab";
    static const uint8_t codes[] = { 1, 16, 17, 16, 0, 0, 16, 17, 16, 16, 0 };
    enum { BODY = 4098 + 4 * GAP_GROUPS, GAPS = 4 + BODY + 2,
           LEN = 50 + 10 + 3 + GAPS + 4 + 16 + sizeof codes };
    uint8_t raw[56] = { 0 }, out[sizeof raw], *cf = calloc(LEN, 1);
    CHECK(cf != NULL);
    put32(raw, 3);
    put32(raw + 4, 1);
    put32(raw + 8, CLARUS_PK_TABLE_V2);
    put32(raw + 12, 16);
    raw[16] = CLARUS_PK_COL_BLOCKED;
    raw[17] = 2;
    put32(raw + 20, 32);
    put32(raw + 24, 36);
    put32(raw + 28, sizeof words - 1);
    memcpy(raw + 36, words, sizeof words - 1);

    memcpy(cf, CLARUS_PK_FILT_MAGIC, 4);
    put32(cf + 4, 1);
    cf[8] = CLARUS_PK_CODEC_TABLE_V2;
    put32(cf + 9, 36 + sizeof words - 1);
    put32(cf + 13, LEN - 17);
    memcpy(cf + 17, raw, 32);
    cf[49] = TCOL_BLOCKED_SUFFIX;
    put32(cf + 50, 3);
    put32(cf + 54, GAPS);
    put16(cf + 58, 2);
    cf[60] = cf[61] = 5;
    cf[62] = 3;
    put32(cf + 63, BODY);
    uint8_t *letters = cf + 67;
    memset(letters, 1, 4098);
    letters[512] = 0x81;
    letters[513] = 4;
    letters[2049] = 0x81;
    letters[2050] = 16;
    uint8_t *sizes = cf + 63 + GAPS + 4;
    memcpy(sizes - 4, "a\0b\0", 4);
    put32(sizes, 1);
    put32(sizes + 4, 6);
    put32(sizes + 8, 2);
    put32(sizes + 12, 2);
    memcpy(sizes + 16, codes, sizeof codes);
    fuzz_cf01(cf, LEN, raw, sizeof raw, 300);
    /* Empty history slot, out-of-alphabet literal and bad group lengths. */
    sizes[16] = 2;
    CHECK_EQ(clarus_pk_unfilter(cf, LEN, out, sizeof out), CLARUS_E_DATA);
    sizes[16] = 18;
    CHECK_EQ(clarus_pk_unfilter(cf, LEN, out, sizeof out), CLARUS_E_DATA);
    sizes[16] = 1;
    put32(sizes + 12, 3);
    CHECK_EQ(clarus_pk_unfilter(cf, LEN, out, sizeof out), CLARUS_E_DATA);
    put32(sizes + 12, 1);
    CHECK_EQ(clarus_pk_unfilter(cf, LEN, out, sizeof out), CLARUS_E_DATA);
    free(cf);
}

/* Three rows of CODE64 costs. The last row refers to row zero, the last
   column to column one. Include negative residuals and wrap in both directions. */
static void test_matrix(void)
{
    uint8_t raw[80] = { 0 }, cf[17 + 32 + 1 + 10 + 6 + 18 + 3] = { 0 }, out[80];
    uint8_t *m = cf + 17 + 32 + 1;

    put32(raw, 3);
    put32(raw + 4, 1);
    put32(raw + 8, CLARUS_PK_TABLE_V2);
    put32(raw + 12, 16);
    raw[16] = CLARUS_PK_COL_DICT;
    raw[17] = 8;
    put16(raw + 18, 3);
    put32(raw + 20, 32);
    put32(raw + 24, 35);
    put32(raw + 28, 51);
    raw[33] = 1;
    raw[34] = 2;
    for (unsigned i = 0; i <= 3; i++)
        put32(raw + 35 + 4 * i, 9 * i);
    memcpy(raw + 51, "001002F//" "003005000" "F//000800", 27);

    memcpy(cf, CLARUS_PK_FILT_MAGIC, 4);
    put32(cf + 4, 1);
    cf[8] = CLARUS_PK_CODEC_TABLE_V2;
    put32(cf + 9, 78);
    put32(cf + 13, sizeof cf - 17);
    memcpy(cf + 17, raw, 32);
    cf[49] = TCOL_DICT_MATRIX;
    put16(m, 3);
    put16(m + 8, 1);
    /* Rows and columns both use classes 1, 0, 1. */
    static const uint8_t classes[] = { 1, 0, 1, 1, 0, 1 };
    static const uint8_t lo[] = { 2, 4, 3, 2, 0, 2, 5, 3, 249 };
    memcpy(m + 10, classes, sizeof classes);
    memcpy(m + 16, lo, sizeof lo);
    m[33] = 255;
    memcpy(m + 34, raw + 32, 3);
    fuzz_cf01(cf, sizeof cf, raw, sizeof raw, 400);

    m[10] = MATRIX_CLASSES;
    CHECK_EQ(clarus_pk_unfilter(cf, sizeof cf, out, sizeof out), CLARUS_E_DATA);
    m[10] = 1;
    put16(m + 4, 2);  /* self-reference */
    CHECK_EQ(clarus_pk_unfilter(cf, sizeof cf, out, sizeof out), CLARUS_E_DATA);
    put16(m + 4, 0);
    put16(m + 6, 2);  /* forward reference */
    CHECK_EQ(clarus_pk_unfilter(cf, sizeof cf, out, sizeof out), CLARUS_E_DATA);

    /* The same differences feed the lattice directly in embedded packs. */
    put16(m + 6, 0);
    put32(cf + 9, 69);
    cf[17 + 16] = raw[16] = CLARUS_PK_COL_COSTS;
    for (unsigned i = 0; i <= 3; i++)
        put32(raw + 35 + 4 * i, 6 * i);
    static const uint16_t costs[] = { 1, 2, 65535, 3, 5, 0, 65535, 0, 32768 };
    for (unsigned i = 0; i < 9; i++)
        put16(raw + 51 + 2 * i, costs[i]);
    memset(raw + 69, 0, 3);
    fuzz_cf01(cf, sizeof cf, raw, 72, 400);
    put32(cf + 9, 68);
    CHECK_EQ(clarus_pk_unfilter(cf, sizeof cf, out, 72), CLARUS_E_DATA);

    /* Each axis now visits 0, 2, 1. The source order of the costs
       must survive a reference to a later row and a later column. */
    put32(cf + 9, 69);
    put16(m + 2, 2);
    put16(m + 6, 2);
    put16(m + 8, 0);
    static const uint8_t paired[] = {
        245, 8, 248, 6, 250, 2, 3, 3, 249,
        255, 0, 255, 0, 255, 0, 0, 0, 255
    };
    memcpy(m + 16, paired, sizeof paired);
    fuzz_cf01(cf, sizeof cf, raw, 72, 400);
    for (unsigned axis = 0; axis < 2; axis++) {
        uint8_t *parent = m + 4 + 4 * axis;
        for (unsigned bad = 1; bad <= 3; bad++) {
            put16(parent, bad);  /* cycle, self-reference, outside the axis */
            CHECK_EQ(clarus_pk_unfilter(cf, sizeof cf, out, 72), CLARUS_E_DATA);
        }
        put16(parent, 0);
    }
}

static void test_lex_v2(void)
{
    /* 2 words ("cat" -> ["k ae t" tag=0, "k ae t2" tag=5]; "cats" -> ["k ae t s" tag=0]) */
    uint8_t lex[128], raw_pool[128], enc[128], cf[200];
    size_t at = 36, ep = 0, cflen = 0, padded;

    memset(lex, 0, sizeof lex);
    memcpy(lex, "CLLX", 4);
    put32(lex + 4, 2);
    put32(lex + 12, 2);
    put32(lex + 16, 3);
    put32(lex + 20, 4);
    put32(lex + 24, 1);
    put32(lex + 32, (uint32_t)at);
    /* word 0: "cat" (len=3), 2 entries */
    lex[at++] = 3; memcpy(lex + at, "cat", 3); at += 3;
    lex[at++] = 0x80u | 5u; memcpy(lex + at, "k ae t", 6); at += 6;
    lex[at++] = 0x40u | 6u; put16(lex + at, 5); at += 2; memcpy(lex + at, "k ae t2", 7); at += 7;
    /* word 1: "cats" (pfx=3, sfx=1 -> 0x31), 1 entry */
    lex[at++] = 0x31; lex[at++] = 's';
    lex[at++] = 7u; memcpy(lex + at, "k ae t s", 8); at += 8;
    put32(lex + 8, (uint32_t)at);

    /* Encode as LEX_V2:
       wfc: (0,3,"cat"), (3,1,"s") = 8 bytes
       nvar: [2, 1]
       tags: [0, 5, 0] = 3 bytes
       pfc: (0,6,"k ae t"), (6,1,"2"), (6,2," s") = 15 bytes */
    memcpy(enc + ep, lex, 32); ep += 32;
    put32(enc + ep, 8);  ep += 4;
    put32(enc + ep, 3);  ep += 4;
    put32(enc + ep, 15); ep += 4;
    enc[ep++] = 0; enc[ep++] = 3; memcpy(enc + ep, "cat", 3); ep += 3;
    enc[ep++] = 3; enc[ep++] = 1; enc[ep++] = 's';
    enc[ep++] = 2; enc[ep++] = 1;
    enc[ep++] = 0; enc[ep++] = 5; enc[ep++] = 0;
    enc[ep++] = 0; enc[ep++] = 6; memcpy(enc + ep, "k ae t", 6); ep += 6;
    enc[ep++] = 6; enc[ep++] = 1; enc[ep++] = '2';
    enc[ep++] = 6; enc[ep++] = 2; enc[ep++] = ' '; enc[ep++] = 's';

    padded = (at + 7u) & ~(size_t)7u;
    memset(raw_pool, 0, padded);
    memcpy(raw_pool, lex, at);

    memcpy(cf + cflen, CLARUS_PK_FILT_MAGIC, 4); cflen += 4;
    put32(cf + cflen, 1); cflen += 4;
    cf[cflen++] = CLARUS_PK_CODEC_LEX_V2;
    put32(cf + cflen, (uint32_t)at); cflen += 4;
    put32(cf + cflen, (uint32_t)ep); cflen += 4;
    memcpy(cf + cflen, enc, ep);     cflen += ep;

    fuzz_cf01(cf, cflen, raw_pool, padded, 400);

    /* A neighbouring lexicon changes only the first pronunciation. The
       following two must copy the original lowercase k from the base. */
    uint8_t both[256], pair[256], decoded[256];
    const uint8_t script[] = { 1, 1, 1, 'k', 'K', LEX_RULE, LEX_COPY, LEX_COPY };
    size_t second = 26 + ep, ops = second + ep - 15, len = ops + sizeof script;

    memcpy(both, raw_pool, padded);
    memcpy(both + padded, raw_pool, padded);
    both[padded + 41] = 'K';
    memcpy(pair, cf, 17);
    put32(pair + 4, 2);
    pair[17] = CLARUS_PK_CODEC_LEX_RULES;
    put32(pair + 18, (uint32_t)at);
    put32(pair + 22, (uint32_t)(len - second));
    memcpy(pair + 26, enc, ep);
    memcpy(pair + second, enc, ep - 15);
    put32(pair + second + 40, sizeof script);
    memcpy(pair + ops, script, sizeof script);
    fuzz_cf01(pair, len, both, 2 * padded, 400);

    pair[ops + 5] = LEX_RULE + 1;
    CHECK_EQ(clarus_pk_unfilter(pair, len, decoded, 2 * padded), CLARUS_E_DATA);
    pair[ops + 5] = LEX_RULE;
    pair[ops + 3] = 'z';  /* no match */
    CHECK_EQ(clarus_pk_unfilter(pair, len, decoded, 2 * padded), CLARUS_E_DATA);
    pair[ops + 1] = 0;    /* empty search string */
    CHECK_EQ(clarus_pk_unfilter(pair, len, decoded, 2 * padded), CLARUS_E_DATA);
    pair[8] = CLARUS_PK_CODEC_LEX_RULES; /* no preceding lexicon */
    CHECK_EQ(clarus_pk_unfilter(pair, len, decoded, 2 * padded), CLARUS_E_DATA);

    /* Three changes on one reading, including the last of two spaces,
       then a literal retaining all six edited bytes. The third reading
       must still see the unedited base. */
    const uint8_t extended[] = {
        LEX_NONRHOTIC | 3, 1, 1, 'k', 'K', 1, 1, ' ', '-', 1, 1, 't', 'T',
        5, 0, 0, 0, LEX_RULE | LEX_MORE, (LEX_RULE + 1 + LEX_LAST) | LEX_MORE,
        LEX_RULE + 2, LEX_LITERAL, LEX_COPY, 6, 1, '2'
    };
    pair[8] = CLARUS_PK_CODEC_LEX_V2;
    len = ops + sizeof extended;
    put32(pair + 22, (uint32_t)(len - second));
    put32(pair + second + 40, sizeof extended);
    memcpy(pair + ops, extended, sizeof extended);
    memcpy(both + padded + 41, "K ae-T", 6);
    memcpy(both + padded + 50, "K ae-T2", 7);
    fuzz_cf01(pair, len, both, 2 * padded, 600);
    pair[ops + 19] |= LEX_MORE; /* fourth edit */
    CHECK_EQ(clarus_pk_unfilter(pair, len, decoded, 2 * padded), CLARUS_E_DATA);
    pair[ops + 19] = LEX_COPY;  /* only edits may follow a continuation */
    CHECK_EQ(clarus_pk_unfilter(pair, len, decoded, 2 * padded), CLARUS_E_DATA);
    pair[ops + 19] = LEX_RULE + 2;
    pair[ops + 13] = 2;  /* truncated operation column */
    CHECK_EQ(clarus_pk_unfilter(pair, len, decoded, 2 * padded), CLARUS_E_DATA);
    put32(pair + ops + 13, UINT32_MAX);
    CHECK_EQ(clarus_pk_unfilter(pair, len, decoded, 2 * padded), CLARUS_E_DATA);

    /* Store "cats" as "ca" plus "ts". The output must still share
       the full "cat" prefix with its predecessor. */
    uint8_t *words = cf + 17 + 44;
    memmove(words + 9, words + 8, ep - 44 - 8);
    memcpy(words + 5, (uint8_t[]){ 2, 2, 't', 's' }, 4);
    put32(cf + 17 + 32, 9);
    put32(cf + 13, (uint32_t)ep + 1);
    CHECK_EQ(clarus_pk_unfilter(cf, cflen + 1, decoded, padded), CLARUS_E_OK);
    CHECK(memcmp(decoded, raw_pool, padded) == 0);
}

static void test_nonrhotic(void)
{
    static const struct { const char *from, *to; } cases[] = {
        { ".1kart", ".1kat" }, { ".1hIr", ".1hIx" }, { ".1wRk", ".1wRk" },
        { ".1rEd", ".1rEd" }, { ".1rE.0kRd", ".1rE.0kxd" },
        { ".0dR.1e", ".0dx.1re" }, { ".0dR.1re", ".0dx.1re" },
        { ".0dR.0R.1e", ".0dx.0rx.1re" }
    };
    uint8_t out[LEX_PRON_LIMIT];
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) {
        const uint8_t *p = (const uint8_t *)cases[i].from;
        unsigned n = clarus_nonrhotic(p, (unsigned)strlen(cases[i].from), out);
        CHECK_EQ(n, strlen(cases[i].to));
        CHECK(!memcmp(out, cases[i].to, n));
    }
    uint8_t full[LEX_PRON_LIMIT];
    memset(full, 't', sizeof full);
    memcpy(full, ".0R.1e", 6);
    CHECK_EQ(clarus_nonrhotic(full, sizeof full, out), 0);
}

/* The prefix of the second reading is two phones but four bytes.
   The last spelling deletes a letter. Its reading uses a long header. */
static void test_lex_short(void)
{
    const uint8_t entries[] = {
        3, 'c','a','t', 0x84, '.','1','k','a','t', 6, '.','1','k','a','.','0','t',
        0x21, 'r', 6, '.','1','k','a','.','2','r'
    };
    const uint8_t words[] = { 0xa0, 'c','a','t', 0x81, 'r' };
    const uint8_t phones[] = {
        3, 128 + 'k' - 64, 'a' - 64, 't' - 64,
        0x21, 64 + 't' - 64, 255, 2, 1, 192 + 'r' - 64
    };
    const uint8_t script[] = { 1, 1, 1, 'k', 'K', LEX_RULE, LEX_COPY, LEX_COPY };
    enum { RAW = 64, HEAD = 44 + sizeof words, BASE = HEAD + sizeof phones, NEXT = HEAD + sizeof script };
    uint8_t raw[2 * RAW] = { 0 }, pair[26 + BASE + NEXT] = { 0 }, out[sizeof raw];
    memcpy(raw, "CLLX", 4);
    put32(raw + 4, 2);
    put32(raw + 8, RAW);
    put32(raw + 12, 2);
    put32(raw + 16, 3);
    put32(raw + 20, 4);
    put32(raw + 24, 1);
    put32(raw + 32, 36);
    memcpy(raw + 36, entries, sizeof entries);
    memcpy(raw + RAW, raw, RAW);
    raw[RAW + 43] = 'K';

    memcpy(pair, CLARUS_PK_FILT_MAGIC, 4);
    put32(pair + 4, 2);
    pair[8] = CLARUS_PK_CODEC_LEX_SHORT;
    put32(pair + 9, RAW);
    put32(pair + 13, BASE);
    pair[17] = CLARUS_PK_CODEC_LEX_SHORT_RULES;
    put32(pair + 18, RAW);
    put32(pair + 22, NEXT);
    uint8_t *base = pair + 26, *next = base + BASE;
    memcpy(base, raw, 32);
    put32(base + 32, sizeof words);
    put32(base + 40, sizeof phones);
    memcpy(base + 44, words, sizeof words);
    memcpy(base + HEAD, phones, sizeof phones);
    memcpy(next, base, HEAD);
    put32(next + 40, sizeof script);
    memcpy(next + HEAD, script, sizeof script);
    fuzz_cf01(pair, sizeof pair, raw, sizeof raw, 800);

    next[44] = 0xa1;  /* cannot delete from the empty word */
    CHECK_EQ(clarus_pk_unfilter(pair, sizeof pair, out, sizeof out), CLARUS_E_DATA);
    next[44] = 0xa0;
    base[HEAD + 7] = 4;  /* only three previous phones */
    CHECK_EQ(clarus_pk_unfilter(pair, sizeof pair, out, sizeof out), CLARUS_E_DATA);
    base[HEAD + 7] = 2;
    base[HEAD + 8] = 2;  /* truncated suffix */
    CHECK_EQ(clarus_pk_unfilter(pair, sizeof pair, out, sizeof out), CLARUS_E_DATA);

    /* Keep the same filtered payload, including the sibling edit.
       The prefix now spans variants in the loaded dictionary. */
    static const uint8_t packed[] = {
        3, 'c','a','t', 0x83, 128 + 'k' - 64, 'a' - 64, 't' - 64,
        0x21, 64 + 't' - 64, 0x21, 'r', 0x21, 192 + 'r' - 64
    };
    enum { SIZE = 36 + sizeof packed, PAD = 56 };
    uint8_t short_pair[2 * PAD] = { 0 };
    base[HEAD + 8] = 1;
    put32(pair + 9, SIZE);
    put32(pair + 18, SIZE + 2);
    base[4] = next[4] = 3;
    put32(base + 8, SIZE);
    put32(next + 8, SIZE + 2);
    memcpy(short_pair, base, 32);
    put32(short_pair + 32, 36);
    memcpy(short_pair + 36, packed, sizeof packed);
    memcpy(short_pair + PAD, short_pair, 44);
    put32(short_pair + PAD + 8, SIZE + 2);
    short_pair[PAD + 41] = 128 + 'K' - 64;
    short_pair[PAD + 44] = 3;
    short_pair[PAD + 45] = 128 + 'k' - 64;
    short_pair[PAD + 46] = 'a' - 64;
    memcpy(short_pair + PAD + 47, packed + 9, sizeof packed - 9);
    fuzz_cf01(pair, sizeof pair, short_pair, sizeof short_pair, 800);
    put32(next + 8, SIZE);
    put32(pair + 18, SIZE);
    CHECK_EQ(clarus_pk_unfilter(pair, sizeof pair, out, sizeof short_pair), CLARUS_E_DATA);
}

/* A retained c changes from final to medial in abcd. Its old
   rank no longer identifies a sound in the new list. Successive
   variants then exclude the first, last and middle choices of a.
   Both an escaped rank and a literal pronunciation can recur. */
static bool letter_choices(clarus_letter_stream *s)
{
    static const struct {
        const char *word;
        uint8_t shared, drop, ranks[5];
    } rows[] = {
        { "abc",   0, 0, { 0, 1, 0 } },
        { "abcd",  3, 0, { 0 } },
        { "abcde", 4, 2, { 0, 15, 0 } },
        { "abcde", 5, 5, { 2, 0, 1, 15, 0 } },
        { "abcde", 5, 5, { 0, 1, 0, 15, 0 } },
        { "abcde", 5, 5, { 1, 0, 0, 15, 0 } },
        { "abcde", 5, 5, { 2, 1, 1, 15, 0 } },
        { "abcde", 5, 2, { 15, 0 } },
        { "abcde", 5, LX_ESCAPE, { 0 } },
        { "abcde", 5, 5, { 2, 0, 1, 3, 0 } }
    };
    static const uint8_t counts[] = { 3, 2, 2, 18, 1 };
    static const uint8_t phone[] = { 3, 0x85, 7, 9 };
    for (size_t r = 0; r < sizeof rows / sizeof *rows; r++) {
        const uint8_t *word = (const uint8_t *)rows[r].word;
        unsigned n = (unsigned)strlen(rows[r].word);
        unsigned drop = clarus_letter_drop(s, word, n, rows[r].shared, rows[r].drop);
        if (drop != rows[r].drop)
            return false;
        if (drop == LX_ESCAPE)
            continue;
        unsigned start = rows[r].shared - drop;
        for (unsigned i = start; i < n; i++) {
            unsigned group = clarus_letter_group(word, n, i);
            unsigned choices = i + 1 == n ? 1 : counts[i];
            unsigned rank = rows[r].ranks[i - start];
            if (clarus_letter_rank(s, word, n, i, group, phone, i, choices, rank) != rank)
                return false;
        }
    }
    return true;
}

/* Reference prefixes, including an escaped list position. */
static void check_letter_stream(const uint8_t *stream, size_t size)
{
    for (size_t len = 0; len <= size; len++) {
        clarus_letter_stream *s = NULL;
        int rc = clarus_letter_open(&s, stream, len);
        if (len < 4 || (!stream[0] && !stream[1] && (len < 6 || (len & 1u)))) {
            CHECK_EQ(rc, CLARUS_E_DATA);
            continue;
        }
        CHECK_EQ(rc, CLARUS_E_OK);
        if (rc == CLARUS_E_OK) {
            bool complete = letter_choices(s) && clarus_letter_done(s);
            CHECK_EQ(complete, len == size);
            clarus_letter_close(s);
        }
    }
}

static void test_letter_streams(void)
{
    static const uint8_t adaptive[] = {
        0x2c, 0x09, 0x58, 0xde, 0x01, 0x24, 0x86, 0x00, 0xeb, 0x76, 0xf4,
        0xb6, 0xe0, 0xe5, 0xd6, 0xe3, 0x28, 0x49, 0x0e, 0xaa, 0x77
    };
    static const uint8_t fixed[] = {
        0xb6, 0xc5, 0x17, 0xcf, 0x44, 0x06, 0x0f, 0x06, 0x3d, 0x31, 0x63,
        0xfa, 0x40, 0xa5, 0x00
    };
    check_letter_stream(adaptive, sizeof adaptive);
    check_letter_stream(fixed, sizeof fixed);
    static const uint8_t refills[] = {
        0, 0, 99, 62, 31, 160, 65, 102, 230, 166, 152, 125, 60, 219, 0, 138
    };
    check_letter_stream(refills, sizeof refills);
}

/* A letter can supply two sounds or be silent. The second reading
   of x is literal, so xy must restart the alignment. Both xy and xyz
   then lend their entire readings to the following spelling. */
static void test_lex_letters(void)
{
    enum { K = 128 + 'k' - 64, S = 's' - 64, Z = 'z' - 64, I = 'i' - 64 };
    static const uint8_t entries[] = {
        1, 'x', 0x82, K, S, 1, 128 + Z,
        0x11, 'y', 3, K, S, I,
        0x21, 'z', 0x31, Z,
        0x31, 'z', 0x40
    };
    static const uint8_t words[] = { 160, 'x', 128, 'y', 128, 'z', 128, 'z' };
    static const uint8_t choices[] = {
        2, K, S,                 /* xy at word start */
        1, Z, 0, 2, K, S,        /* final x at word start */
        0, 0, 0,                 /* final z after z */
        1, Z, 0,                 /* final z after y */
        1, I, 0,                 /* final y after x */
        0xf0, 1, 0, 1, 0, 0,     /* five prefix drops and five ranks */
        LX_LITERAL, 1, 128 + Z
    };
    enum {
        RAW = 36 + sizeof entries, PAD = (RAW + 7) & ~7, HEAD = 44 + sizeof words,
        PREFIX = HEAD + 4 + LX_CONTEXTS, BASE = PREFIX + sizeof choices, NEXT = HEAD + 6
    };
    uint8_t raw[2 * PAD] = { 0 }, pair[26 + BASE + NEXT] = { 0 }, out[sizeof raw];
    memcpy(raw, "CLLX", 4);
    put32(raw + 4, 3);
    put32(raw + 8, RAW);
    put32(raw + 12, 4);
    put32(raw + 16, 5);
    put32(raw + 20, 4);
    put32(raw + 24, 1);
    put32(raw + 32, 36);
    memcpy(raw + 36, entries, sizeof entries);
    memcpy(raw + PAD, raw, PAD);

    memcpy(pair, CLARUS_PK_FILT_MAGIC, 4);
    put32(pair + 4, 2);
    pair[8] = CLARUS_PK_CODEC_LEX_LETTERS;
    put32(pair + 9, RAW);
    put32(pair + 13, BASE);
    pair[17] = CLARUS_PK_CODEC_LEX_SHORT_RULES;
    put32(pair + 18, RAW);
    put32(pair + 22, NEXT);
    uint8_t *base = pair + 26, *next = base + BASE;
    memcpy(base, raw, 32);
    put32(base + 32, sizeof words);
    put32(base + 40, BASE - HEAD);
    memcpy(base + 44, words, sizeof words);
    put32(base + HEAD, 5);
    uint8_t *counts = base + HEAD + 4;
    counts[24 * 28 + 25] = 1;
    counts[24 * 28 + 27] = 2;
    counts[(27 + 26) * 28 + 27] = 1;
    counts[(54 + 26) * 28 + 27] = 1;
    counts[(81 + 25) * 28 + 27] = 1;
    memcpy(base + PREFIX, choices, sizeof choices);
    memcpy(next, base, HEAD);
    put32(next + 40, 6);
    memset(next + HEAD + 1, LEX_COPY, 5);
    fuzz_cf01(pair, sizeof pair, raw, sizeof raw, 3500);

    uint8_t *codes = base + PREFIX + 18;
    codes[3] = 2;  /* rank exceeds the choices for x */
    CHECK_EQ(clarus_pk_unfilter(pair, sizeof pair, out, sizeof out), CLARUS_E_DATA);
    codes[3] = 1;
    codes[1] = 0;  /* a literal has no letter prefix to share */
    CHECK_EQ(clarus_pk_unfilter(pair, sizeof pair, out, sizeof out), CLARUS_E_DATA);
    codes[1] = 1;
    codes[7] = 2;  /* truncated literal */
    CHECK_EQ(clarus_pk_unfilter(pair, sizeof pair, out, sizeof out), CLARUS_E_DATA);
    codes[7] = 1;
    base[PREFIX + 6] = 3;  /* too many phones for one letter */
    CHECK_EQ(clarus_pk_unfilter(pair, sizeof pair, out, sizeof out), CLARUS_E_DATA);
    base[PREFIX + 6] = 2;
    put32(base + HEAD, UINT32_MAX);
    CHECK_EQ(clarus_pk_unfilter(pair, sizeof pair, out, sizeof out), CLARUS_E_DATA);
    put32(base + HEAD, 5);

    /* The interleaved stream happens to use the same six bytes as
       the nibbles here. The literal stays after the last choice. */
    static const uint8_t stream[] = { 0x10, 0x00, 0x08, 0x03, 0x80, 0x00 };
    memmove(base + HEAD + sizeof stream, base + HEAD, (size_t)(codes - (base + HEAD)));
    memcpy(base + HEAD, stream, sizeof stream);
    put32(base + 36, sizeof stream);
    put32(base + 40, BASE - HEAD - sizeof stream);
    fuzz_cf01(pair, sizeof pair, raw, sizeof raw, 1500);
    base[HEAD + sizeof stream - 1] ^= 1;  /* wrong final state */
    CHECK_EQ(clarus_pk_unfilter(pair, sizeof pair, out, sizeof out), CLARUS_E_DATA);
    base[HEAD + sizeof stream - 1] ^= 1;
    static const uint8_t fixed[] = { 0xa7, 0xc8, 0x19, 0x66, 0x2d, 0xa9 };
    memcpy(base + HEAD, fixed, sizeof fixed);
    fuzz_cf01(pair, sizeof pair, raw, sizeof raw, 1500);
    base[HEAD] = 128;  /* low 31 bits below the initial state range */
    CHECK_EQ(clarus_pk_unfilter(pair, sizeof pair, out, sizeof out), CLARUS_E_DATA);
    put32(base + 36, UINT32_MAX);
    CHECK_EQ(clarus_pk_unfilter(pair, sizeof pair, out, sizeof out), CLARUS_E_DATA);
}

/* A resident base survives release of the temporary family input.
   The first word has two variants, and word 17 resets the prefix.
   Copying the original input column would make deferral too large. */
static void test_resident_lex(void)
{
    enum {
        WORDS = 17, ENTRIES = WORDS + 1, SYMBOLS = 12,
        RAW = 40 + 2 * WORDS + (1 + SYMBOLS) * ENTRIES, PAD = (RAW + 7) & ~7,
        HEAD = 44 + 2 * WORDS, BASE = HEAD + (1 + SYMBOLS) * ENTRIES, NEXT = HEAD + 1 + ENTRIES
    };
    uint8_t raw[PAD] = { 0 }, pair[26 + BASE + NEXT] = { 0 };
    memcpy(raw, "CLLX", 4);
    put32(raw + 4, 3);
    put32(raw + 8, RAW);
    put32(raw + 12, WORDS);
    put32(raw + 16, ENTRIES);
    put32(raw + 20, 1);
    put32(raw + 24, 2);
    put32(raw + 32, 40);
    put32(raw + 36, RAW - 3 - SYMBOLS);

    memcpy(pair, CLARUS_PK_FILT_MAGIC, 4);
    put32(pair + 4, 2);
    pair[8] = CLARUS_PK_CODEC_LEX_SHORT;
    put32(pair + 9, RAW);
    put32(pair + 13, BASE);
    pair[17] = CLARUS_PK_CODEC_LEX_SHORT_RULES;
    put32(pair + 18, RAW);
    put32(pair + 22, NEXT);
    uint8_t *base = pair + 26, *next = base + BASE;
    memcpy(base, raw, 32);
    put32(base + 32, 2 * WORDS);
    put32(base + 40, BASE - HEAD);
    unsigned pos = 40, phone = HEAD;
    for (unsigned w = 0; w < WORDS; w++) {
        base[44 + 2 * w] = w ? 129 : 160;
        raw[pos++] = 1;
        raw[pos++] = base[45 + 2 * w] = (uint8_t)('a' + w);
        for (unsigned v = 0; v < (w ? 1u : 2u); v++) {
            raw[pos++] = (uint8_t)(SYMBOLS | (!w && !v ? 128 : 0));
            base[phone++] = SYMBOLS;
            memset(raw + pos, 128 + 2 * w + v + 1, SYMBOLS);
            memset(base + phone, 128 + 2 * w + v + 1, SYMBOLS);
            pos += SYMBOLS;
            phone += SYMBOLS;
        }
    }
    memcpy(next, base, HEAD);
    put32(next + 40, 1 + ENTRIES);
    memset(next + HEAD + 1, LEX_COPY, ENTRIES);
    clarus_pk_pending *pending = NULL;
    clarus_pk_dirent entry = { .size = RAW };
    clarus_pack wanted = { .dir = &entry, .nsection = 1 };

    /* A third view needs only the eight bytes before the dictionaries.
       Both spellings are a..q, with two readings for a. */
    static const uint8_t coded[] = { 132, 140, 187, 123, 102, 241, 99, 128, 157, 255, 89 };
    enum { START = 26 + 8, A = 26 + 44, B = A + BASE, RECORD = sizeof pair + WORD_TRAILER };
    uint8_t family[START + RECORD] = { 0 }, tmp[sizeof family], pool[8 + 2 * PAD];
    memcpy(family, CLARUS_PK_FILT_MAGIC, 4);
    put32(family + 4, 2);
    family[8] = CLARUS_PK_CODEC_RAW;
    put32(family + 9, 8);
    put32(family + 13, 8);
    family[17] = CLARUS_PK_CODEC_LEX_PAIR;
    put32(family + 18, 2 * PAD);
    put32(family + 22, RECORD);
    memcpy(family + 26, "acoustic", 8);
    uint8_t *record = family + START, *t = record + sizeof pair;
    memcpy(record, pair, sizeof pair);
    memcpy(record, CLARUS_PK_WORD_MAGIC, 4);
    memset(record + A, 0, 2 * WORDS);
    memset(record + B, 0, 2 * WORDS);
    memcpy(record + B, coded, sizeof coded);
    put32(t, sizeof pair);
    put32(t + 4, A);
    put32(t + 8, 2 * WORDS);
    put32(t + 12, B);
    put32(t + 16, 2 * WORDS);
    put32(t + 20, sizeof coded);
    for (unsigned first = 0; first < 2; first++) {
        memcpy(tmp, family, sizeof tmp);
        memset(pool, 0x7e, sizeof pool);
        entry = (clarus_pk_dirent){ .size = 8 };
        CHECK_EQ(clarus_pk_expand(tmp, sizeof tmp, NULL, 0, pool, sizeof pool, &wanted, &pending), CLARUS_E_OK);
        CHECK(pending != NULL && pool[8] == 0x7e && pool[8 + PAD] == 0x7e);
        memset(tmp, 0, sizeof tmp);
        entry = (clarus_pk_dirent){ .offset = 8 + first * PAD, .size = RAW };
        CHECK_EQ(clarus_pk_load_pending(&pending, &wanted), CLARUS_E_OK);
        CHECK(memcmp(pool + entry.offset, raw, PAD) == 0);
        entry.offset = 8 + (1 - first) * PAD;
        CHECK_EQ(clarus_pk_load_pending(&pending, &wanted), CLARUS_E_OK);
        CHECK(pending == NULL);
        CHECK(memcmp(pool, "acoustic", 8) == 0);
        CHECK(memcmp(pool + 8, raw, PAD) == 0 && memcmp(pool + 8 + PAD, raw, PAD) == 0);
    }

    /* Check the outer record even when the caller can defer it. */
    entry = (clarus_pk_dirent){ .size = 8 };
    record[8] = CLARUS_PK_CODEC_LEX_PAIR;
    CHECK_EQ(clarus_pk_expand(family, sizeof family, NULL, 0, pool, sizeof pool, &wanted, &pending), CLARUS_E_DATA);
    CHECK(pending == NULL);
    record[8] = CLARUS_PK_CODEC_LEX_SHORT;
    /* A reserved slot cannot cover the inner directory. */
    put32(t + 4, WORD_PAIR_HEADER - 1);
    CHECK_EQ(clarus_pk_expand(family, sizeof family, NULL, 0, pool, sizeof pool, &wanted, &pending), CLARUS_E_DATA);
    CHECK(pending == NULL);
    put32(t + 4, A);
    put32(t + 20, 2 * WORDS + 1);
    CHECK_EQ(clarus_pk_expand(family, sizeof family, NULL, 0, pool, sizeof pool, &wanted, &pending), CLARUS_E_DATA);
    CHECK(pending == NULL);
    /* A valid layout can still contain a truncated spelling stream.
       The deferred reader must reject it when the dictionary opens. */
    put32(t + 20, sizeof coded - 1);
    CHECK_EQ(clarus_pk_expand(family, sizeof family, NULL, 0, pool, sizeof pool, &wanted, &pending), CLARUS_E_OK);
    entry = (clarus_pk_dirent){ .offset = 8, .size = RAW };
    CHECK_EQ(clarus_pk_load_pending(&pending, &wanted), CLARUS_E_DATA);
    clarus_pk_discard_pending(&pending);

    entry = (clarus_pk_dirent){ .size = RAW };
    memset(pool, 0x7e, 2 * PAD);
    CHECK_EQ(clarus_pk_unfilter_family(pair, sizeof pair, NULL, 0, pool, 2 * PAD, &wanted, &pending), CLARUS_E_OK);
    CHECK(pending != NULL);
    CHECK(memcmp(pool, raw, PAD) == 0);
    memset(pair, 0, sizeof pair);
    entry.offset = PAD;
    CHECK_EQ(pool[PAD], 0x7e);
    CHECK_EQ(clarus_pk_load_pending(&pending, &wanted), CLARUS_E_OK);
    CHECK(pending == NULL);
    CHECK(memcmp(pool, raw, PAD) == 0 && memcmp(pool + PAD, raw, PAD) == 0);
}

/* Both dictionaries need the first pronunciation column. Reopen
   them in either order after the temporary family buffer is gone. */
static void test_deferred_lex(void)
{
    enum { RAW = 341, PAD = 344, HEAD = 46, BASE = HEAD + 103, NEXT = HEAD + 2 };
    uint8_t raw[PAD] = { 0 }, pair[26 + BASE + NEXT] = { 0 };
    memcpy(raw, "CLLX", 4);
    put32(raw + 4, 2);
    put32(raw + 8, RAW);
    put32(raw + 12, 1);
    put32(raw + 16, 1);
    put32(raw + 20, 4);
    put32(raw + 24, 1);
    put32(raw + 32, 36);
    raw[36] = 1;
    raw[37] = 'a';
    raw[38] = 63;
    put16(raw + 39, 300);
    for (unsigned i = 0; i < 100; i++)
        memcpy(raw + 41 + 3 * i, ".1k", 3);

    memcpy(pair, CLARUS_PK_FILT_MAGIC, 4);
    put32(pair + 4, 2);
    pair[8] = CLARUS_PK_CODEC_LEX_SHORT;
    put32(pair + 9, RAW);
    put32(pair + 13, BASE);
    pair[17] = CLARUS_PK_CODEC_LEX_SHORT_RULES;
    put32(pair + 18, RAW);
    put32(pair + 22, NEXT);
    uint8_t *base = pair + 26, *next = base + BASE;
    memcpy(base, raw, 32);
    put32(base + 32, 2);
    put32(base + 40, 103);
    base[44] = 128;
    base[45] = 'a';
    base[HEAD] = 255;
    base[HEAD + 2] = 100;
    memset(base + HEAD + 3, 128 + 'k' - 64, 100);
    memcpy(next, base, HEAD);
    put32(next + 40, 2);
    next[HEAD + 1] = LEX_COPY;

    uint8_t tmp[sizeof pair], out[2 * PAD];
    clarus_pk_pending *pending = NULL;
    clarus_pk_dirent entry = { .size = RAW };
    clarus_pack wanted = { .dir = &entry, .nsection = 1 };
    for (unsigned first = 0; first < 2; first++) {
        entry.offset = first * PAD;
        memcpy(tmp, pair, sizeof tmp);
        memset(out, 0x7e, sizeof out);
        CHECK_EQ(clarus_pk_unfilter_family(tmp, sizeof tmp, NULL, 0, out, sizeof out, &wanted, &pending), CLARUS_E_OK);
        CHECK(pending != NULL);
        CHECK(memcmp(out + entry.offset, raw, PAD) == 0);
        memset(tmp, 0, sizeof tmp);
        entry.offset = PAD - entry.offset;
        CHECK_EQ(out[entry.offset], 0x7e);
        CHECK_EQ(clarus_pk_load_pending(&pending, &wanted), CLARUS_E_OK);
        CHECK(pending == NULL);
        CHECK(memcmp(out, raw, PAD) == 0 && memcmp(out + PAD, raw, PAD) == 0);
    }
    entry.offset = PAD;
    put32(base + 40, 106);  /* source column would cross the header */
    CHECK_EQ(clarus_pk_unfilter_family(pair, sizeof pair, NULL, 0, out, sizeof out, &wanted, &pending), CLARUS_E_DATA);
    CHECK(pending == NULL);
}

#ifdef CLARUS_PROCEDURAL
/* Record 48 is the midpoint of 49, including the negative odd sum.
   Record 50 has the same value at a different pair of anchors. */
static void test_midpoint(void)
{
    uint8_t offsets[52 * 4] = { 0 }, values[18];
    const int16_t rows[] = { 7, -2, -2, 7, -5, 2, 8, -2, -2 };
    const uint8_t raw[] = { 48, 0, 48, 1, 48, 2, 48, 1 };
    uint8_t ids[sizeof raw];
    uint32_t hits = 0;

    for (unsigned i = 0; i < 9; i++)
        put16(values + i * 2, (uint16_t)rows[i]);
    for (unsigned i = 1; i <= 3; i++)
        put32(offsets + (48 + i) * 4, i * 3);
    memcpy(ids, raw, sizeof ids);
    CHECK_EQ(clarus_target_pairs(ids, sizeof ids, offsets, 52, false, values, 9, &hits), CLARUS_E_OK);
    CHECK_EQ(hits, 1);
    CHECK_EQ(ids[0], TREE_MIDPOINT);
    CHECK_EQ(ids[4], 48);
    CHECK_EQ(clarus_target_pairs(ids, 1, offsets, 52, false, values, 9, NULL), CLARUS_E_DATA);
    CHECK_EQ(clarus_target_pairs(ids, 2, offsets, 52, false, values, 9, NULL), CLARUS_E_DATA);
    CHECK_EQ(clarus_target_pairs(ids, 4, offsets, 52, false, values, 5, NULL), CLARUS_E_DATA);
    CHECK_EQ(clarus_target_pairs(ids, sizeof ids, offsets, 52, false, values, 9, NULL), CLARUS_E_OK);
    CHECK(memcmp(ids, raw, sizeof ids) == 0);

    ids[0] = TREE_MIDPOINT;
    ids[1] = 1;
    CHECK_EQ(clarus_target_pairs(ids, 4, offsets, 52, false, values, 9, NULL), CLARUS_E_DATA);
    ids[1] = 0;
    ids[3] = 10;
    CHECK_EQ(clarus_target_pairs(ids, 4, offsets, 52, false, values, 9, NULL), CLARUS_E_DATA);
    ids[3] = 1;
    put32(offsets + 49 * 4, UINT32_MAX);
    CHECK_EQ(clarus_target_pairs(ids, 4, offsets, 52, false, values, 9, NULL), CLARUS_E_DATA);

    for (unsigned i = 1; i <= 3; i++)
        put16(offsets + (48 + i) * 2, (uint16_t)(i * 3));
    memcpy(ids, raw, sizeof ids);
    hits = 0;
    CHECK_EQ(clarus_target_pairs(ids, sizeof ids, offsets, 52, true, values, 9, &hits), CLARUS_E_OK);
    CHECK_EQ(hits, 1);
    CHECK_EQ(clarus_target_pairs(ids, sizeof ids, offsets, 52, true, values, 9, NULL), CLARUS_E_OK);
    CHECK(memcmp(ids, raw, sizeof ids) == 0);
}
#endif

static void test_weights(void)
{
    /* Three nonempty symbol intervals with widths 1024, 2560 and
       512. Header and trailer bytes are outside the coded region. */
    uint8_t cf[17 + 8 + 126 + 3] = { 'C', 'F', '0', '1', 1 };
    uint8_t *limits = cf + 25;
    uint8_t stream[] = { 0xAA, 0x22, 0xF9, 0x14, 180, 0, 0 };
    const uint8_t ref[] = { 11, 12, 224, 0, 31, 0, 0, 224, 31, 224, 0, 31, 0, 31, 13, 0 };
    uint8_t dst[16];
    cf[8] = CLARUS_PK_CODEC_WEIGHTS;
    put32(cf + 9, 15);
    put32(cf + 13, sizeof cf - 17);
    put32(cf + 17, 6);
    put32(cf + 21, 2);
    for (unsigned i = 0; i < 63; i++)
        put16(limits + i * 2, i < 32 ? 1024 : 3584);
    memcpy(limits + 126, ref, 2);
    limits[128] = 13;
    for (size_t i = 0; i < sizeof cf; i++)
        CHECK_EQ(clarus_pk_unfilter_split(cf, i, stream, 6, dst, sizeof dst), CLARUS_E_DATA);
    for (size_t i = 0; i < 6; i++) {
        put32(cf + 17, (uint32_t)i);
        CHECK_EQ(clarus_pk_unfilter_split(cf, sizeof cf, stream, i, dst, sizeof dst), CLARUS_E_DATA);
    }
    put32(cf + 17, 7);
    CHECK_EQ(clarus_pk_unfilter_split(cf, sizeof cf, stream, 7, dst, sizeof dst), CLARUS_E_DATA);
    put32(cf + 17, 6);
    CHECK_EQ(clarus_pk_unfilter_split(cf, sizeof cf, stream, 6, dst, sizeof dst), CLARUS_E_OK);
    CHECK(memcmp(dst, ref, sizeof ref) == 0);
    put32(cf + 21, 4);
    CHECK_EQ(clarus_pk_unfilter_split(cf, sizeof cf, stream, 6, dst, sizeof dst), CLARUS_E_DATA);
    put32(cf + 21, 2);
    put16(limits + 64, 1023);
    CHECK_EQ(clarus_pk_unfilter_split(cf, sizeof cf, stream, 6, dst, sizeof dst), CLARUS_E_DATA);
    put16(limits + 64, 4097);
    CHECK_EQ(clarus_pk_unfilter_split(cf, sizeof cf, stream, 6, dst, sizeof dst), CLARUS_E_DATA);

    /* A constant matrix fills all 4096 slots with one signed value.
       Its entire compressed stream is the initial state. */
    uint8_t repeated[256];
    memset(repeated, 255, sizeof repeated);
    for (unsigned i = 0; i < 63; i++)
        put16(limits + i * 2, i < 31 ? 0 : 4096);
    put32(cf + 9, sizeof repeated);
    put32(cf + 13, sizeof cf - 17 - 3);
    put32(cf + 17, 4);
    put32(cf + 21, 0);
    put32(stream, 1u << 23);
    check_deferred(cf, sizeof cf - 3, stream, 4, repeated, sizeof repeated);
}

int main(void)
{
#ifdef CLARUS_PROCEDURAL
    test_midpoint();
#endif
    test_clm2(CLARUS_CLM_FORMAT_V2);
    test_clm2(CLARUS_CLM_FORMAT);
    test_clm2(CLARUS_CLM_FORMAT_INDEXED);
    test_clm2(CLARUS_CLM_FORMAT_ROWS);
#ifdef CLARUS_RULE_VM
    test_contours();
    test_band_columns();
    test_nested_blocks();
    test_joined_ids();
    test_relative_ids();
#endif
    test_leaf_steps();
    test_branch_predictions();
    test_shape_lengths();
    test_bit_rows(false);
    test_bit_rows(true);
    test_short_guards();
    test_guard_discount();
    test_shape_context();
    test_word_streams();
    test_guard_limits();
    test_outer_guards();
    test_discount_overlap();
    test_guard_resume();
    test_relative_thresholds();
    test_masks_in_scope();
    test_wide_mask();
    test_older_answers();
    test_popular_answers();
    test_parent_rank();
    test_rank_sums();
    test_packed_categories();
    test_feature_tail();
    test_table_v2();
    test_grouped_tail();
    test_kana_endings();
    test_utf8_page();
    test_sorted();
    test_alternates();
    test_hex_keys();
    test_length_columns();
    test_ranked();
    test_suffix();
    test_shared_words();
    test_matrix();
    test_lex_v2();
    test_nonrhotic();
    test_lex_short();
    test_letter_streams();
    test_lex_letters();
    test_deferred_lex();
    test_resident_lex();
    test_weights();
    return clarus_test_end();
}
