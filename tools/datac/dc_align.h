/*
 * tools/datac/dc_align.h -- align dictionary phones with English spellings.
 * This only chooses a lossless representation. The text reader does not
 * guess pronunciations from this table. It always gets the original phones.
 */
#ifndef CLARUS_DC_ALIGN_H
#define CLARUS_DC_ALIGN_H

#include <string.h>
#include "pack/lex_letters.h"

/* In order of preference. For a digraph prefer to associate the sound
   with the first letter. The second may be silent. */
static const char *const letter_sounds[LX_LETTERS] = {
    "", "AxaceEIYHWX", "bp", "ksCS", "dtJ", "ExieIXRAY", "fv", "gJGfZ",
    "hSTC", "IXiYxyeR", "JhyZ", "k", "lL", "mM", "nGN", "oaHcuxOWUXR",
    "pf", "k", "rR", "szSZ", "tSTDC", "HxUuyXoR", "vf", "wWu", "kszS",
    "iyIXYe", "zsZ"
};

static const char *digraph_sounds(uint8_t c, uint8_t next)
{
    static const struct { char pair[3], sounds[5]; } pairs[] = {
        { "ch", "CkS" }, { "sh", "S" }, { "th", "TDt" }, { "ph", "f" },
        { "wh", "w" }, { "gh", "gf" }, { "ck", "k" }, { "ng", "Gn" },
        { "ou", "WHuU" }, { "oo", "uU" }, { "au", "ca" }, { "ai", "e" },
        { "oi", "O" }, { "ow", "oW" }, { "ee", "i" }, { "oa", "o" },
        { "ea", "iE" }, { "oy", "O" }, { "aw", "c" }, { "ay", "e" },
        { "ey", "ie" }
    };
    for (unsigned i = 0; i < sizeof pairs / sizeof *pairs; i++)
        if (pairs[i].pair[0] == c && pairs[i].pair[1] == next)
            return pairs[i].sounds;
    return "";
}

static bool two_sounds(uint8_t c, unsigned left, unsigned right)
{
    static const char pairs[][4] = {
        "xks", "xgz", "xkS", "uyu", "uyw", "uyx", "uyU", "uyX", "exR",
        "exl", "exn", "exm", "iyx", "iyi", "iie", "axy", "owx", "owH",
        "wwx", "lxl", "mxm", "nxn"
    };
    for (unsigned i = 0; i < sizeof pairs / sizeof *pairs; i++)
        if (pairs[i][0] == c && pairs[i][1] == (int)left && pairs[i][2] == (int)right)
            return true;
    return false;
}

static void prefer_sounds(uint8_t *cost, const char *phones)
{
    for (unsigned i = 0; phones[i]; i++) {
        unsigned score = i < 7 ? i + 1 : 7;
        unsigned p = (unsigned char)phones[i];
        if (cost[p] > score)
            cost[p] = (uint8_t)score;
    }
}

typedef struct letter_part {
    uint8_t n, phone[2];
} letter_part;

/* Minimum total cost over all partitions into zero, one or two
   consecutive phones per letter. Stress markers travel with the
   phones throughout. Long abbreviations are literal exceptions. */
static bool align_phones(const uint8_t *word, unsigned n, const uint8_t *packed, unsigned len,
                         letter_part parts[LX_GRAPHEMES])
{
    unsigned prev[CLARUS_LX_PHONES + 1] = { 0 };
    uint8_t take[LX_GRAPHEMES][CLARUS_LX_PHONES + 1], sound[CLARUS_LX_PHONES];
    if (len > 2 * n)
        return false;
    for (unsigned i = 0; i < len; i++) {
        prev[i + 1] = 10000;
        sound[i] = (uint8_t)(64 + (packed[i] & 63u));
    }
    for (unsigned i = 0; i < n; i++) {
        uint8_t c = word[i], cost[128];
        unsigned silent = c == '\'' ? 0 : strchr("ehiuway", c) ? 10 : 20;
        if (i && (word[i - 1] == c || *digraph_sounds(word[i - 1], c)))
            silent = 2;
        if (c == 'e' && i + 1 == n)
            silent = 1;
        memset(cost, 70, sizeof cost);
        if (strchr("aeiouy", c))
            for (const char *v = "aAceEiIXHRxWOYUuo"; *v; v++)
                cost[(unsigned char)*v] = 20;
        prefer_sounds(cost, letter_sounds[clarus_letter(c)]);
        if (i + 1 < n)
            prefer_sounds(cost, digraph_sounds(c, word[i + 1]));

        /* Descending order keeps the previous row intact at j-1 and j-2. */
        for (unsigned j = len; j; j--) {
            unsigned one = cost[sound[j - 1]], best = prev[j] + silent;
            take[i][j] = 0;
            if (prev[j - 1] + one < best) {
                best = prev[j - 1] + one;
                take[i][j] = 1;
            }
            if (j >= 2) {
                unsigned other = cost[sound[j - 2]];
                unsigned two = two_sounds(c, sound[j - 2], sound[j - 1])
                             ? 4 : 57 + (one < other ? one : other);
                if (prev[j - 2] + two < best) {
                    best = prev[j - 2] + two;
                    take[i][j] = 2;
                }
            }
            prev[j] = best;
        }
        take[i][0] = 0;
        prev[0] += silent;
    }

    memset(parts, 0, n * sizeof *parts);
    while (n) {
        n--;
        unsigned used = take[n][len];
        len -= used;
        parts[n].n = (uint8_t)used;
        memcpy(parts[n].phone, packed + len, used);
    }
    return len == 0;
}

#endif
