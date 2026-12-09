/*
 * tests/unit/t_feat_wclass.c -- the pitch feature w_class (model/feat_list.h, CLARUS_FL_PITCH): the
 * class our text analysis gave the syllable's word (utt/utt.h clarus_word.wclass), on the hand-made
 * stretch of t_utt_fixture.h.
 *
 * The expected numbers follow from the fixture's tables and nothing else: syllables 0 and 1 are
 * word 0's, syllable 2 word 1's, syllable 3 word 2's and syllable 4 word 3's. A stretch whose
 * words nobody classed reads as all content words: a constant, which keeps every model that does
 * not read the feature as it was, and the class a plan read from a file without classes gets.
 */
#include "test.h"
#include "t_feat_common.h"

static clarus_langdata L;
static clarus_stretch *S;

static int32_t pit(const char *name, uint32_t syl)
{
    int32_t v[CLARUS_FEAT_MAX];
    int i = clarus_feat_index(CLARUS_FS_PITCH, name);

    CHECK(i >= 0);
    clarus_feat_pitch(&L, S, syl, NULL, v);
    return i >= 0 ? v[i] : -99;
}

static void rebuild(void)
{
    static clarus_arena *a;

    if (a != NULL)
        clarus_arena_destroy(a);
    CHECK_EQ(clarus_arena_create(&a, 1 << 12, 1 << 26), 0);
    CHECK_EQ(fx_build(a, &S, CLARUS_CHK_TIMED), 0);
}

static void classes(void)
{
    rebuild();
    for (uint32_t y = 0; y < 5; y++)            /* nobody classed the words */
        CHECK_EQ(pit("w_class", y), CLARUS_WC_CONTENT);
    S->word[0].wclass = CLARUS_WC_VERB;
    S->word[1].wclass = CLARUS_WC_FUNCTION;
    S->word[3].wclass = CLARUS_WC_CONTENT;
    CHECK_EQ(pit("w_class", 0), CLARUS_WC_VERB);   /* both syllables of word 0 */
    CHECK_EQ(pit("w_class", 1), CLARUS_WC_VERB);
    CHECK_EQ(pit("w_class", 2), CLARUS_WC_FUNCTION);
    CHECK_EQ(pit("w_class", 3), CLARUS_WC_CONTENT); /* word 2 left alone: read as content */
    CHECK_EQ(pit("w_class", 4), CLARUS_WC_CONTENT);
    /* the order a model cuts with one threshold: none, function, content, verb */
    CHECK(CLARUS_WC_NONE < CLARUS_WC_FUNCTION && CLARUS_WC_FUNCTION < CLARUS_WC_CONTENT &&
          CLARUS_WC_CONTENT < CLARUS_WC_VERB);
}

int main(int argc, char **argv)
{
    if (argc < 2 || feat_lang(&L, argv[1], "core") != 0) {
        fprintf(stderr, "no fixture pack\n");
        return 1;
    }
    classes();
    return clarus_test_end();
}
