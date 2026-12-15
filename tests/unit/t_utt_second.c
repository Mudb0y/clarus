/*
 * tests/unit/t_utt_second.c -- a syllable may hold a second vowel as the second half of its
 * nucleus, and only that: pack/schema.h THE RULE OF THE NUCLEUS, held by clarus_stretch_check.
 *
 * British English writes its centring diphthongs as two vowel symbols in one syllable, both
 * flagged as nuclei. A toy inventory with an extra vowel (`t_utt_second.h`) toggles CLARUS_PHF_SECOND
 * to test acceptance when flagged and refusal when unflagged. Every phone sequence below is
 * derived from the fixture's first syllable, regrouped.
 */
#include "test.h"
#include "t_utt_second.h"

#include "base/arena.h"
#include "utt/utt.h"

enum { A = FX_PH_A, B = FX_PH_B, K = FX_PH_K, X = SX_PH_X };

/* The sequences, whether the language that flags `x` second takes each, and whether the one that
   does not flag it does. */
static const struct {
    int      n;
    uint16_t ph[3];
    bool     with_second, without;
    const char *what;
} cases[] = {
    { 2, { A, X },    true,  false, "a vowel and the second half: a centring diphthong" },
    { 3, { B, A, X }, true,  false, "the same after a consonant" },
    { 3, { A, X, K }, true,  false, "and before one (a coda)" },
    { 2, { B, X },    true,  true,  "the second half after a consonant is a nucleus of its own: one" },
    { 2, { X, X },    true,  false, "the second half is a vowel too: it may follow a nucleus that is itself one" },
    { 3, { A, X, X }, false, false, "a third vowel is a second nucleus" },
    { 2, { X, A },    false, false, "a vowel after the second half is a second nucleus" },
    { 2, { A, A },    false, false, "a second vowel that is not the second half is a second nucleus" },
    { 3, { A, K, X }, false, false, "the second half across a consonant is a second nucleus" },
    { 3, { A, A, X }, false, false, "two nuclei and then the second half are two nuclei" },
    { 2, { B, K },    false, false, "no vowel at all is no nucleus" }
};

int main(void)
{
    clarus_arena *a = NULL;
    int rc = clarus_arena_create(&a, 1 << 16, 1 << 24);
    SKIP_IF_NOSYS(rc, "base/arena.c");
    CHECK_EQ(rc, CLARUS_E_OK);
    if (rc != CLARUS_E_OK)
        return clarus_test_end();

    for (int pass = 0; pass < 2; pass++) {
        const bool second = pass == 0;
        const clarus_inventory inv = sx_inventory(second);

        for (size_t i = 0; i < CLARUS_COUNT(cases); i++) {
            const char *where = NULL;
            clarus_stretch *s = NULL;
            bool want = second ? cases[i].with_second : cases[i].without;

            clarus_arena_reset(a);
            CHECK_EQ(fx_build(a, &s, CLARUS_CHK_TIMED), CLARUS_E_OK);
            sx_regroup(s, cases[i].n, cases[i].ph);
            for (int level = CLARUS_CHK_TEXT; level <= CLARUS_CHK_TIMED; level++) {
                rc = clarus_stretch_check(&inv, s, level, &where);
                if ((rc == CLARUS_E_OK) != want)
                    fprintf(stderr, "case %zu (%s), %s: rc %d at level %d\n", i, cases[i].what,
                            second ? "x flagged second" : "x not flagged", rc, level);
                CHECK_EQ(rc, want ? CLARUS_E_OK : CLARUS_E_INTERNAL);
                if (!want)
                    CHECK_STR(where, "a syllable has not one nucleus");
            }
        }
    }

    /* the language's own flag is what decides: the same phones in the inventory of the fixture
       itself, which has no such vowel and no such flag, are as before */
    {
        const clarus_inventory inv = fx_inventory();
        const char *where = NULL;
        clarus_stretch *s = NULL;

        clarus_arena_reset(a);
        CHECK_EQ(fx_build(a, &s, CLARUS_CHK_TEXT), CLARUS_E_OK);
        CHECK_EQ(clarus_stretch_check(&inv, s, CLARUS_CHK_TEXT, &where), CLARUS_E_OK);
        s->phone[0].ph = FX_PH_A;                       /* a, a: two nuclei */
        CHECK_EQ(clarus_stretch_check(&inv, s, CLARUS_CHK_TEXT, &where), CLARUS_E_INTERNAL);
        CHECK_STR(where, "a syllable has not one nucleus");
    }

    /* the role function, which every reader of a syllable takes the rule from */
    {
        const clarus_inventory inv = sx_inventory(true);

        CHECK_EQ(clarus_nucleus_role(&inv, A, CLARUS_NUC_NONE), CLARUS_NUC_HEAD);
        CHECK_EQ(clarus_nucleus_role(&inv, X, CLARUS_NUC_NONE), CLARUS_NUC_HEAD);
        CHECK_EQ(clarus_nucleus_role(&inv, X, CLARUS_NUC_HEAD), CLARUS_NUC_SECOND);
        CHECK_EQ(clarus_nucleus_role(&inv, X, CLARUS_NUC_SECOND), CLARUS_NUC_HEAD);
        CHECK_EQ(clarus_nucleus_role(&inv, A, CLARUS_NUC_HEAD), CLARUS_NUC_HEAD);
        CHECK_EQ(clarus_nucleus_role(&inv, B, CLARUS_NUC_HEAD), CLARUS_NUC_NONE);
        CHECK_EQ(clarus_nucleus_role(&inv, 999, CLARUS_NUC_HEAD), CLARUS_NUC_NONE);
        CHECK_EQ(clarus_nucleus_role(NULL, A, CLARUS_NUC_NONE), CLARUS_NUC_NONE);
    }
    clarus_arena_destroy(a);
    return clarus_test_end();
}
