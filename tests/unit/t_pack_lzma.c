/*
 * tests/unit/t_pack_lzma.c -- tests for the raw and embedded LZ decoders (pack/lzma.h).
 *
 * Verifies exact decoding against independent liblzma-produced raw LZMA1 streams (lc=3, lp=0, pb=2),
 * empty and argument-error handling, truncation at every byte offset, and random bit-flip damage.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "pack/lzma.h"
#include "test.h"

/* Pre-encoded by Python/liblzma FORMAT_RAW (lc=3, lp=0, pb=2, dict=65536). */
static const uint8_t lz_hello[] = {
    0x00, 0x24, 0x19, 0x49, 0x98, 0x6f, 0x16, 0x02, 0x86, 0x9f, 0x99, 0xca, 0x41, 0xf3, 0x96, 0xed,
    0x49, 0xf5, 0x3d, 0x18, 0xca, 0x31, 0x84, 0xa8, 0xa6, 0x8c, 0x69, 0x00, 0x3f, 0xad, 0xb1, 0xc7,
    0x6b, 0xd1, 0x1f, 0xc3, 0x5e, 0xd6, 0xff, 0xff, 0xfd, 0x6d, 0x60, 0x00,
};

static const uint8_t lz_rle[] = {
    0x00, 0x20, 0xef, 0xfb, 0xbe, 0x4a, 0x4d, 0xb4, 0x7b, 0xff, 0x06, 0x48, 0x50, 0xef, 0x99, 0x2f,
    0xc2, 0xc0, 0xbd, 0xc0, 0x40, 0x2c, 0xfb, 0xeb, 0xd2, 0x9d, 0x47, 0xe9, 0xac, 0x0a, 0xb0, 0x40,
    0x8d, 0x79, 0xde, 0x6a, 0x7a, 0xe5, 0xe4, 0x6b, 0xa6, 0x36, 0xaa, 0x04, 0xa0, 0x35, 0x56, 0xb9,
    0x00, 0x8a, 0x37, 0x54, 0x6d, 0x97, 0x08, 0x5e, 0xb2, 0x62, 0xaa, 0x1f, 0x33, 0xe6, 0xd1, 0x6c,
    0xfa, 0x9f, 0x1c, 0x98, 0x6e, 0xe3, 0x6b, 0x43, 0x1b, 0x25, 0x66, 0xb8, 0xc0, 0x09, 0x5d, 0xdd,
    0x92, 0x8b, 0xd0, 0x21, 0x06, 0x65, 0x2c, 0xee, 0xcc, 0x67, 0xfe, 0xb6, 0x03, 0x85, 0x24, 0x1c,
    0x57, 0x48, 0xc6, 0xa4, 0xe7, 0x7b, 0xf7, 0xec, 0xf7, 0xd5, 0x89, 0x44, 0x7b, 0xae, 0xc9, 0xdd,
    0xdc, 0x95, 0xe7, 0x4e, 0xcc, 0xc2, 0xf7, 0x85, 0x3f, 0xd2, 0x06, 0xf1, 0xea, 0x62, 0x45, 0x23,
    0xe5, 0x27, 0x32, 0xe7, 0xa7, 0xae, 0xe3, 0x01, 0xc2, 0x5c, 0xa1, 0x65, 0xb6, 0xd2, 0xe6, 0xf1,
    0x45, 0x11, 0xb8, 0x03, 0x22, 0xe1, 0x9b, 0xc7, 0xe2, 0x6b, 0xf0, 0x3a, 0xd7, 0xd7, 0x8e, 0xff,
    0xf6, 0x34, 0x87, 0x4c, 0x0f, 0x8f, 0x99, 0x87, 0x88, 0xbd, 0x59, 0x76, 0x8e, 0x8f, 0xab, 0x18,
    0x1c, 0x39, 0xf7, 0x30, 0x82, 0xae, 0x9d, 0x53, 0xc3, 0xbf, 0x05, 0x5b, 0x1a, 0x41, 0x22, 0xe5,
    0xab, 0x94, 0x26, 0x56, 0x22, 0x34, 0x90, 0x3e, 0x98, 0x2b, 0x36, 0xbf, 0x0a, 0x1c, 0x98, 0xa7,
    0xae, 0x33, 0x2d, 0x83, 0xb8, 0x56, 0xc4, 0x91, 0xcf, 0xce, 0x11, 0xb4, 0x46, 0x46, 0xed, 0xb9,
    0x01, 0x4d, 0xfb, 0x31, 0x0e, 0x80, 0xc1, 0x70, 0x4d, 0x5b, 0xf9, 0xf0, 0xb6, 0x7c, 0x1e, 0xd0,
    0xf9, 0x18, 0x8a, 0x33, 0x80, 0xfa, 0x50, 0x6b, 0x73, 0x7e, 0x43, 0x27, 0xff, 0xfd, 0x22, 0x76,
    0x40,
};

/* Pre-encoded by Python/liblzma FORMAT_RAW (lc=2, lp=0, pb=0, dict=65536). */
static const uint8_t lz_hello_lc2_pb0[] = {
    0x00, 0x24, 0x1a, 0x15, 0x41, 0x18, 0xbe, 0xcf, 0x95, 0x14, 0x36, 0x6d, 0x9b, 0x7a, 0x8a, 0x76,
    0x16, 0x2d, 0x9b, 0xc5, 0x44, 0x14, 0xd3, 0xba, 0xd8, 0x51, 0x3c, 0xdb, 0x07, 0x51, 0x5f, 0xef,
    0xa0, 0xd7, 0x5f, 0xd8, 0x65, 0x87, 0x7f, 0xff, 0xea, 0x4e, 0x00, 0x00,
};

static uint32_t rng_s = 0x9E3779B9u;
static uint32_t rnd(void)
{
    rng_s = rng_s * 1664525u + 1013904223u;
    return rng_s >> 8;
}

static void test_literal_runs(void)
{
    /* Insert data before, inside and after the independent lc=0,
       pb=1 fixture below. The middle copy overlaps its source. */
    static const uint8_t encoded[] = {
        5,0,0,0, 37,0,0,0,
        0,0,0,0, 1,0,0,0, 0xab,
        7,0,0,0, 3,0,0,0, 0xde,0xf0,0x12,
        18,0,0,0, 1,0,0,0, 0x56,
        0x00, 0x7f, 0x9f, 0x3c, 0x0e, 0xf5, 0xdd, 0x51, 0x0e, 0xe5, 0x81, 0x9a,
        0x47, 0x6e, 0x38, 0x69, 0x09, 0x6c, 0xff, 0xff, 0x6a, 0xe4, 0x00, 0x00,
    };
    static const uint8_t expected[] = {
        0xab, 0xff, 0x81, 0x01, 0x00, 0x8e, 0x70, 0xde, 0xf0, 0x12,
        0x98, 0xec, 0xff, 0x9a, 0x8e, 0x70, 0x98, 0xed, 0x56
    };
    static const uint8_t damage[][2] = {
        { 0, 0 }, { 0, 4 }, { 0, 6 }, { 0, 19 },    /* total */
        { 4, 7 }, { 4, 36 }, { 4, 255 },             /* stream offset */
        { 12, 0 }, { 12, 6 }, { 17, 0 },             /* length and overlap */
        { 28, 19 }, { 31, 255 }, { 32, 2 }           /* last offset and length */
    };
    unsigned mode = CLARUS_LZ_LITERALS | 0x10;
    uint8_t got[sizeof expected], bad[sizeof encoded];
    CHECK_EQ(clarus_lz_unpack(encoded, sizeof encoded, got, sizeof got, mode), CLARUS_E_OK);
    CHECK(memcmp(got, expected, sizeof expected) == 0);
    for (size_t cut = 0; cut < 42; cut++)
        CHECK_EQ(clarus_lz_unpack(encoded, cut, got, sizeof got, mode), CLARUS_E_DATA);
    for (size_t i = 0; i < CLARUS_COUNT(damage); i++) {
        memcpy(bad, encoded, sizeof bad);
        bad[damage[i][0]] = damage[i][1];
        CHECK_EQ(clarus_lz_unpack(bad, sizeof bad, got, sizeof got, mode), CLARUS_E_DATA);
    }
}

static void test_word_stream(void)
{
    /* Check every frequency against the two rounding rules directly. */
    for (unsigned p = 31; p <= CLARUS_LZ_TOTAL - 31; p++) {
        CHECK_EQ(clarus_lz_update(p, 0), p + (CLARUS_LZ_TOTAL - p) / 32);
        CHECK_EQ(clarus_lz_update(p, 1), p - p / 32);
    }

    /* Independently encoded at lc=2, pb=1. The seven literals "Clarus!"
       precede two matches (distance 7, length 238 and distance 210,
       length 14), '?', rep1 length 6, short rep0 and rep0 length 13.
       The longer distance uses both direct bits and alignment bits. */
    static const uint8_t encoded[] = {
        0x66, 0xc3, 0x02, 0x00, 0xb4, 0x19, 0x94, 0x28, 0xb1, 0x50,
        0xbb, 0xfb, 0x78, 0xbf, 0xfe, 0x6b, 0x6c, 0x0a, 0x80, 0xca
    };
    const uint8_t mode = CLARUS_LZ_WORDS | 0x12;
    uint8_t plain[280], got[281], bad[sizeof encoded + 2] = { 0 };
    for (size_t i = 0; i < 40; i++)
        memcpy(plain + 7 * i, i < 37 ? "Clarus!" : "?larus!", 7);
    CHECK_EQ(clarus_lz_unpack(encoded, sizeof encoded, got, sizeof plain, mode), CLARUS_E_OK);
    CHECK(memcmp(got, plain, sizeof plain) == 0);
    CHECK_EQ(clarus_lz_unpack(NULL, 0, NULL, 0, mode), CLARUS_E_OK);
    CHECK_EQ(clarus_lz_unpack(encoded, sizeof encoded, NULL, 0, mode), CLARUS_E_DATA);
    CHECK_EQ(clarus_lz_unpack(encoded, sizeof encoded, got, sizeof plain - 1, mode), CLARUS_E_DATA);
    for (size_t cut = 0; cut < sizeof encoded; cut++)
        CHECK_EQ(clarus_lz_unpack(encoded, cut, got, sizeof plain, mode), CLARUS_E_DATA);
    memcpy(bad, encoded, sizeof encoded);
    CHECK_EQ(clarus_lz_unpack(bad, sizeof bad - 1, got, sizeof plain, mode), CLARUS_E_DATA);
    CHECK_EQ(clarus_lz_unpack(bad, sizeof bad, got, sizeof plain, mode), CLARUS_E_DATA);
    bad[sizeof encoded - 1] ^= 0x80;
    CHECK_EQ(clarus_lz_unpack(bad, sizeof encoded, got, sizeof plain, mode), CLARUS_E_DATA);
    memset(bad, 0, 4);
    CHECK_EQ(clarus_lz_unpack(bad, sizeof encoded, got, sizeof plain, mode), CLARUS_E_DATA);

    /* Insert a literal into the middle. Both the state and the
       following words now start at odd offsets. */
    uint8_t split[17 + sizeof encoded] = { 1, 0, 0, 0, 17, 0, 0, 0, 64, 0, 0, 0, 1, 0, 0, 0, '#' };
    memcpy(split + 17, encoded, sizeof encoded);
    CHECK_EQ(clarus_lz_unpack(split, sizeof split, got, sizeof got, mode | CLARUS_LZ_LITERALS),
             CLARUS_E_OK);
    CHECK(memcmp(got, plain, 64) == 0 && got[64] == '#');
    CHECK(memcmp(got + 65, plain + 64, sizeof plain - 64) == 0);
}

int main(void)
{
    uint8_t want_hello[268], got_hello[268];
    uint8_t want_rle[1456], got_rle[1456];
    static const char phrase[] = "Hello, Clarus! Hello, Clarus! Hello, Clarus! 0123456789 0123456789\n";

    for (int i = 0; i < 4; i++)
        memcpy(want_hello + i * 67, phrase, 67);
    memset(want_rle, 'A', 500);
    for (int i = 0; i < 200; i++) {
        want_rle[500 + 2 * i] = 'B';
        want_rle[500 + 2 * i + 1] = 'C';
    }
    for (int i = 0; i < 256; i++)
        want_rle[900 + i] = (uint8_t)i;
    memset(want_rle + 1156, 'A', 300);

    /* Argument checks and empty stream */
    CHECK_EQ(clarus_lzma_decode(NULL, 10, got_hello, 10), CLARUS_E_ARG);
    CHECK_EQ(clarus_lzma_decode(lz_hello, sizeof lz_hello, NULL, 10), CLARUS_E_ARG);
    CHECK_EQ(clarus_lzma_decode(NULL, 0, NULL, 0), CLARUS_E_OK);
    CHECK_EQ(clarus_lzma_decode(lz_hello, 4, got_hello, sizeof got_hello), CLARUS_E_DATA);

    /* Exact liblzma vector decoding */
    memset(got_hello, 0, sizeof got_hello);
    CHECK_EQ(clarus_lzma_decode(lz_hello, sizeof lz_hello, got_hello, sizeof got_hello), CLARUS_E_OK);
    CHECK(memcmp(got_hello, want_hello, sizeof want_hello) == 0);

    memset(got_hello, 0, sizeof got_hello);
    CHECK_EQ(clarus_lzma_decode_ex(lz_hello_lc2_pb0, sizeof lz_hello_lc2_pb0,
                                   got_hello, sizeof got_hello, 2u, 0u), CLARUS_E_OK);
    CHECK(memcmp(got_hello, want_hello, sizeof want_hello) == 0);
    CHECK_EQ(clarus_lzma_decode_ex(lz_hello, sizeof lz_hello, got_hello, sizeof got_hello, 4u, 0u),
             CLARUS_E_ARG);
    CHECK_EQ(clarus_lzma_decode_ex(lz_hello, sizeof lz_hello, got_hello, sizeof got_hello, 3u, 3u),
             CLARUS_E_ARG);

    /* Python/liblzma FORMAT_RAW, lc=0, lp=0, pb=1. High bits in the previous byte
       must never select another literal table when lc is zero. */
    {
        static const uint8_t plain[] = {
            0xff, 0x81, 0x01, 0x00, 0x8e, 0x70, 0x98, 0xec, 0xff, 0x9a, 0x8e, 0x70,
            0x98, 0xed,
        };
        static const uint8_t encoded[] = {
            0x00, 0x7f, 0x9f, 0x3c, 0x0e, 0xf5, 0xdd, 0x51, 0x0e, 0xe5, 0x81, 0x9a,
            0x47, 0x6e, 0x38, 0x69, 0x09, 0x6c, 0xff, 0xff, 0x6a, 0xe4, 0x00, 0x00,
        };
        uint8_t got[sizeof plain];

        CHECK_EQ(clarus_lzma_decode_ex(encoded, sizeof encoded, got, sizeof got, 0, 1), CLARUS_E_OK);
        CHECK(memcmp(got, plain, sizeof plain) == 0);
        CHECK_EQ(clarus_lzma_decode_ex(encoded, 5, got, sizeof got, 0, 1), CLARUS_E_DATA);
    }

    test_literal_runs();
    test_word_stream();
    memset(got_rle, 0, sizeof got_rle);
    CHECK_EQ(clarus_lzma_decode(lz_rle, sizeof lz_rle, got_rle, sizeof got_rle), CLARUS_E_OK);
    CHECK(memcmp(got_rle, want_rle, sizeof want_rle) == 0);

    /* Bad leading byte (must be 0x00) */
    {
        uint8_t bad[sizeof lz_hello];

        memcpy(bad, lz_hello, sizeof bad);
        bad[0] = 1;
        CHECK_EQ(clarus_lzma_decode(bad, sizeof bad, got_hello, sizeof got_hello), CLARUS_E_DATA);
    }

    /* Truncation */
    for (size_t cut = 0; cut + 5 < sizeof lz_hello; cut++)
        CHECK_EQ(clarus_lzma_decode(lz_hello, cut, got_hello, sizeof got_hello), CLARUS_E_DATA);

    /* Random damage fuzzing: never OOB or crash (verified under ASan too). */
    {
        uint8_t dmg[sizeof lz_rle];
        uint8_t out[sizeof want_rle];

        for (int round = 0; round < 2000; round++) {
            int rc;

            memcpy(dmg, lz_rle, sizeof dmg);
            dmg[rnd() % sizeof dmg] ^= (uint8_t)(1u << (rnd() % 8));
            rc = clarus_lzma_decode(dmg, sizeof dmg, out, sizeof out);
            CHECK(rc == CLARUS_E_OK || rc == CLARUS_E_DATA);
        }
    }

    return clarus_test_end();
}
