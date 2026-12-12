/*
 * base/utf8.h -- reading UTF-8 one scalar at a time.
 *
 * Layer 0. No state; header only.
 */
#ifndef CLARUS_UTF8_H
#define CLARUS_UTF8_H

#include <stddef.h>
#include <stdint.h>

/*
 * The scalar that starts s[0..n) (n > 0) into *cp, and how many bytes it takes. A sequence that
 * is not well-formed UTF-8 (RFC 3629: no overlongs, no surrogates, nothing above U+10FFFF) gives
 * U+FFFD for its maximal ill-formed prefix, one byte or more, as the Unicode standard recommends,
 * so that a reader always advances.
 */
static inline size_t clarus_utf8_next(const uint8_t *s, size_t n, uint32_t *cp)
{
    uint8_t b = s[0];
    uint32_t c;
    size_t len, i;
    uint8_t lo = 0x80, hi = 0xBF;

    if (b < 0x80) {
        *cp = b;
        return 1;
    }
    if (b >= 0xC2 && b <= 0xDF) {
        len = 2;
        c = b & 0x1Fu;
    } else if (b >= 0xE0 && b <= 0xEF) {
        len = 3;
        c = b & 0x0Fu;
        if (b == 0xE0)
            lo = 0xA0;
        else if (b == 0xED)
            hi = 0x9F;
    } else if (b >= 0xF0 && b <= 0xF4) {
        len = 4;
        c = b & 0x07u;
        if (b == 0xF0)
            lo = 0x90;
        else if (b == 0xF4)
            hi = 0x8F;
    } else {
        *cp = 0xFFFDu;
        return 1;
    }
    for (i = 1; i < len; i++) {
        if (i >= n || s[i] < lo || s[i] > hi) {
            *cp = 0xFFFDu;
            return i;
        }
        c = c << 6 | (s[i] & 0x3Fu);
        lo = 0x80;
        hi = 0xBF;
    }
    *cp = c;
    return len;
}

#endif /* CLARUS_UTF8_H */
