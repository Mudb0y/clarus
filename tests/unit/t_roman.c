/* Compare the reader with an independent greedy writer for every numeral. */
#include <string.h>

#include "test.h"
#include "text/roman.h"

static size_t write_roman(unsigned value, uint8_t *s)
{
    static const struct { unsigned value; const char *letters; } parts[] = {
        { 1000, "M" }, { 900, "CM" }, { 500, "D" }, { 400, "CD" }, { 100, "C" },
        { 90, "XC" }, { 50, "L" }, { 40, "XL" }, { 10, "X" }, { 9, "IX" },
        { 5, "V" }, { 4, "IV" }, { 1, "I" }
    };
    size_t n = 0;

    for (size_t i = 0; i < sizeof parts / sizeof *parts; i++) {
        while (value >= parts[i].value) {
            size_t len = strlen(parts[i].letters);
            memcpy(s + n, parts[i].letters, len);
            n += len;
            value -= parts[i].value;
        }
    }
    return n;
}

int main(void)
{
    uint8_t word[16], canonical[16];

    for (unsigned v = 1; v <= 3999; v++) {
        size_t n = write_roman(v, word);
        CHECK_EQ(clarus_roman(word, n), v);
        word[n] = 0;
        CHECK_EQ(clarus_roman(word, n + 1), 0);
    }
    /* Every string of one to five Roman letters that parses must be
       the canonical spelling. Include repeated fives and bad subtractions. */
    unsigned limit = 1;
    for (size_t n = 1; n <= 5; n++) {
        limit *= 7;
        for (unsigned k = 0; k < limit; k++) {
            unsigned x = k;
            for (size_t j = 0; j < n; j++) {
                word[j] = (uint8_t)"IVXLCDM"[x % 7];
                x /= 7;
            }
            unsigned v = clarus_roman(word, n);
            CHECK(v <= 3999);
            if (v && v <= 3999)
                CHECK(write_roman(v, canonical) == n && !memcmp(word, canonical, n));
        }
    }
    CHECK_EQ(clarus_roman(word, 0), 0);
    CHECK_EQ(clarus_roman((const uint8_t *)"xi", 2), 0);
    CHECK_EQ(clarus_roman((const uint8_t *)"XvI", 3), 0);
    return clarus_test_end();
}
