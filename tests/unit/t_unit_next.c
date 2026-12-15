/*
 * tests/unit/t_unit_next.c -- clarus_lv_unit_next on hand-made report and segment files of ours.
 *
 * The fixture stretches of t_utt_fixture.h are written as segment files (which hold no phones);
 * the report of each is written out here by hand in standard report notation; the stretch
 * clarus_lv_unit_next builds from the two must have the fixture's phones, in the fixture's
 * syllables, and the marks and punctuation of the report on its words. The linked fixture is the
 * French kind, where a word-final consonant belongs to the next syllable. Then the refusals: a
 * report with a word too few, a word too many, a group whose syllables are not the file's, a
 * group the notation does not read, and no line at all.
 */
#include <stdlib.h>

#include "test.h"
#include "t_utt_fixture.h"

#include "base/arena.h"
#include "lang/langdata.h"
#include "levels/levels.h"
#include "levels/unit.h"
#include "utt/utt.h"

/*
 * A third stretch, for the plan in which a consonant at the head of one word ends the syllable of
 * the vowel before it: the two words are `b a` and `k s a`, the syllables `b a k` and `s a`, so
 * the first word has no syllable of its own (the syllable ends in the second) and the sounds of
 * the first that are in it are linked.
 *
 *     sound      b   a   k   s   a   _
 *     word       0   0   1   1   1
 *     syllable   0   0   0   1   1
 *     link       x   x
 */
enum { FXC_NSEG = 6, FXC_NWORD = 2, FXC_NSYL = 2 };

static int build_coda(clarus_arena *a, clarus_stretch **out)
{
    static const struct { uint16_t sound, syl, word; uint8_t link; clarus_ms dur, lead; } row[FXC_NSEG] = {
        { FX_SN_B,     0,        0,        1, 50,  0 },
        { FX_SN_A,     0,        0,        1, 80, 20 },
        { FX_SN_K,     0,        1,        0, 60, 15 },
        { FX_SN_S,     1,        1,        0, 70, 20 },
        { FX_SN_A,     1,        1,        0, 95, 25 },
        { FX_SN_PAUSE, CLARUS_NONE, CLARUS_NONE, 0, 445, 45 }
    };
    static const struct { uint16_t syl0, nsyl; int16_t accent; } wt[FXC_NWORD] = {
        { 0, 0, -1 }, { 0, 2, 2 }
    };
    static const struct { uint16_t word; uint8_t nphone; uint16_t ph[3]; } yt[FXC_NSYL] = {
        { 1, 3, { FX_PH_B, FX_PH_A, FX_PH_K } }, { 1, 2, { FX_PH_S, FX_PH_A } }
    };
    clarus_stretch *s;
    int rc = clarus_stretch_new(a, &s);
    if (rc != CLARUS_E_OK)
        return rc;
    *out = s;
    clarus_voice_state v;
    memset(&v, 0, sizeof v);
    v.work[CLARUS_VW_HEAD] = 50;
    v.work[CLARUS_VW_PITCH] = 1349;
    v.work[CLARUS_VW_SPEED] = 100;
    v.work[CLARUS_VW_GAIN] = 62;
    v.work[CLARUS_VW_VOLUME] = 100;
    if ((rc = clarus_stretch_add_voice(s, &v)) < 0 || (rc = clarus_stretch_add_phrase(s)) < 0)
        return rc;
    s->phrase[0].nword = FXC_NWORD;
    s->phrase[0].brk = 2;
    for (int w = 0; w < FXC_NWORD; w++) {
        if ((rc = clarus_stretch_add_word(s)) < 0)
            return rc;
        s->word[rc].syl0 = wt[w].syl0;
        s->word[rc].nsyl = wt[w].nsyl;
        s->word[rc].accent = wt[w].accent;
        s->word[rc].chars = 6 + 4 * w;
    }
    for (int y = 0; y < FXC_NSYL; y++) {
        if ((rc = clarus_stretch_add_syl(s)) < 0)
            return rc;
        int yi = rc;
        s->syl[yi].word = yt[y].word;
        s->syl[yi].phone0 = (uint16_t)s->nphone;
        s->syl[yi].nphone = yt[y].nphone;
        for (int k = 0; k < yt[y].nphone; k++) {
            if ((rc = clarus_stretch_add_phone(s)) < 0)
                return rc;
            s->phone[rc].ph = yt[y].ph[k];
            s->phone[rc].syl = (uint16_t)yi;
        }
    }
    if ((rc = clarus_stretch_add_break(s)) < 0)
        return rc;
    s->brk[0].kind = CLARUS_BK_SENTENCE;
    s->brk[0].pause = CLARUS_PAUSE_BOUNDARY;
    s->brk[0].phrase = CLARUS_NONE;
    s->brk[0].after_word = FXC_NWORD - 1;
    s->brk[0].ctl = CLARUS_NONE;
    s->brk[0].ms = 400;
    s->brk[0].chars = 18;
    s->brk[0].text[0] = '.';
    s->brk_final = 0;
    s->close = CLARUS_CLOSE_SENTENCE;
    s->utt = 1;
    clarus_ms at = 0;
    for (int i = 0; i < FXC_NSEG; i++) {
        if ((rc = clarus_stretch_add_seg(s)) < 0)
            return rc;
        clarus_seg *g = &s->seg[rc];
        bool pause = row[i].sound == FX_SN_PAUSE;
        g->sound = row[i].sound;
        g->of = CLARUS_NONE;
        g->kind = pause ? CLARUS_SEG_CLOSING_PAUSE : CLARUS_SEG_PHONE;
        g->syl = row[i].syl;
        g->word = row[i].word;
        g->phrase = pause ? CLARUS_NONE : 0;
        g->brk = pause ? 0 : CLARUS_NONE;
        g->setup = CLARUS_NONE;
        g->link = row[i].link;
        g->start = at;
        g->dur = row[i].dur;
        g->lead = row[i].lead;
        g->timed = CLARUS_SEG_LEAD_SET | CLARUS_SEG_LEAD_FINAL | CLARUS_SEG_DUR_SET;
        g->final = pause;
        at += row[i].dur;
        if (!pause && s->syl[row[i].syl].nseg++ == 0)
            s->syl[row[i].syl].seg0 = (uint16_t)i;
    }
    for (int i = 0; i < FXC_NSEG; i++) {
        clarus_seg *g = &s->seg[i];
        const clarus_seg *b = i > 0 ? &s->seg[i - 1] : NULL;
        const clarus_seg *n = i + 1 < FXC_NSEG ? &s->seg[i + 1] : NULL;
        if (g->kind != CLARUS_SEG_PHONE)
            continue;
        g->syl_pos = fx_pos(b && b->syl == g->syl, n && n->syl == g->syl);
        g->word_pos = fx_pos(b && b->word == g->word, n && n->word == g->word);
        g->phrase_pos = fx_pos(b && b->phrase == g->phrase, n && n->phrase == g->phrase);
    }
    s->words_realised = FXC_NWORD;
    s->segs_requested = FXC_NSEG;
    return CLARUS_E_OK;
}


static uint32_t grid(clarus_ms t) { return (uint32_t)((t + 4) / 5); }

static FILE *segment_file(const clarus_langdata *L, const clarus_stretch *s)
{
    FILE *f = tmpfile();
    CHECK(f != NULL);
    if (f == NULL) return NULL;
    CHECK_EQ(clarus_lv_segments_header(f), CLARUS_E_OK);
    for (uint32_t i = 0; i < s->nseg; i++) {
        uint32_t a = grid(s->seg[i].start), b = grid(s->seg[i].start + s->seg[i].dur);
        CHECK_EQ(clarus_lv_segments_row(f, L, s, i, a, b - a), CLARUS_E_OK);
    }
    rewind(f);
    return f;
}

static FILE *text_file(const char *text)
{
    FILE *f = tmpfile();
    CHECK(f != NULL);
    if (f == NULL) return NULL;
    fputs(text, f);
    rewind(f);
    return f;
}

/* Reads the stretch of `fixture`'s file with `report`; the result of clarus_lv_unit_next. */
static int build(const clarus_langdata *L, const clarus_stretch *fixture, const char *report, clarus_arena *a,
                 clarus_stretch **out, const char **why)
{
    FILE *sfile = segment_file(L, fixture), *rfile = text_file(report);
    clarus_lv_segfile *sf = NULL;
    clarus_lv_unitsrc *us = NULL;
    CHECK_EQ(clarus_lv_segments_open(sfile, &sf), CLARUS_E_OK);
    CHECK_EQ(clarus_lv_unit_open(sf, rfile, &us), CLARUS_E_OK);
    int rc = clarus_lv_unit_next(us, L, a, out);
    if (rc == 1) {                      /* the end of the files is where a surplus word shows */
        clarus_stretch *more;
        int end = clarus_lv_unit_next(us, L, a, &more);
        if (end != 0) rc = end;
    }
    static char text[200];
    snprintf(text, sizeof text, "%s", clarus_lv_unit_where(us));
    *why = text;
    clarus_lv_unit_close(us);
    clarus_lv_segments_close(sf);
    fclose(sfile);
    fclose(rfile);
    return rc;
}

static void same_phones(const clarus_stretch *want, const clarus_stretch *got)
{
    CHECK_EQ(got->nphone, want->nphone);
    CHECK_EQ(got->nsyl, want->nsyl);
    if (got->nphone != want->nphone || got->nsyl != want->nsyl) return;
    for (uint32_t i = 0; i < want->nphone; i++) {
        CHECK_EQ(got->phone[i].ph, want->phone[i].ph);
        CHECK_EQ(got->phone[i].syl, want->phone[i].syl);
        CHECK_EQ(got->phone[i].flags, want->phone[i].flags);
    }
    for (uint32_t i = 0; i < want->nsyl; i++) {
        CHECK_EQ(got->syl[i].phone0, want->syl[i].phone0);
        CHECK_EQ(got->syl[i].nphone, want->syl[i].nphone);
    }
}

int main(void)
{
    clarus_arena *a = NULL, *fa = NULL;
    int rc = clarus_arena_create(&a, 1 << 16, 1 << 26);
    SKIP_IF_NOSYS(rc, "base/arena.c");
    CHECK_EQ(rc, CLARUS_E_OK);
    CHECK_EQ(clarus_arena_create(&fa, 1 << 16, 1 << 26), CLARUS_E_OK);
    if (a == NULL || fa == NULL) return clarus_test_end();

    clarus_langdata L;
    memset(&L, 0, sizeof L);
    L.inv = fx_inventory();

    const char *why = "";
    clarus_stretch *fixture = NULL, *got = NULL;
    const char *where = NULL;

    /* ba.ka | sa | a | tai: one word to a group, nothing carried */
    CHECK_EQ(fx_build(fa, &fixture, CLARUS_CHK_TIMED), CLARUS_E_OK);
    rc = build(&L, fixture, "`00 `[.1ba.0ka]`2 `[.2sa]`[.0a]`4 `[.1t'ai'].\n", a, &got, &why);
    CHECK_EQ(rc, 1);
    if (rc == 1) {
        same_phones(fixture, got);
        CHECK_EQ(got->word[0].level, -1);
        CHECK_EQ(got->word[1].level, 2);
        CHECK_EQ(got->word[2].level, 1);
        CHECK_EQ(got->word[3].level, 4);
        CHECK_STR((const char *)got->word[3].after, ".");
        CHECK_STR((const char *)got->word[0].after, "");
        CHECK_EQ(clarus_stretch_check(&L.inv, got, CLARUS_CHK_TIMED | CLARUS_CHK_FROM_FILE, &where), CLARUS_E_OK);

    }

    /* a consonant written before the first syllable's mark (Finnish reports write an /h/ so:
       `[h.0...]`) belongs to the first syllable, as the segment file has it */
    clarus_arena_reset(a);
    rc = build(&L, fixture, "`00 `[b.1a.0ka]`2 `[.2sa]`[.0a]`4 `[.1t'ai'].\n", a, &got, &why);
    CHECK_EQ(rc, 1);
    if (rc == 1) {
        same_phones(fixture, got);
        CHECK_EQ(clarus_stretch_check(&L.inv, got, CLARUS_CHK_TIMED | CLARUS_CHK_FROM_FILE, &where), CLARUS_E_OK);
    }

    /* refusals on the same file */
    clarus_arena_reset(a);
    CHECK_EQ(build(&L, fixture, "`[.1ba.0ka]`[.2sa]`[.0a].\n", a, &got, &why), CLARUS_E_DATA);
    CHECK(strstr(why, "fewer") != NULL);
    clarus_arena_reset(a);
    CHECK_EQ(build(&L, fixture, "`[.1ba.0ka]`[.2sa]`[.0a]`[.1t'ai']`[.1ba].\n", a, &got, &why), CLARUS_E_DATA);
    CHECK(strstr(why, "more") != NULL);
    clarus_arena_reset(a);
    CHECK_EQ(build(&L, fixture, "`[.1ba.0ka]`[.2sa]`[.0a]`[.1t'ai'.0ba]\n", a, &got, &why), CLARUS_E_DATA);
    CHECK(strstr(why, "syllables") != NULL);
    clarus_arena_reset(a);
    CHECK_EQ(build(&L, fixture, "`[.1ba.0ka]`[.2sa]`[.0a]`[.1zz]\n", a, &got, &why), CLARUS_E_DATA);
    CHECK(strstr(why, "notation") != NULL);
    clarus_arena_reset(a);
    CHECK_EQ(build(&L, fixture, "", a, &got, &why), CLARUS_E_DATA);

    /* the carried consonant: b a k | a | s | s a, the k at the head of the second syllable and
       the first s at the head of the third */
    clarus_arena_reset(fa);
    clarus_arena_reset(a);
    CHECK_EQ(fx_build_linked(fa, &fixture), CLARUS_E_OK);
    rc = build(&L, fixture, "`00 `[.1ba.0k]`2 `[.2a]`00 `[.0s]`2 `[.1a].\n", a, &got, &why);
    CHECK_EQ(rc, 1);
    if (rc == 1) {
        same_phones(fixture, got);
        CHECK_EQ(got->word[0].level, -1);
        CHECK_EQ(got->word[2].level, -1);
        CHECK_EQ(got->word[3].level, 2);
        CHECK_STR((const char *)got->word[3].after, ".");
        CHECK_EQ(clarus_stretch_check(&L.inv, got, CLARUS_CHK_TIMED | CLARUS_CHK_FROM_FILE, &where), CLARUS_E_OK);

    }
    /* the same stretch with the report writing the consonant as a word's own head, which is how
       the elided French forms are written: the report has one group where the segment file has
       two words, the first of them (word 2) with no syllable of its own */
    clarus_arena_reset(a);
    rc = build(&L, fixture, "`00 `[.1ba.0k]`[.2a]`2 `[.s1a].\n", a, &got, &why);
    CHECK_EQ(rc, 1);
    if (rc == 1) {
        same_phones(fixture, got);
        CHECK_EQ(got->word[1].level, 1);
        CHECK_EQ(got->word[2].level, 2);
        CHECK_EQ(got->word[3].level, 2);
        CHECK_STR((const char *)got->word[2].after, "");
        CHECK_STR((const char *)got->word[3].after, ".");
        CHECK_EQ(clarus_stretch_check(&L.inv, got, CLARUS_CHK_TIMED | CLARUS_CHK_FROM_FILE, &where), CLARUS_E_OK);
    }
    /* and a group that ends without a vowel, with the word that is only that consonant after
       it: the group ends the word before, and the next group has the lone word in front of its
       own */
    clarus_arena_reset(a);
    rc = build(&L, fixture, "`00 `[.1ba.0k]`2 `[.2a.0s]`00 `[1a].\n", a, &got, &why);
    CHECK_EQ(rc, 1);
    if (rc == 1) {
        same_phones(fixture, got);
        CHECK_EQ(got->word[2].level, -1);
        CHECK_EQ(got->word[3].level, -1);
        CHECK_EQ(clarus_stretch_check(&L.inv, got, CLARUS_CHK_TIMED | CLARUS_CHK_FROM_FILE, &where), CLARUS_E_OK);
    }
    /* a group of two syllables over words that have one between them is refused, a surplus
       group is a surplus group, and a deficit is a deficit */
    clarus_arena_reset(a);
    CHECK_EQ(build(&L, fixture, "`[.1ba.0k]`[.2a]`[.s1a.0ba]\n", a, &got, &why), CLARUS_E_DATA);
    CHECK(strstr(why, "syllables") != NULL);
    clarus_arena_reset(a);
    CHECK_EQ(build(&L, fixture, "`[.1ba.0k]`[.2a]`[.s1a]`[.1ba].\n", a, &got, &why), CLARUS_E_DATA);
    CHECK(strstr(why, "more") != NULL);
    clarus_arena_reset(a);
    CHECK_EQ(build(&L, fixture, "`[.1ba.0k]`[.s2a].\n", a, &got, &why), CLARUS_E_DATA);
    CHECK(strstr(why, "fewer") != NULL);

    /* a lone consonant after the last word has nothing to be carried to */
    clarus_arena_reset(a);
    CHECK_EQ(build(&L, fixture, "`[.1ba.0k]`[.2a]`[.0s]`[.1a.0s].\n", a, &got, &why), CLARUS_E_DATA);
    CHECK(strstr(why, "syllables") != NULL);

    /* the coda case: the report writes the consonant that ends the first syllable as a syllable of
       its own at the head of the next group, with no stop before it */
    clarus_arena_reset(fa);
    clarus_arena_reset(a);
    CHECK_EQ(build_coda(fa, &fixture), CLARUS_E_OK);
    rc = build(&L, fixture, "`00 `[.1ba]`2 `[k.s0a].\n", a, &got, &why);
    CHECK_EQ(rc, 1);
    if (rc == 1) {
        same_phones(fixture, got);
        CHECK_EQ(got->word[0].level, -1);
        CHECK_EQ(got->word[1].level, 2);
        CHECK_STR((const char *)got->word[0].after, "");
        CHECK_STR((const char *)got->word[1].after, ".");
        CHECK_EQ(clarus_stretch_check(&L.inv, got, CLARUS_CHK_TIMED | CLARUS_CHK_FROM_FILE, &where), CLARUS_E_OK);
    }
    /* not where the second group's first syllable has a vowel, nor across a mark of punctuation,
       nor where the groups do not add up */
    clarus_arena_reset(a);
    CHECK_EQ(build(&L, fixture, "`[.1ba]`[.k0a.s0a].\n", a, &got, &why), CLARUS_E_DATA);
    CHECK(strstr(why, "syllables") != NULL);
    clarus_arena_reset(a);
    CHECK_EQ(build(&L, fixture, "`[.1ba],`[k.s0a].\n", a, &got, &why), CLARUS_E_DATA);
    CHECK(strstr(why, "syllables") != NULL);
    clarus_arena_reset(a);
    CHECK_EQ(build(&L, fixture, "`[.1ba]`[k.s0a.0ba].\n", a, &got, &why), CLARUS_E_DATA);
    CHECK(strstr(why, "syllables") != NULL);

    /* Mandarin tone-stress reports populate sy->tone and read 0..3 stress */
    {
        static clarus_pk_lang zh_facts = {
            0x00060000u, "zhcn", 1, CLARUS_ENC_CONVERTER, 0, 0,
            CLARUS_LF_LATER_LINEAGE | CLARUS_LF_SPACE_GROUPS | CLARUS_LF_ROMANISER | CLARUS_LF_TONE_STRESS,
            { 0, 0, 0 }
        };
        clarus_langdata Z = L;
        Z.inv.facts = &zh_facts;
        clarus_arena_reset(fa);
        clarus_arena_reset(a);
        CHECK_EQ(fx_build(fa, &fixture, CLARUS_CHK_TIMED), CLARUS_E_OK);
        fixture->syl[2].stress = 3;
        fixture->seg[5].stress = 3;
        fixture->seg[6].stress = 3;
        for (uint32_t v = 0; v < fixture->nvoice; v++) {
            fixture->voice[v].work[CLARUS_VW_PITCH] = 13492800;
            fixture->voice[v].work[CLARUS_VW_VOLUME] = 20200;
        }
        rc = build(&Z, fixture, " `[+.41ba.20ka] `[+.13sa] `[+.00a] `[+.31t'ai'].\n", a, &got, &why);
        CHECK_EQ(rc, 1);
        if (rc == 1) {
            same_phones(fixture, got);
            CHECK_EQ(got->syl[0].tone, 4);
            CHECK_EQ(got->syl[0].stress, 1);
            CHECK_EQ(got->syl[1].tone, 2);
            CHECK_EQ(got->syl[1].stress, 0);
            CHECK_EQ(got->syl[2].tone, 1);
            CHECK_EQ(got->syl[2].stress, 3);
            CHECK_EQ(got->syl[3].tone, 0);
            CHECK_EQ(got->syl[4].tone, 3);
            CHECK_EQ(clarus_stretch_check(&Z.inv, got, CLARUS_CHK_TIMED | CLARUS_CHK_FROM_FILE, &where), CLARUS_E_OK);
        }
    }

    clarus_arena_destroy(a);
    clarus_arena_destroy(fa);
    return clarus_test_end();
}
