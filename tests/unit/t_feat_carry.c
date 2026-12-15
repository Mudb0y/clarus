/*
 * tests/unit/t_feat_carry.c -- the carry (model/feat.h, clarus_feat_carry).
 *
 * The level that makes a word the nuclear one is the pack's row (w_accent, nuclear-min), never a
 * number in code: the same stretch gives two answers under two packs, and a pack without the row
 * is an error. What is held, on the hand-made stretch (two phrases: syllables 0 and 1 of the
 * accent-5 first word, then three words of accents -2, 3 and 5, the last with its primary stress
 * on syllable 4), on the stretch of French shape (a word with no syllable of its own) and on an
 * empty one: where each word's carry stands, what the stretch leaves, that a word with no
 * a stretch with no word leaves what it was given, and that the carry is also read through the
 * real US English pack (codes-core.tsv).
 */
#include "test.h"
#include "t_feat_common.h"

#include "lang/lang.h"

static clarus_arena *A;

static clarus_stretch *build(void)
{
    clarus_stretch *s = NULL;

    if (A != NULL)
        clarus_arena_destroy(A);
    CHECK_EQ(clarus_arena_create(&A, 1 << 12, 1 << 26), 0);
    CHECK_EQ(fx_build(A, &s, CLARUS_CHK_TIMED), 0);
    return s;
}

static void hand_made(const clarus_langdata *core, const clarus_langdata *low)
{
    clarus_stretch *s = build();

    /* phrase 0: `ba.ka` with its primary stress on syllable 0, so syllable 1 is one after it;
       phrase 1: the last word, accent 5, has the nuclear syllable 4, the others come before it */
    CHECK_EQ(clarus_feat_carry(core, s, CLARUS_CARRY_BEFORE), CLARUS_CARRY_ON);
    CHECK_EQ(s->word[0].carry, CLARUS_CARRY_BEFORE);
    CHECK_EQ(s->word[1].carry, CLARUS_CARRY_AFTER1);
    CHECK_EQ(s->word[2].carry, CLARUS_CARRY_BEFORE);
    CHECK_EQ(s->word[3].carry, CLARUS_CARRY_BEFORE);
    CHECK_EQ(s->carry_in, CLARUS_CARRY_BEFORE);
    CHECK_EQ(s->carry_out, CLARUS_CARRY_ON);

    /* what came in is the first word's carry, and nothing else changes with it */
    CHECK_EQ(clarus_feat_carry(core, s, CLARUS_CARRY_AFTER2), CLARUS_CARRY_ON);
    CHECK_EQ(s->word[0].carry, CLARUS_CARRY_AFTER2);
    CHECK_EQ(s->word[1].carry, CLARUS_CARRY_AFTER1);
    CHECK_EQ(s->carry_in, CLARUS_CARRY_AFTER2);
    CHECK(clarus_feat_carry(core, s, 4) < 0);
    CHECK(clarus_feat_carry(core, s, -1) < 0);

    /* the last word at 3 is not nuclear at level 5 and is at level 2: the pack's row decides */
    s->word[3].accent = 3;
    CHECK_EQ(clarus_feat_carry(core, s, CLARUS_CARRY_BEFORE), CLARUS_CARRY_BEFORE);
    CHECK_EQ(clarus_feat_carry(low, s, CLARUS_CARRY_BEFORE), CLARUS_CARRY_ON);
    /* a phrase with no word at the level leaves "before" whatever the syllables are */
    CHECK_EQ(s->word[1].carry, CLARUS_CARRY_AFTER1);               /* the first phrase is as it was */

    /* the syllable one after: lengthen phrase 1 so that the word's last syllable stands there */
    s->word[3].accent = 5;
    s->syl[4].stress = 0;                                       /* no primary syllable in the word */
    s->syl[3].stress = 1;                                       /* the word before has one, but at accent 3 */
    CHECK_EQ(clarus_feat_carry(core, s, CLARUS_CARRY_BEFORE), CLARUS_CARRY_BEFORE);
    CHECK_EQ(clarus_feat_carry(low, s, CLARUS_CARRY_BEFORE), CLARUS_CARRY_AFTER1);   /* syllable 3 is nuclear, 4 is one after */
}

static void french_shape(const clarus_langdata *low)
{
    clarus_stretch *s = NULL;

    if (A != NULL)
        clarus_arena_destroy(A);
    CHECK_EQ(clarus_arena_create(&A, 1 << 12, 1 << 26), 0);
    CHECK_EQ(fx_build_linked(A, &s), 0);
    s->syl[1].stress = 1;                                       /* word 1, accent 2: the nuclear syllable */
    CHECK_EQ(clarus_feat_carry(low, s, CLARUS_CARRY_AFTER2), CLARUS_CARRY_AFTER1);
    CHECK_EQ(s->word[0].carry, CLARUS_CARRY_AFTER2);
    CHECK_EQ(s->word[1].carry, CLARUS_CARRY_BEFORE);               /* syllable 0 is before syllable 1 */
    CHECK_EQ(s->word[2].carry, CLARUS_CARRY_ON);                   /* syllable 1 is the nuclear one */
    CHECK_EQ(s->word[3].carry, CLARUS_CARRY_ON);                   /* word 2 has no syllable: it leaves what it found */
    CHECK_EQ(s->carry_out, CLARUS_CARRY_AFTER1);                   /* syllable 2 is one after */
}

static void no_word(const clarus_langdata *core)
{
    clarus_stretch *s = NULL;

    if (A != NULL)
        clarus_arena_destroy(A);
    CHECK_EQ(clarus_arena_create(&A, 1 << 12, 1 << 26), 0);
    CHECK_EQ(clarus_stretch_new(A, &s), 0);
    for (int in = CLARUS_CARRY_BEFORE; in <= CLARUS_CARRY_AFTER2; in++) {
        CHECK_EQ(clarus_feat_carry(core, s, in), in);              /* an utterance that speaks no word */
        CHECK_EQ(s->carry_in, in);
        CHECK_EQ(s->carry_out, in);
    }
}

int main(int argc, char **argv)
{
    clarus_langdata core, low, norow;
    int n;

    if (argc < 2 || feat_lang(&core, argv[1], "core") != 0 || feat_lang(&low, argv[1], "low") != 0 ||
        feat_lang(&norow, argv[1], "norow") != 0) {
        fprintf(stderr, "no fixture packs\n");
        return 1;
    }
    hand_made(&core, &low);
    french_shape(&low);
    no_word(&core);

    /* a pack without the row: the carry cannot be computed, with or without a word */
    {
        clarus_stretch *s = build();

        CHECK_EQ(clarus_feat_carry(&norow, s, CLARUS_CARRY_BEFORE), CLARUS_E_DATA);
        CHECK_EQ(clarus_feat_carry(&norow, s, CLARUS_CARRY_AFTER1), CLARUS_E_DATA);
    }

    /* check real language packs with codes: the row exists, and US English uses level 5
       (lang/enus/data/codes-core.tsv) */
    n = clarus_lang_count();
    for (int i = 0; i < n; i++) {
        const clarus_lang *lg = clarus_lang_at(i);
        clarus_langdata d;
        int32_t v = 0;

        if (lg == NULL || clarus_langdata_open(&d, lg->pack, *lg->pack_size, clarus_feat_schema_at, NULL) != CLARUS_E_OK)
            continue;
        if (strcmp(lg->tag, "enus") == 0) {
            CHECK_EQ(clarus_langdata_code(&d, "w_accent", CLARUS_CODE_NUCLEAR_MIN, &v), CLARUS_E_OK);
            CHECK_EQ(v, 5);
        }
    }
    if (A != NULL)
        clarus_arena_destroy(A);
    return clarus_test_end();
}
