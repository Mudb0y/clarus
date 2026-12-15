/*
 * tests/unit/t_utt_check.c -- clarus_stretch_check: the fixture passes at every level, and for every
 * invariant utt/utt.h lists there is a stretch that breaks that one and nothing before it, which
 * the check refuses by name.
 *
 * Each case below starts from the valid fixture (t_utt_fixture.h), changes one thing, and expects
 * CLARUS_E_INTERNAL with *where equal to the invariant's line in the header. The names are the
 * contract: a name that changes in utt.c fails here.
 */
#include "test.h"
#include "t_utt_fixture.h"

#include "base/arena.h"
#include "utt/utt.h"

typedef void (*fx_break_fn)(clarus_stretch *s);

/* ---- level CLARUS_CHK_TEXT ----------------------------------------------------------------------- */
static void b_count(clarus_stretch *s)        { s->phrase = NULL; }
static void b_phr_cover(clarus_stretch *s)    { s->phrase[1].nword--; }
static void b_word_phrase(clarus_stretch *s)  { s->word[1].phrase = 0; }
static void b_word_cover(clarus_stretch *s)   { s->word[3].nsyl = 0; }
static void b_syl_word(clarus_stretch *s)     { s->syl[1].word = 1; }
static void b_syl_cover(clarus_stretch *s)    { s->syl[4].phone0++; }
static void b_syl_cover_end(clarus_stretch *s) { s->nphone++; }
static void b_syl_empty(clarus_stretch *s)    { s->syl[3].nphone = 0; }
static void b_phone_syl(clarus_stretch *s)    { s->phone[0].syl = 1; }
static void b_phoneme(clarus_stretch *s)      { s->phone[0].ph = 999; }
static void b_nucleus(clarus_stretch *s)      { s->phone[0].ph = FX_PH_A; }
static void b_nucleus0(clarus_stretch *s)     { s->phone[1].ph = FX_PH_K; }
static void b_stress(clarus_stretch *s)       { s->syl[0].stress = 4; }
static void b_level(clarus_stretch *s)        { s->word[0].level = 5; }
static void b_level_low(clarus_stretch *s)    { s->word[0].level = -2; }
static void b_ctl_range(clarus_stretch *s)    { s->word[1].ctl0 = 99; }
static void b_ctl_range_tail(clarus_stretch *s) { s->ntail_ctl = 2; }
static void b_ctl_range_brk(clarus_stretch *s)  { s->brk[1].ctl = 44; }
static void b_ctl_order(clarus_stretch *s)    { s->word[2].ctl0 = 0; }
static void b_ctl_order_tail(clarus_stretch *s) { s->tail_ctl0 = 2; }
static void b_brk_range(clarus_stretch *s)    { s->brk[0].after_word = 77; }
static void b_brk_run(clarus_stretch *s)      { s->word[2].brk_before = 2; }
static void b_brk_run_long(clarus_stretch *s) { s->word[2].nbrk_before = 9; }
static void b_brk_after(clarus_stretch *s)    { s->brk[1].after_word = 0; }
static void b_brk_after_tail(clarus_stretch *s) { s->brk[3].after_word = 2; }
static void b_brk_item(clarus_stretch *s)     { s->brk[1].ctl = 0; }
static void b_brk_item_back(clarus_stretch *s) { s->brk[1].ctl = 2; s->brk[2].ctl = 1; s->brk[2].kind = CLARUS_BK_ANNOT; }
static void b_brk_phrase(clarus_stretch *s)   { s->brk[0].in_phrase = 1; }
static void b_brk_phrase2(clarus_stretch *s)  { s->brk[1].in_phrase = 0; }
static void b_brk_kind(clarus_stretch *s)     { s->brk[0].pause = 0; }
static void b_brk_kind9(clarus_stretch *s)    { s->brk[0].pause = 9; }
static void b_head(clarus_stretch *s)         { s->brk[2].ctl = CLARUS_NONE; }
static void b_head_other(clarus_stretch *s)   { s->ctl[2].kind = CLARUS_C_GENDER; }
static void b_closing(clarus_stretch *s)      { s->brk_final = 0; }
static void b_close(clarus_stretch *s)        { s->close = 0; }
static void b_close_set(clarus_stretch *s)    { s->has_closing = 1; }
static void b_close_set2(clarus_stretch *s)   { s->close = CLARUS_CLOSE_SETTING; }

/* ---- level CLARUS_CHK_PLAN ----------------------------------------------------------------------- */
static void b_run(clarus_stretch *s)          { s->syl[0].seg0 = 1; }
static void b_run_other(clarus_stretch *s)    { s->seg[1].syl = 1; }
static void b_run_kind(clarus_stretch *s)     { s->seg[4].kind = CLARUS_SEG_PHONE; }
static void b_pause_sound(clarus_stretch *s)  { s->seg[4].sound = FX_SN_A; }
static void b_sound_pause(clarus_stretch *s)  { s->seg[0].sound = CLARUS_SOUND_PAUSE; }
static void b_sound(clarus_stretch *s)        { s->seg[0].sound = 200; }
static void b_of(clarus_stretch *s)           { s->seg[0].of = 200; }
static void b_seg_word(clarus_stretch *s)     { s->seg[0].word = 1; }
static void b_seg_phrase(clarus_stretch *s)   { s->seg[0].phrase = 1; }
static void b_seg_link(clarus_stretch *s)     { s->seg[0].link = 1; }
static void b_pause_word(clarus_stretch *s)   { s->seg[4].word = 0; }
static void b_pause_brk(clarus_stretch *s)    { s->seg[4].brk = 99; }
static void b_pause_brk_phr(clarus_stretch *s) { s->seg[7].phrase = CLARUS_NONE; }
static void b_sound_brk(clarus_stretch *s)    { s->seg[0].brk = 0; }
static void b_voided(clarus_stretch *s)       { s->brk[2].voided = 1; }
static void b_pos(clarus_stretch *s)          { s->seg[1].syl_pos = CLARUS_POS_FIRST; }
static void b_pos_word(clarus_stretch *s)     { s->seg[3].word_pos = CLARUS_POS_MID; }
static void b_pos_phrase(clarus_stretch *s)   { s->seg[7].phrase_pos = CLARUS_POS_LAST; }
static void b_last(clarus_stretch *s)         { s->seg[4].kind = CLARUS_SEG_CLOSING_PAUSE; }
static void b_last_plain(clarus_stretch *s)   { s->seg[FX_NSEG - 1].kind = CLARUS_SEG_PAUSE; }
static void b_last_brk(clarus_stretch *s)     { s->seg[FX_NSEG - 1].brk = 0; }
static void b_voice(clarus_stretch *s)        { s->word[0].voice = 9; }
static void b_voice_seg(clarus_stretch *s)    { s->seg[4].voice = 2; }

/* ---- level CLARUS_CHK_TIMED ---------------------------------------------------------------------- */
static void b_start(clarus_stretch *s)        { s->seg[1].start += 1; }
static void b_start0(clarus_stretch *s)       { s->seg[0].start = 5; }
static void b_pieces(clarus_stretch *s)       { s->seg[0].tail = s->seg[0].dur + 1; }
static void b_pieces_fold(clarus_stretch *s)  { s->seg[9].fold = s->seg[9].lead + 1; }
static void b_pieces_neg(clarus_stretch *s)   { s->seg[1].tail = -1; }
static void b_timed(clarus_stretch *s)        { s->seg[3].timed = CLARUS_SEG_LEAD_SET | CLARUS_SEG_DUR_SET; }
static void b_final(clarus_stretch *s)        { s->seg[2].final = 1; }
static void b_ms(clarus_stretch *s)           { s->brk[0].ms = CLARUS_MS_MODEL; }

static const struct {
    int         level;      /* the least level at which it is noticed */
    fx_break_fn fn;
    const char *where;
} cases[] = {
    { CLARUS_CHK_TEXT, b_count,          "a count without its array" },
    { CLARUS_CHK_TEXT, b_phr_cover,      "phrases do not cover the words" },
    { CLARUS_CHK_TEXT, b_word_phrase,    "a word is not in its phrase" },
    { CLARUS_CHK_TEXT, b_word_cover,     "words do not cover the syllables" },
    { CLARUS_CHK_TEXT, b_syl_word,       "a syllable is not in its word" },
    { CLARUS_CHK_TEXT, b_syl_cover,      "syllables do not cover the phones" },
    { CLARUS_CHK_TEXT, b_syl_cover_end,  "syllables do not cover the phones" },
    { CLARUS_CHK_TEXT, b_syl_empty,      "a syllable has no phone" },
    { CLARUS_CHK_TEXT, b_phone_syl,      "a phone is not in its syllable" },
    { CLARUS_CHK_TEXT, b_phoneme,        "a phoneme is not in the inventory" },
    { CLARUS_CHK_TEXT, b_nucleus,        "a syllable has not one nucleus" },
    { CLARUS_CHK_TEXT, b_nucleus0,       "a syllable has not one nucleus" },
    { CLARUS_CHK_TEXT, b_stress,         "a stress is not 0 to 3" },
    { CLARUS_CHK_TEXT, b_level,          "a level is not -1 to 4" },
    { CLARUS_CHK_TEXT, b_level_low,      "a level is not -1 to 4" },
    { CLARUS_CHK_TEXT, b_ctl_range,      "a control item is out of range" },
    { CLARUS_CHK_TEXT, b_ctl_range_tail, "a control item is out of range" },
    { CLARUS_CHK_TEXT, b_ctl_range_brk,  "a control item is out of range" },
    { CLARUS_CHK_TEXT, b_ctl_order,      "control items are not in input order" },
    { CLARUS_CHK_TEXT, b_ctl_order_tail, "control items are not in input order" },
    { CLARUS_CHK_TEXT, b_brk_range,      "a break index is out of range" },
    { CLARUS_CHK_TEXT, b_brk_run,        "a word's pauses are not a run of breaks" },
    { CLARUS_CHK_TEXT, b_brk_run_long,   "a word's pauses are not a run of breaks" },
    { CLARUS_CHK_TEXT, b_brk_after,      "a pause does not follow the word before it" },
    { CLARUS_CHK_TEXT, b_brk_after_tail, "a pause does not follow the word before it" },
    { CLARUS_CHK_TEXT, b_brk_item,       "a pause's item is not among its word's" },
    { CLARUS_CHK_TEXT, b_brk_item_back,  "a pause's item is not among its word's" },
    { CLARUS_CHK_TEXT, b_brk_phrase,     "a break and its phrase disagree" },
    { CLARUS_CHK_TEXT, b_brk_phrase2,    "a break and its phrase disagree" },
    { CLARUS_CHK_TEXT, b_brk_kind,       "a break has no pause kind" },
    { CLARUS_CHK_TEXT, b_brk_kind9,      "a break has no pause kind" },
    { CLARUS_CHK_TEXT, b_head,           "a head-size break names no setting" },
    { CLARUS_CHK_TEXT, b_head_other,     "a head-size break names no setting" },
    { CLARUS_CHK_TEXT, b_closing,        "no closing break" },
    { CLARUS_CHK_TEXT, b_close,          "no reason for the close" },
    { CLARUS_CHK_TEXT, b_close_set,      "a closing setting and the close disagree" },
    { CLARUS_CHK_TEXT, b_close_set2,     "a closing setting and the close disagree" },

    { CLARUS_CHK_PLAN, b_run,            "a syllable's segments are not a run" },
    { CLARUS_CHK_PLAN, b_run_other,      "a syllable's segments are not a run" },
    { CLARUS_CHK_PLAN, b_run_kind,       "a syllable's segments are not a run" },
    { CLARUS_CHK_PLAN, b_pause_sound,    "a pause and its sound disagree" },
    { CLARUS_CHK_PLAN, b_sound_pause,    "a pause and its sound disagree" },
    { CLARUS_CHK_PLAN, b_sound,          "a sound is not in the inventory" },
    { CLARUS_CHK_PLAN, b_of,             "a segment's phoneme is not in the inventory" },
    { CLARUS_CHK_PLAN, b_seg_word,       "a segment is not in its word or phrase" },
    { CLARUS_CHK_PLAN, b_seg_phrase,     "a segment is not in its word or phrase" },
    { CLARUS_CHK_PLAN, b_seg_link,       "a segment is not in its word or phrase" },
    { CLARUS_CHK_PLAN, b_pause_word,     "a pause has a syllable or a word" },
    { CLARUS_CHK_PLAN, b_pause_brk,      "a pause and its break disagree" },
    { CLARUS_CHK_PLAN, b_pause_brk_phr,  "a pause and its break disagree" },
    { CLARUS_CHK_PLAN, b_sound_brk,      "a pause and its break disagree" },
    { CLARUS_CHK_PLAN, b_voided,         "a segment was made of a voided break" },
    { CLARUS_CHK_PLAN, b_pos,            "a position does not agree with the indices" },
    { CLARUS_CHK_PLAN, b_pos_word,       "a position does not agree with the indices" },
    { CLARUS_CHK_PLAN, b_pos_phrase,     "a position does not agree with the indices" },
    { CLARUS_CHK_PLAN, b_last,           "the last segment is not the one closing pause" },
    { CLARUS_CHK_PLAN, b_last_plain,     "the last segment is not the one closing pause" },
    { CLARUS_CHK_PLAN, b_last_brk,       "the last segment is not the one closing pause" },
    { CLARUS_CHK_PLAN, b_voice,          "a voice index is out of range" },
    { CLARUS_CHK_PLAN, b_voice_seg,      "a voice index is out of range" },

    { CLARUS_CHK_TIMED, b_start,         "segments do not follow each other from 0" },
    { CLARUS_CHK_TIMED, b_start0,        "segments do not follow each other from 0" },
    { CLARUS_CHK_TIMED, b_pieces,        "a segment's pieces do not fit" },
    { CLARUS_CHK_TIMED, b_pieces_fold,   "a segment's pieces do not fit" },
    { CLARUS_CHK_TIMED, b_pieces_neg,    "a segment's pieces do not fit" },
    { CLARUS_CHK_TIMED, b_timed,         "a segment is not timed" },
    { CLARUS_CHK_TIMED, b_final,         "a segment before the last is final" },
    { CLARUS_CHK_TIMED, b_ms,            "a pause was timed without its length" }
};

int main(void)
{
    clarus_arena *a = NULL;
    int rc = clarus_arena_create(&a, 1 << 16, 1 << 24);
    SKIP_IF_NOSYS(rc, "base/arena.c");
    CHECK_EQ(rc, CLARUS_E_OK);
    if (rc != CLARUS_E_OK)
        return clarus_test_end();

    const clarus_inventory inv = fx_inventory();
    const char *where = NULL;
    clarus_stretch *s = NULL;

    /* the fixture is in order at each level it has been built to, with and without an inventory */
    for (int level = CLARUS_CHK_TEXT; level <= CLARUS_CHK_TIMED; level++) {
        clarus_arena_reset(a);
        CHECK_EQ(fx_build(a, &s, level), CLARUS_E_OK);
        for (int upto = CLARUS_CHK_TEXT; upto <= level; upto++) {
            where = "?";
            CHECK_EQ(clarus_stretch_check(&inv, s, upto, &where), CLARUS_E_OK);
            CHECK_STR(where, "");
            CHECK_EQ(clarus_stretch_check(NULL, s, upto, NULL), CLARUS_E_OK);
        }
    }
    /* ... and a stretch that has been built only as far as the text is not a plan */
    clarus_arena_reset(a);
    CHECK_EQ(fx_build(a, &s, CLARUS_CHK_TEXT), CLARUS_E_OK);
    CHECK_EQ(clarus_stretch_check(&inv, s, CLARUS_CHK_PLAN, &where), CLARUS_E_INTERNAL);
    CHECK_STR(where, "the last segment is not the one closing pause");

    /* what is no level */
    CHECK_EQ(clarus_stretch_check(&inv, s, 0, &where), CLARUS_E_ARG);
    CHECK_STR(where, "not a level");
    CHECK_EQ(clarus_stretch_check(&inv, s, 4, &where), CLARUS_E_ARG);
    CHECK_EQ(clarus_stretch_check(&inv, s, CLARUS_CHK_FROM_FILE, NULL), CLARUS_E_ARG);
    CHECK_EQ(clarus_stretch_check(&inv, NULL, CLARUS_CHK_TEXT, &where), CLARUS_E_ARG);

    /* every invariant: broken alone, refused by name, at its level and at every level above */
    for (size_t i = 0; i < CLARUS_COUNT(cases); i++) {
        for (int level = cases[i].level; level <= CLARUS_CHK_TIMED; level++) {
            clarus_arena_reset(a);
            CHECK_EQ(fx_build(a, &s, CLARUS_CHK_TIMED), CLARUS_E_OK);
            cases[i].fn(s);
            where = NULL;
            rc = clarus_stretch_check(&inv, s, level, &where);
            if (rc != CLARUS_E_INTERNAL || where == NULL || strcmp(where, cases[i].where) != 0)
                fprintf(stderr, "case %zu (%s) at level %d: rc %d, where \"%s\"\n", i,
                        cases[i].where, level, rc, where ? where : "(null)");
            CHECK_EQ(rc, CLARUS_E_INTERNAL);
            CHECK_STR(where, cases[i].where);
            /* and the answer does not depend on being asked where */
            CHECK_EQ(clarus_stretch_check(&inv, s, level, NULL), CLARUS_E_INTERNAL);
        }
        /* below its level the same stretch is in order */
        for (int level = CLARUS_CHK_TEXT; level < cases[i].level; level++) {
            clarus_arena_reset(a);
            CHECK_EQ(fx_build(a, &s, CLARUS_CHK_TIMED), CLARUS_E_OK);
            cases[i].fn(s);
            CHECK_EQ(clarus_stretch_check(&inv, s, level, &where), CLARUS_E_OK);
        }
    }

    /* without an inventory the invariants that need one are not asked for */
    clarus_arena_reset(a);
    CHECK_EQ(fx_build(a, &s, CLARUS_CHK_TIMED), CLARUS_E_OK);
    b_phoneme(s);
    b_sound(s);
    s->seg[1].of = 300;
    CHECK_EQ(clarus_stretch_check(NULL, s, CLARUS_CHK_TIMED, &where), CLARUS_E_OK);
    clarus_inventory part = inv;
    part.phoneme = NULL;
    part.nphoneme = 0;
    CHECK_EQ(clarus_stretch_check(&part, s, CLARUS_CHK_TIMED, &where), CLARUS_E_INTERNAL);
    CHECK_STR(where, "a sound is not in the inventory");

    /* a language whose notation has no nucleus rule is not asked for one */
    clarus_arena_reset(a);
    CHECK_EQ(fx_build(a, &s, CLARUS_CHK_TIMED), CLARUS_E_OK);
    b_nucleus0(s);
    clarus_pk_lang pitch_accent = fx_facts;
    pitch_accent.flags |= CLARUS_LF_PITCH_ACCENT;
    clarus_inventory ja = inv;
    ja.facts = &pitch_accent;
    CHECK_EQ(clarus_stretch_check(&ja, s, CLARUS_CHK_TIMED, &where), CLARUS_E_OK);

    /* a stretch read from a segment file: no phones, no reason for the close; without the detail
       columns no pause kind and no voice either */
    clarus_arena_reset(a);
    CHECK_EQ(fx_build(a, &s, CLARUS_CHK_TIMED), CLARUS_E_OK);
    s->nphone = 0;
    s->phone = NULL;
    for (uint32_t y = 0; y < s->nsyl; y++)
        s->syl[y].phone0 = s->syl[y].nphone = 0;
    s->close = 0;
    CHECK_EQ(clarus_stretch_check(&inv, s, CLARUS_CHK_TIMED, &where), CLARUS_E_INTERNAL);
    CHECK_EQ(clarus_stretch_check(&inv, s, CLARUS_CHK_TIMED | CLARUS_CHK_FROM_FILE, &where), CLARUS_E_OK);
    for (uint32_t b = 0; b < s->nbrk; b++)
        s->brk[b].pause = 0;
    s->nvoice = 0;
    s->voice = NULL;
    CHECK_EQ(clarus_stretch_check(&inv, s, CLARUS_CHK_TIMED | CLARUS_CHK_FROM_FILE, &where), CLARUS_E_OK);
    /* ... but what such a file does show is still held */
    b_start(s);
    CHECK_EQ(clarus_stretch_check(&inv, s, CLARUS_CHK_TIMED | CLARUS_CHK_FROM_FILE, &where), CLARUS_E_INTERNAL);
    CHECK_STR(where, "segments do not follow each other from 0");

    /* a word may have several pauses before it, and a stretch may have no word at all */
    clarus_arena_reset(a);
    CHECK_EQ(fx_build(a, &s, CLARUS_CHK_TIMED), CLARUS_E_OK);
    CHECK_EQ(s->word[2].nbrk_before, 2);
    CHECK_EQ(clarus_stretch_check(&inv, s, CLARUS_CHK_TIMED, &where), CLARUS_E_OK);
    clarus_arena_reset(a);
    CHECK_EQ(clarus_stretch_new(a, &s), CLARUS_E_OK);
    {
        int b = clarus_stretch_add_break(s);
        CHECK_EQ(b, 0);
        s->brk[0].pause = CLARUS_PAUSE_ANNOTATION;
        s->brk[0].ms = 300;
        s->brk[0].after_word = CLARUS_NONE;
        s->brk[0].phrase = CLARUS_NONE;
        s->brk[0].ctl = CLARUS_NONE;
        b = clarus_stretch_add_break(s);
        CHECK_EQ(b, 1);
        s->brk[1].pause = CLARUS_PAUSE_BOUNDARY;
        s->brk[1].ms = 400;
        s->brk[1].after_word = CLARUS_NONE;
        s->brk[1].phrase = CLARUS_NONE;
        s->brk[1].ctl = CLARUS_NONE;
        s->brk_final = 1;
        s->close = CLARUS_CLOSE_COMMIT;
        CHECK_EQ(clarus_stretch_check(&inv, s, CLARUS_CHK_TEXT, &where), CLARUS_E_OK);
        CHECK_STR(where, "");
    }

    /* French-style liaison structure: a sound carried over into the next word's syllable, and a
       word left with no syllable of its own. Connected by `link`; a carried sound must belong to
       an earlier word. */
    clarus_arena_reset(a);
    CHECK_EQ(fx_build_linked(a, &s), CLARUS_E_OK);
    CHECK_EQ(s->word[2].nsyl, 0);
    for (int level = CLARUS_CHK_TEXT; level <= CLARUS_CHK_TIMED; level++) {
        where = "?";
        CHECK_EQ(clarus_stretch_check(&inv, s, level, &where), CLARUS_E_OK);
        CHECK_STR(where, "");
    }
    s->seg[2].link = 0;
    CHECK_EQ(clarus_stretch_check(&inv, s, CLARUS_CHK_PLAN, &where), CLARUS_E_INTERNAL);
    CHECK_STR(where, "a segment is not in its word or phrase");
    s->seg[2].link = 1;
    s->seg[3].link = 1;                     /* the syllable's own word's sound is not carried */
    CHECK_EQ(clarus_stretch_check(&inv, s, CLARUS_CHK_PLAN, &where), CLARUS_E_INTERNAL);
    CHECK_STR(where, "a segment is not in its word or phrase");
    s->seg[3].link = 0;
    s->word[2].syl0 = 1;                    /* an empty range still has its place */
    CHECK_EQ(clarus_stretch_check(&inv, s, CLARUS_CHK_TEXT, &where), CLARUS_E_INTERNAL);
    CHECK_STR(where, "words do not cover the syllables");

    /* Mandarin allows syllable stress 3 */
    clarus_arena_reset(a);
    CHECK_EQ(fx_build(a, &s, CLARUS_CHK_TIMED), CLARUS_E_OK);
    s->syl[0].stress = 3;
    CHECK_EQ(clarus_stretch_check(&inv, s, CLARUS_CHK_TIMED, &where), CLARUS_E_OK);

    clarus_arena_destroy(a);
    return clarus_test_end();
}
