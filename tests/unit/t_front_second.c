/*
 * tests/unit/t_front_second.c -- a pronunciation given by an annotation is complete when each of
 * its written syllables holds one nucleus by the rule of the nucleus (pack/schema.h): a vowel the
 * inventory flags as a second half, directly after the syllable's nucleus, is that nucleus's and
 * not a second one. The inventory is US English's with one vowel flagged so in a copy of the
 * table, since no language in the tree has it yet; with the flag the word is taken as written and
 * the language's own pronunciation is not asked, without it a syllable of two vowels is not
 * complete and the language is asked, as before.
 */
#include "t_front_fix.h"

#include "text/pron.h"
#include "text/pron_int.h"

static char trace[16];

static int h_pronounce(clarus_front *fe, clarus_stretch *u, uint32_t word, const uint8_t *letters, size_t n,
                       const clarus_pron *given)
{
    clarus_pron p;

    (void)letters; (void)n; (void)given;
    strncat(trace, "p", sizeof trace - strlen(trace) - 1);
    CHECK_EQ(clarus_pron_parse(clarus_front_data(fe), (const uint8_t *)".1zi", 4, &p, clarus_front_arena(fe)), 1);
    return clarus_front_set_pron(fe, u, word, &p);
}

static const clarus_front_ops hooks = { NULL, NULL, NULL, NULL, h_pronounce, NULL, NULL, NULL, NULL };

/* Takes one word given by `annotation` through the unit reader; what the language was asked, and
   whether the word kept the phones as written. */
static void take(bool flagged, const char *annotation, const char *want_trace, int want_phones)
{
    static fx f;
    static clarus_pk_phoneme inv[128];
    clarus_unit_in ui;
    clarus_unit_out uo;
    int rc;

    CHECK_EQ(fx_open(&f, &hooks), 0);
    CHECK(f.L.inv.nphoneme <= CLARUS_COUNT(inv));
    memcpy(inv, f.L.inv.phoneme, f.L.inv.nphoneme * sizeof inv[0]);
    int x = clarus_pron_symbol(&f.L, (const uint8_t *)"x", 1);
    CHECK(x >= 0);
    if (flagged && x >= 0)
        inv[x].flags |= CLARUS_PHF_SECOND;
    f.L.inv.phoneme = inv;
    f.flags = CLARUS_TX_ANNOT;
    CHECK_EQ(fx_feed(&f, annotation), 0);
    fx_unit_in(&f, true, &ui);
    memset(&uo, 0, sizeof uo);
    trace[0] = 0;
    rc = f.lang.ops->next_unit(f.st, &ui, f.arena, &uo);
    CHECK_EQ(rc, 1);
    CHECK_STR(trace, want_trace);
    if (rc == 1 && uo.stretch != NULL)
        CHECK_EQ((int)uo.stretch->nphone, want_phones);
    fx_close(&f);
}

int main(void)
{
    /* one syllable of two vowels, the second of them a second half: complete, taken as written */
    take(true, "`[.1bIx]", "", 3);
    /* the same without the flag: two nuclei in a syllable, which is not complete: asked */
    take(false, "`[.1bIx]", "p", 2);
    /* a flagged vowel after a consonant is a nucleus of its own, and the same vowel after it is its
       second half; at the head of another syllable it is a nucleus again */
    take(true, "`[.1bxx]", "", 3);
    take(true, "`[.1bx.1bx]", "", 4);
    /* a vowel after a second half is another nucleus, flagged or not */
    take(true, "`[.1bIxx]", "p", 2);
    take(true, "`[.1bIxI]", "p", 2);
    /* a written syllable with a single vowel is as complete as ever */
    take(true, "`[.1bI]", "", 2);
    take(false, "`[.1bI]", "", 2);
    return clarus_test_end();
}
