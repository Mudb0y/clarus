/* Read each decimal place once, from thousands to units. */
#include "text/roman.h"

unsigned clarus_roman(const uint8_t *s, size_t n)
{
    static const struct { uint8_t one, five, ten, unit; } places[] = {
        { 'C', 'D', 'M', 100 },
        { 'X', 'L', 'C',  10 },
        { 'I', 'V', 'X',   1 }
    };
    size_t i = 0;
    unsigned value = 0;

    /* MMMDCCCLXXXVIII is the longest standard spelling. */
    if (!n || n > 15)
        return 0;
    while (i < n && i < 3 && s[i] == 'M')
        i++;
    value = 1000u * (unsigned)i;
    for (size_t p = 0; p < sizeof places / sizeof *places && i < n; p++) {
        unsigned one = places[p].one, five = places[p].five, ten = places[p].ten;
        unsigned digit = 0;

        /* Either IV or IX, or an optional V followed by up to three I's.
           The same rule with other letters handles tens and hundreds. */
        if (s[i] == one && i + 1 < n && (s[i + 1] == five || s[i + 1] == ten)) {
            digit = s[i + 1] == five ? 4u : 9u;
            i += 2;
        } else {
            if (s[i] == five) {
                i++;
                digit = 5;
            }
            for (unsigned j = 0; j < 3 && i < n && s[i] == one; j++) {
                digit++;
                i++;
            }
        }
        value += digit * places[p].unit;
    }
    return i == n ? value : 0;
}
