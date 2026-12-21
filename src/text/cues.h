/* Five-bit spelling keys for word groups compiled by gen_cues. */
#ifndef CLARUS_TEXT_CUES_H
#define CLARUS_TEXT_CUES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { CLARUS_CUE_LIMIT = 64, CLARUS_CUE_BYTES = (CLARUS_CUE_LIMIT * 5 + 7) / 8 };

/* The caller supplies 1..64 bytes. Most significant bits come first,
   preserving lexical order within each word length. */
static inline bool clarus_cue_key(const uint8_t *s, size_t n, uint8_t *out)
{
    uint32_t bits = 0;
    unsigned used = 0;

    for (size_t i = 0; i < n; i++) {
        unsigned c = s[i];
        if (c >= 'a' && c <= 'z')
            c = c - 'a' + 1u;
        else if (c == '\'')
            c = 0;
        else
            return false;
        bits = (bits << 5) | c;
        used += 5;
        if (used >= 8) {
            used -= 8;
            *out++ = (uint8_t)(bits >> used);
        }
    }
    if (used)
        *out = (uint8_t)(bits << (8 - used));
    return true;
}

/* table is a compiled constant, never caller-provided data. */
bool clarus_cue_has(const uint8_t *s, size_t n, const uint8_t *table);

#endif
