/*
 * tests/unit/t_dur_arith.c -- stage D's arithmetic (model/dur_int.h): the speed law and the squeeze
 * of a crowded nucleus. Every expected value is worked out by hand from the rule as dur_int.h
 * states it, in the comment beside the check; none is a duration anyone measured.
 *
 *   speed law   clarus_dur_scale(d, P) is d*P/100 rounded down, so the parts of a sum scaled one by
 *               one can fall short of the sum scaled whole.
 *   squeeze     the pieces p (sum t) are to fit np: first shrunk to t*q/100 where q = 100*np/t,
 *               then to their own sum less m; each shrink to a total s replaces a piece p by
 *               (p*f + 500)/1000 with f = 1000*s/(the list's sum), all in integers.
 */
#include <string.h>

#include "test.h"

#include "model/dur_int.h"

int main(void)
{
    /* 33*272 = 8976 -> 89 and twice that is 178, while 66*272 = 17952 -> 179: rounding down loses
       one in the parts that the whole keeps */
    CHECK_EQ(clarus_dur_scale(33, 272) + clarus_dur_scale(33, 272), 178);
    CHECK_EQ(clarus_dur_scale(66, 272), 179);
    /* 130*272 = 35360 -> 353 */
    CHECK_EQ(clarus_dur_scale(130, 272), 353);
    /* at 100 % a piece is itself; zero stays zero; 460*2 = 920 -> 9 */
    CHECK_EQ(clarus_dur_scale(150, 100), 150);
    CHECK_EQ(clarus_dur_scale(0, 272), 0);
    CHECK_EQ(clarus_dur_scale(460, 2), 9);

    /* {40, 20}, room 48, floor 3: t = 60, q = 100*48/60 = 80, t*q/100 = 48, f = 1000*48/60 = 800,
       so 32500/1000 = 32 and 16500/1000 = 16; their sum 48 less 3 is 45, f = 45000/48 = 937, so
       (32*937 + 500)/1000 = 30 and (16*937 + 500)/1000 = 15 */
    int32_t a[2] = { 40, 20 };
    clarus_dur_squeeze(a, 2, 48, 3);
    CHECK_EQ(a[0], 30);
    CHECK_EQ(a[1], 15);

    /* the same at the slow speed's scale, {108, 54}, room 130: t = 162, q = 13000/162 = 80,
       t*q/100 = 129, f = 129000/162 = 796, so 86 and 43; 129 - 3 = 126, f = 126000/129 = 976, so
       84 and 42 */
    int32_t b[2] = { 108, 54 };
    clarus_dur_squeeze(b, 2, 130, 3);
    CHECK_EQ(b[0], 84);
    CHECK_EQ(b[1], 42);

    /* three pieces, {13, 40, 40}, room 81: t = 93, q = 8100/93 = 87, t*q/100 = 80, f = 80000/93 = 860,
       so 11, 34 and 34; 79 - 3 = 76, f = 76000/79 = 962, so 11, 33 and 33 */
    int32_t c[3] = { 13, 40, 40 };
    clarus_dur_squeeze(c, 3, 81, 3);
    CHECK_EQ(c[0], 11);
    CHECK_EQ(c[1], 33);
    CHECK_EQ(c[2], 33);

    /* An /h/ folded in (model/dur.h): one h and the Finnish pair of h alike; a glottal onset or
       none is not one. A lead waits for its own syllable only at the start of a word. */
    clarus_seg g;
    memset(&g, 0, sizeof g);
    g.word_pos = CLARUS_POS_FIRST;
    g.onset = CLARUS_ONSET_H;
    CHECK(clarus_dur_h_folded(&g) && clarus_dur_lead_waits(&g));
    g.onset = CLARUS_ONSET_HH;
    CHECK(clarus_dur_h_folded(&g) && clarus_dur_lead_waits(&g));
    g.onset = CLARUS_ONSET_GLOTTAL;
    CHECK(!clarus_dur_h_folded(&g) && !clarus_dur_lead_waits(&g));
    g.onset = CLARUS_ONSET_NONE;
    CHECK(!clarus_dur_h_folded(&g));
    g.onset = CLARUS_ONSET_HH;
    g.word_pos = CLARUS_POS_MID;
    CHECK(clarus_dur_h_folded(&g) && !clarus_dur_lead_waits(&g));
    return clarus_test_end();
}
