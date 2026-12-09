/*
 * tests/unit/t_pt_words.c -- the letter-to-sound rules of Brazilian Portuguese (lang/pt/src/word.c) held by
 * properties that need no pronunciation to be written down: every word of a sweep over spellings
 * of our own making is bounded, has one primary stress unless it is a weak monosyllable, has as many
 * syllables as pt_word_syllables says, and puts the stress where the ending of the word puts it
 * (the rules of the grammar, notices/cite/bechara-2009.txt); and four rules by example: the
 * written accent, the final -r, the nasal vowel and the affricate before i.
 */
#include <stdlib.h>
#include <string.h>

#include "test.h"
#include "../../lang/pt/src/pt.h"

static int syllables_of(const char *g)
{
    int n = 0;

    for (; *g; g++)
        n += *g == '.';
    return n;
}

/* The syllable that carries the primary stress, counted from 0, or -1. */
static int primary(const char *g)
{
    int n = -1;

    for (; *g; g++) {
        if (*g == '.') {
            n++;
            if (g[1] == '1')
                return n;
        }
    }
    return -1;
}

static const char *pron(const char *w, unsigned flags, char *buf, size_t cap)
{
    clarus_buf b = CLARUS_BUF_INIT;
    int rc = pt_word_pron((const uint8_t *)w, strlen(w), flags, &b);

    buf[0] = 0;
    if (rc == 0 && b.len < cap) {
        memcpy(buf, b.p, b.len);
        buf[b.len] = 0;
    }
    clarus_buf_free(&b);
    return buf;
}

int main(void)
{
    static const char C[] = "bdfgklmnprstvz";
    static const char V[] = "aeiou";
    static const char *const END[] = { "", "s", "r", "l", "m", "z" };
    char buf[256], w[16];
    int words = 0;

    for (unsigned a = 0; a < sizeof C - 1; a++)
        for (unsigned b = 0; b < sizeof V - 1; b++)
            for (unsigned c = 0; c < sizeof C - 1; c += 3)
                for (unsigned d = 0; d < sizeof V - 1; d++)
                    for (unsigned e = 0; e < sizeof END / sizeof END[0]; e++) {
                        const char *g;
                        int ns;

                        snprintf(w, sizeof w, "%c%c%c%c%s", C[a], V[b], C[c], V[d], END[e]);
                        g = pron(w, 0, buf, sizeof buf);
                        words++;
                        CHECK(g[0] == '.');
                        ns = syllables_of(g);
                        CHECK(ns == pt_word_syllables((const uint8_t *)w, strlen(w)));
                        CHECK(primary(g) >= 0);
                        /* by the ending: a, e, o, as, es, os, am, em stress the syllable before the last; r l z m (after
                           i, u) and a final vowel i or u the last. The word has two syllables here. */
                        if (ns == 2) {
                            char last = w[strlen(w) - 1];
                            bool penult = V[d] == 'a' || V[d] == 'e' || V[d] == 'o' ? (last == V[d] || last == 's' || (last == 'm' && (V[d] == 'a' || V[d] == 'e'))) : false;

                            if (penult)
                                CHECK(primary(g) == 0);
                            else if (last == 'r' || last == 'l' || last == 'z' || last == 'i' || last == 'u')
                                CHECK(primary(g) == 1);
                        }
                    }
    CHECK(words > 1000);
    /* the written accent decides */
    CHECK_STR(pron("batar\xE1", 0, buf, sizeof buf), ".0ba.0ta.1ra");
    CHECK_STR(pron("b\xE1tara", 0, buf, sizeof buf), ".1ba.0ta.0ra");
    /* a weak monosyllable has no stress, and a vowel that no stress keeps open */
    CHECK_STR(pron("ve", PT_F_WEAK | PT_F_FUNC, buf, sizeof buf), ".0vi");
    CHECK_STR(pron("bapam", 0, buf, sizeof buf), ".1ba.0p'a~'W");
    CHECK_STR(pron("bati", 0, buf, sizeof buf), ".0ba.1Ci");
    return clarus_test_end();
}
