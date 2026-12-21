/* The same word group as tests/vectors/pack/t_cue_source.zig. */
#include "test.h"
#include "text/cues.h"

int main(void)
{
    static const uint8_t group[] = {
        5, 13, 0, 14, 0, 18, 0, 22, 0, 22, 0, 26, 0,
        8,                       /* a */
        8, 128, 17, 64,          /* ab, be */
        8, 52, 211, 222,         /* a'z, zoo */
        12, 32, 194, 128         /* apple */
    };
    static const char *const hits[] = { "a", "ab", "be", "a'z", "zoo", "apple" };
    static const char *const misses[] = {
        "", "'", "b", "aa", "ad", "zz", "a'y", "Zoo", "b3", "appl", "appla", "apples"
    };
    for (size_t i = 0; i < CLARUS_COUNT(hits); i++)
        CHECK(clarus_cue_has((const uint8_t *)hits[i], strlen(hits[i]), group));
    for (size_t i = 0; i < CLARUS_COUNT(misses); i++)
        CHECK(!clarus_cue_has((const uint8_t *)misses[i], strlen(misses[i]), group));
    CHECK(clarus_cue_has((const uint8_t *)"apple!", 5, group));
    CHECK(!clarus_cue_has((const uint8_t *)"a\0z", 3, group));
    CHECK(!clarus_cue_has((const uint8_t *)"a\xFFz", 3, group));

    /* The longest supported word fills the entire key buffer. */
    uint8_t long_group[1 + 2 * (CLARUS_CUE_LIMIT + 1) + CLARUS_CUE_BYTES] = { CLARUS_CUE_LIMIT };
    uint8_t spelling[CLARUS_CUE_LIMIT + 1];
    size_t start = sizeof long_group - CLARUS_CUE_BYTES;
    for (size_t i = 1; i < start; i += 2)
        long_group[i] = (uint8_t)start;
    long_group[start - 2] = (uint8_t)sizeof long_group;
    memset(spelling, 'z', sizeof spelling);
    CHECK(clarus_cue_key(spelling, CLARUS_CUE_LIMIT, long_group + start));
    CHECK(clarus_cue_has(spelling, CLARUS_CUE_LIMIT, long_group));
    CHECK(!clarus_cue_has(spelling, CLARUS_CUE_LIMIT + 1, long_group));
    return clarus_test_end();
}
