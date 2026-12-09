/*
 * tests/unit/t_feat_accent.c -- features that read word accent: syl_to_accent of stage E (distance
 * in syllables to the next accented syllable by the language pack's w_accent accent-min row),
 * acc_to_come of stage E (number of accented syllables remaining in the phrase by the same row),
 * and w_accent_prev of stage D (accent of the word owning the preceding segment), on the
 * hand-made stretch of t_utt_fixture.h:
 *   syllables  0 "ba" 1 "ka" (word 0, phrase 0, accent 5, stresses 1 0); 2 "sa" (word 1, phrase 1,
 *              accent -2, stress 2); 3 "a" (word 2, accent 3, stress 0); 4 "tai" (word 3, accent 5,
 *              stress 1);
 *   segments   0 b 1 a | 2 k 3 a | 4 pause | 5 s 6 a | 7 8 pauses | 9 a | 10 t 11 ? 12 a 13 y | 14.
 * The fixture packs are under tests/vectors/feat/packs: accent-min is 3 in core, 1 in low, and
 * omitted in norow.
 */
#include "test.h"
#include "t_feat_common.h"

static clarus_langdata core, low, norow;
static clarus_stretch *S;

#define ED CLARUS_FEAT_EDGE

static void rebuild(void)
{
    static clarus_arena *a;

    if (a != NULL)
        clarus_arena_destroy(a);
    CHECK_EQ(clarus_arena_create(&a, 1 << 12, 1 << 26), 0);
    CHECK_EQ(fx_build(a, &S, CLARUS_CHK_TIMED), 0);
}

static int32_t to_accent(const clarus_langdata *L, uint32_t syl)
{
    int32_t v[CLARUS_FEAT_MAX];
    int i = clarus_feat_index(CLARUS_FS_PITCH, "syl_to_accent");

    CHECK(i >= 0);
    clarus_feat_pitch(L, S, syl, NULL, v);
    return i >= 0 ? v[i] : -99;
}

static int32_t to_come(const clarus_langdata *L, uint32_t syl)
{
    int32_t v[CLARUS_FEAT_MAX];
    int i = clarus_feat_index(CLARUS_FS_PITCH, "acc_to_come");

    CHECK(i >= 0);
    clarus_feat_pitch(L, S, syl, NULL, v);
    return i >= 0 ? v[i] : -99;
}

static int32_t acc_prev(uint32_t seg)
{
    int32_t v[CLARUS_FEAT_MAX];
    int i = clarus_feat_index(CLARUS_FS_DUR, "w_accent_prev");

    CHECK(i >= 0);
    clarus_feat_dur(&core, S, seg, NULL, v);
    return i >= 0 ? v[i] : -99;
}

static void distance(void)
{
    rebuild();
    /* only the primary-stressed syllable of a word at level 3 or above counts, and only inside
       the phrase: "tai" (5) is two after "sa" (-2, secondary stress) and one after "a" (stress 0
       on a word at 3), and nothing is ahead of "ba" in its phrase but an unstressed syllable */
    CHECK_EQ(to_accent(&core, 0), 0);
    CHECK_EQ(to_accent(&core, 1), 0);
    CHECK_EQ(to_accent(&core, 2), 2);
    CHECK_EQ(to_accent(&core, 3), 1);
    CHECK_EQ(to_accent(&core, 4), 0);
    /* the syllable's own stress and level are not asked about: only the ones ahead */
    S->syl[2].stress = 0;
    S->word[1].accent = 7;
    CHECK_EQ(to_accent(&core, 2), 2);
    /* a primary stress on "a" makes it accented at level 3, and a secondary one does not */
    S->syl[3].stress = 1;
    CHECK_EQ(to_accent(&core, 2), 1);
    S->syl[3].stress = 2;
    CHECK_EQ(to_accent(&core, 2), 2);
    /* which levels count is the language's row and not a constant: at level 2 "a" is accented
       where the least is 1 and is not where it is 3 */
    S->syl[3].stress = 1;
    S->word[2].accent = 2;
    CHECK_EQ(to_accent(&core, 2), 2);
    CHECK_EQ(to_accent(&low, 2), 1);
    S->word[2].accent = 0;
    CHECK_EQ(to_accent(&low, 2), 2);
    S->word[2].accent = 1;
    CHECK_EQ(to_accent(&low, 2), 1);
    CHECK_EQ(to_accent(&core, 2), 2);
    /* "tai" itself at level 1 under the nuclear-only reading: not accented at 3 */
    S->word[3].accent = 1;
    CHECK_EQ(to_accent(&core, 3), 0);
    CHECK_EQ(to_accent(&low, 3), 1);
    /* a language that has not said which levels count has the feature not yet, everywhere */
    for (uint32_t y = 0; y < 5; y++)
        CHECK_EQ(to_accent(&norow, y), CLARUS_FEAT_NOTYET_INT);
}

static void count(void)
{
    rebuild();
    /* phrase 1 ("sa a tai") has one accented syllable, "tai"; phrase 0 has none after "ba" */
    CHECK_EQ(to_come(&core, 0), 0);
    CHECK_EQ(to_come(&core, 2), 1);
    CHECK_EQ(to_come(&core, 3), 1);
    CHECK_EQ(to_come(&core, 4), 0);                 /* its own accent is not counted */
    /* a primary stress on "a" (word at 3) makes two still to come from "sa", one from "a" itself */
    S->syl[3].stress = 1;
    CHECK_EQ(to_come(&core, 2), 2);
    CHECK_EQ(to_come(&core, 3), 1);
    /* the language's row decides: at level 2, "a" counts where the least is 1 and not where it is 3 */
    S->word[2].accent = 2;
    CHECK_EQ(to_come(&core, 2), 1);
    CHECK_EQ(to_come(&low, 2), 2);
    /* the next phrase is not counted: "ba" sees nothing in its own phrase however many follow */
    CHECK_EQ(to_come(&low, 0), 0);
    for (uint32_t y = 0; y < 5; y++)
        CHECK_EQ(to_come(&norow, y), CLARUS_FEAT_NOTYET_INT);
}

static void previous(void)
{
    rebuild();
    CHECK_EQ(acc_prev(0), ED);                      /* nothing before the first segment */
    CHECK_EQ(acc_prev(1), 5);                       /* the segment before is in the same word */
    CHECK_EQ(acc_prev(2), 5);
    CHECK_EQ(acc_prev(3), 5);
    CHECK_EQ(acc_prev(4), 5);                       /* a pause: the sound before it is word 0's */
    CHECK_EQ(acc_prev(5), ED);                      /* after a pause */
    CHECK_EQ(acc_prev(6), -2);                      /* word 1, the level a negative one */
    CHECK_EQ(acc_prev(7), -2);
    CHECK_EQ(acc_prev(8), ED);                      /* the segment before is a pause too */
    CHECK_EQ(acc_prev(9), ED);
    CHECK_EQ(acc_prev(10), 3);                      /* the first sound of word 3 after word 2 */
    CHECK_EQ(acc_prev(11), 5);
    CHECK_EQ(acc_prev(13), 5);
    /* it is the word of the segment before and not the segment's own, and it follows the plan */
    S->word[2].accent = 0;
    CHECK_EQ(acc_prev(10), 0);
    S->word[3].accent = 3;
    CHECK_EQ(acc_prev(10), 0);
    CHECK_EQ(acc_prev(11), 3);
    /* a segment the schedule has not reached has no value that the word's progress would hide:
       the word before is realised by the time this one is timed */
    rebuild();
    S->words_realised = 3;
    CHECK_EQ(acc_prev(10), 3);
}

int main(int argc, char **argv)
{
    if (argc < 2 || feat_lang(&core, argv[1], "core") != 0 || feat_lang(&low, argv[1], "low") != 0 ||
        feat_lang(&norow, argv[1], "norow") != 0) {
        fprintf(stderr, "no fixture pack\n");
        return 1;
    }
    distance();
    count();
    previous();
    return clarus_test_end();
}
