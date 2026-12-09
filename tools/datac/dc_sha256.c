/*
 * tools/datac/dc_sha256.c -- SHA-256, for the manifest's hash of every source file.
 *
 * Written from the standard (FIPS 180-4, sections 4.1.2, 4.2.2, 5.1.1, 5.3.3, 6.2). The
 * constants are generated here as the standard defines them (the fractional parts of the square
 * and cube roots of the first primes) so that no table had to be typed in; the tests hold the
 * result to the standard's own example.
 */
#include <string.h>

#include "datac_int.h"

static uint32_t rotr(uint32_t x, int n)
{
    return (x >> n) | (x << (32 - n));
}

/* floor(frac(p^(1/root)) * 2^32) for a small prime p, by integer search: the largest x with
   x^root <= p * 2^(32 * root), less the whole part. */
static uint32_t root_frac(unsigned p, int root)
{
    /* x has at most 3 bits of whole part and 32 of fraction; search it bit by bit. The power is
       compared in 128 bits, kept as two 64-bit halves of the product x^2 (and x^3 by one more
       multiplication with a 35-bit number, split in two). */
    uint64_t x = 0;

    for (int bit = 34; bit >= 0; bit--) {
        uint64_t t = x | (1ull << bit);
        /* t < 2^35. t*t < 2^70: hi and lo parts. */
        uint64_t tl = t & 0xFFFFFFFFull, th = t >> 32;
        uint64_t ll = tl * tl, lh = tl * th, hh = th * th;
        uint64_t sq_lo = ll + (lh << 33);
        uint64_t sq_hi = hh + (lh >> 31) + (sq_lo < ll ? 1 : 0);
        bool le;

        if (root == 2) {
            /* compare t^2 with p << 64 */
            le = sq_hi < p || (sq_hi == p && sq_lo == 0);
        } else {
            /* t^3 = sq * t, up to 2^105; compare with p << 96. Split sq into 32-bit limbs. */
            uint64_t limb[4] = { sq_lo & 0xFFFFFFFFull, sq_lo >> 32, sq_hi & 0xFFFFFFFFull, sq_hi >> 32 };
            uint64_t out[6] = { 0 };

            for (int i = 0; i < 4; i++) {
                uint64_t a = limb[i] * tl, b = limb[i] * th;

                out[i] += a & 0xFFFFFFFFull;
                out[i + 1] += (a >> 32) + (b & 0xFFFFFFFFull);
                out[i + 2] += b >> 32;
            }
            for (int i = 0; i < 5; i++) {
                out[i + 1] += out[i] >> 32;
                out[i] &= 0xFFFFFFFFull;
            }
            /* p << 96 has limb 3 = p and noughts elsewhere. */
            le = out[5] == 0 && out[4] == 0 &&
                 (out[3] < p || (out[3] == p && out[2] == 0 && out[1] == 0 && out[0] == 0));
        }
        if (le)
            x = t;
    }
    return (uint32_t)(x & 0xFFFFFFFFull);
}

static uint32_t K[64], H0[8];
static bool tables_made;

static void make_tables(void)
{
    unsigned p = 2;
    int n = 0;

    while (n < 64) {
        bool prime = true;

        for (unsigned d = 2; d * d <= p; d++)
            if (p % d == 0)
                prime = false;
        if (prime) {
            if (n < 8)
                H0[n] = root_frac(p, 2);
            K[n++] = root_frac(p, 3);
        }
        p++;
    }
    tables_made = true;
}

static void block(uint32_t h[8], const uint8_t *b)
{
    uint32_t w[64], v[8];

    for (int i = 0; i < 16; i++)
        w[i] = (uint32_t)b[4 * i] << 24 | (uint32_t)b[4 * i + 1] << 16 | (uint32_t)b[4 * i + 2] << 8 | b[4 * i + 3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);

        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    memcpy(v, h, sizeof v);
    for (int i = 0; i < 64; i++) {
        uint32_t s1 = rotr(v[4], 6) ^ rotr(v[4], 11) ^ rotr(v[4], 25);
        uint32_t ch = (v[4] & v[5]) ^ (~v[4] & v[6]);
        uint32_t t1 = v[7] + s1 + ch + K[i] + w[i];
        uint32_t s0 = rotr(v[0], 2) ^ rotr(v[0], 13) ^ rotr(v[0], 22);
        uint32_t maj = (v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]);
        uint32_t t2 = s0 + maj;

        v[7] = v[6]; v[6] = v[5]; v[5] = v[4]; v[4] = v[3] + t1;
        v[3] = v[2]; v[2] = v[1]; v[1] = v[0]; v[0] = t1 + t2;
    }
    for (int i = 0; i < 8; i++)
        h[i] += v[i];
}

void dc_sha256(const void *bytes, size_t n, char hex[65])
{
    static const char digit[] = "0123456789abcdef";
    const uint8_t *p = bytes;
    uint32_t h[8];
    uint8_t last[128];
    size_t rest = n % 64, tail;
    uint64_t bits = (uint64_t)n * 8;

    if (!tables_made)
        make_tables();
    memcpy(h, H0, sizeof h);
    for (size_t i = 0; i + 64 <= n; i += 64)
        block(h, p + i);
    memset(last, 0, sizeof last);
    if (rest > 0)
        memcpy(last, p + (n - rest), rest);
    last[rest] = 0x80;
    tail = rest < 56 ? 64 : 128;
    for (int i = 0; i < 8; i++)
        last[tail - 1 - (size_t)i] = (uint8_t)(bits >> (8 * i));
    block(h, last);
    if (tail == 128)
        block(h, last + 64);
    for (int i = 0; i < 8; i++)
        for (int j = 0; j < 8; j++)
            hex[i * 8 + j] = digit[(h[i] >> (28 - 4 * j)) & 0xFu];
    hex[64] = '\0';
}
