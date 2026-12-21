/* Look up a spelling in a generated word group. */
#include <string.h>

#include "text/cues.h"

bool clarus_cue_has(const uint8_t *s, size_t n, const uint8_t *table)
{
    uint8_t key[CLARUS_CUE_BYTES];

    if (!n || n > table[0] || n > CLARUS_CUE_LIMIT)
        return false;
    /* Offsets in the length directory include the header. Each bucket
       has a constant stride and needs no per-word offsets or pointers. */
    const uint8_t *p = table + 1 + (n - 1) * 2;
    unsigned start = p[0] | ((unsigned)p[1] << 8);
    unsigned end = p[2] | ((unsigned)p[3] << 8);
    if (start == end || !clarus_cue_key(s, n, key))
        return false;
    unsigned width = ((unsigned)n * 5u + 7u) / 8u;
    unsigned lo = 0, hi = (end - start) / width;
    while (lo < hi) {
        unsigned mid = lo + (hi - lo) / 2;
        int order = memcmp(key, table + start + mid * width, width);
        if (!order)
            return true;
        if (order < 0)
            hi = mid;
        else
            lo = mid + 1;
    }
    return false;
}
