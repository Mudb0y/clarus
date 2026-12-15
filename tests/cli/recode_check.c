/* tests/cli/recode_check.c -- UTF-8 recoding helper tests driven by t_recode.zig. */
#include "claruscommon.h"

static int bad;

static void expect(const char *what, const char *in, unsigned lang, const char *want, size_t wantlen)
{
    char *out = clarus_recode(in, strlen(in), lang);
    if (out == NULL || memcmp(out, want, wantlen) != 0 || out[wantlen] != '\0') {
        printf("%s: wrong\n", what);
        bad = 1;
    }
    free(out);
}

int main(void)
{
    /* every Windows-1252 character with a UTF-8 form: its encoding converts to its byte */
    static const unsigned short hi[32] = {
        0x20AC, 0, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039,
        0x0152, 0, 0x017D, 0, 0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC,
        0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178 };
    for (int b = 0x20; b < 0x100; b++) {
        unsigned cp = b;
        char in[4], want[2];
        int n;
        if (b >= 0x7F && b < 0xA0) {
            if (b < 0x80 || hi[b - 0x80] == 0) continue;
            cp = hi[b - 0x80];
        }
        n = cp < 0x80 ? (in[0] = (char)cp, 1)
          : cp < 0x800 ? (in[0] = (char)(0xC0 | cp >> 6), in[1] = (char)(0x80 | (cp & 0x3F)), 2)
          : (in[0] = (char)(0xE0 | cp >> 12), in[1] = (char)(0x80 | ((cp >> 6) & 0x3F)), in[2] = (char)(0x80 | (cp & 0x3F)), 3);
        in[n] = '\0';
        want[0] = (char)b; want[1] = '\0';
        expect("a Windows-1252 character", in, 0x00010000u, want, 1);
    }
    /* the languages that read Windows-1252, and those that do not */
    expect("German", "\xC3\xBC", 0x00040000u, "\xFC", 1);
    expect("Finnish", "\xC3\xA4", 0x00090000u, "\xE4", 1);
    expect("Polish stays UTF-8", "\xC5\x82", 0x00110000u, "\xC5\x82", 2);
    expect("Japanese stays as given", "\xC3\xBC", 0x00080000u, "\xC3\xBC", 2);
    /* not well-formed, or unreadable by the language: the whole text as it was */
    expect("overlong", "a\xC0\xAF", 0x00010000u, "a\xC0\xAF", 3);
    expect("surrogate", "a\xED\xA0\x80", 0x00010000u, "a\xED\xA0\x80", 4);
    expect("beyond 10FFFF", "a\xF4\x90\x80\x80", 0x00010000u, "a\xF4\x90\x80\x80", 5);
    expect("truncated", "a\xE2\x82", 0x00010000u, "a\xE2\x82", 3);
    expect("lone continuation", "a\x80", 0x00010000u, "a\x80", 2);
    expect("a character beyond the page", "\xC3\xA9\xE6\x97\xA5", 0x00010000u, "\xC3\xA9\xE6\x97\xA5", 5);
    expect("C1 control", "\xC2\x85", 0x00010000u, "\xC2\x85", 2);
    expect("ascii", "plain text", 0x00010000u, "plain text", 10);
    expect("empty", "", 0x00010000u, "", 0);
    return bad;
}
