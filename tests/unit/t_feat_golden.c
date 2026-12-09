/*
 * tests/unit/t_feat_golden.c -- features and anchors on the hand-made stretch of t_utt_fixture.h,
 * at stated points of the evaluation schedule (model/feat.h).
 *
 * The expected numbers are derived from the fixture's table (segment starts:
 * 0 60 160 230 350 530 620 760 991 1086 1174 1238 1242 1352 1422). What is checked:
 *   - a neighbour in a word not yet realised by the schedule reads as "not yet" even though the
 *     stretch holds it, and becomes visible once that word is realised;
 *   - a piece one segment past the syllable is visible for the lead and not for the span, and a
 *     piece beyond that is not, whatever its flag; a piece that is not flagged settled is not;
 *   - the anchors are set exactly as far as the syllable and the lead after it, a lead that is not
 *     final is not an anchor, and a word that goes on beyond the syllable has no end yet;
 *   - the state of the pitch stage reaches its features and a missing one is "not yet".
 */
#include "test.h"
#include "t_feat_common.h"

#include "model/dur.h"
#include "model/pitch.h"

static clarus_langdata L;
static clarus_stretch *S;

static int32_t loc(const char *name, uint32_t seg)
{
    int32_t v[CLARUS_FEAT_MAX];

    clarus_feat_local(&L, S, seg, v);
    return v[clarus_feat_index(CLARUS_FS_LOCAL, name)];
}

static int32_t dur(const char *name, uint32_t seg)
{
    int32_t v[CLARUS_FEAT_MAX];

    clarus_feat_dur(&L, S, seg, NULL, v);
    return v[clarus_feat_index(CLARUS_FS_DUR, name)];
}

static int32_t pau(const char *name, uint32_t seg)
{
    int32_t v[CLARUS_FEAT_MAX];

    clarus_feat_pause(&L, S, seg, NULL, v);
    return v[clarus_feat_index(CLARUS_FS_PAUSE, name)];
}

static int32_t rea(const char *name, uint32_t phone)
{
    int32_t v[CLARUS_FEAT_MAX];

    clarus_feat_realise(&L, S, phone, v);
    return v[clarus_feat_index(CLARUS_FS_REALISE, name)];
}

static int32_t pit(const char *name, uint32_t syl, const clarus_pitch_state *st)
{
    int32_t v[CLARUS_FEAT_MAX];

    clarus_feat_pitch(&L, S, syl, st, v);
    return v[clarus_feat_index(CLARUS_FS_PITCH, name)];
}

static void rebuild(void)
{
    static clarus_arena *a;

    if (a != NULL)
        clarus_arena_destroy(a);
    CHECK_EQ(clarus_arena_create(&a, 1 << 12, 1 << 26), 0);
    CHECK_EQ(fx_build(a, &S, CLARUS_CHK_TIMED), 0);
    CHECK_EQ(clarus_feat_carry(&L, S, 0), 1);
}

#define NY CLARUS_FEAT_NOTYET
#define NYI CLARUS_FEAT_NOTYET_INT
#define UN CLARUS_ANCHOR_UNSET

static void segment_context(void)
{
    rebuild();
    CHECK_EQ(loc("snd", 1), FX_SN_A);
    CHECK_EQ(loc("snd_prev", 1), FX_SN_B);
    CHECK_EQ(loc("snd_next", 1), FX_SN_K);
    CHECK_EQ(loc("cls", 1), CLARUS_CL_VOWEL);
    CHECK_EQ(loc("cls_prev", 1), CLARUS_CL_STOP);
    CHECK_EQ(loc("snd_prev", 0), CLARUS_FEAT_EDGE);
    CHECK_EQ(loc("snd_prev2", 1), CLARUS_FEAT_EDGE);
    CHECK_EQ(loc("snd_next3", 1), FX_SN_PAUSE);                 /* segment 4 is a pause */
    CHECK_EQ(loc("nucleus", 1), 1);
    CHECK_EQ(loc("nucleus", 0), 0);
    CHECK_EQ(loc("seg_in_syl", 1), 1);
    CHECK_EQ(loc("syl_nseg", 1), 2);
    CHECK_EQ(loc("w_accent", 1), 5);
    CHECK_EQ(loc("w_first", 1), 1);
    CHECK_EQ(loc("w_last", 1), 1);
    CHECK_EQ(loc("p_type", 1), 1);
    CHECK_EQ(loc("carry", 1), CLARUS_CARRY_BEFORE);
    CHECK_EQ(loc("carry", 5), CLARUS_CARRY_AFTER1);
    CHECK_EQ(loc("onset", 6), CLARUS_ONSET_H);
    CHECK_EQ(loc("v_head", 1), 50);
    CHECK_EQ(loc("v_pitch", 1), 786);
    CHECK_EQ(loc("v_head", 9), 60);
    CHECK_EQ(loc("ju_before", 5), CLARUS_JU_PAUSE);
    CHECK_EQ(loc("ju_before", 3), CLARUS_JU_NONE);
    CHECK_EQ(loc("ju_before", 2), CLARUS_JU_SYLLABLE);
    CHECK_EQ(loc("ju_before", 0), CLARUS_JU_EDGE);
    /* a pause is in no word: the word's fields take the edge value, a count is 0 */
    CHECK_EQ(loc("w_accent", 4), CLARUS_FEAT_EDGE);
    CHECK_EQ(loc("w_nsyl", 4), 0);
    CHECK_EQ(loc("pause", 4), 1);
    CHECK_EQ(loc("closing", 14), 1);
    CHECK_EQ(loc("carry", 4), CLARUS_CARRY_AFTER1);        /* a pause has the carry of the word after it */
}

static void horizon_of_words(void)
{
    rebuild();
    /* everything realised: the pause after segment 3 is there, with its length */
    CHECK_EQ(loc("snd_next", 3), FX_SN_PAUSE);
    CHECK_EQ(loc("pause_after", 3), CLARUS_PAUSE_BOUNDARY);
    CHECK_EQ(loc("pause_ms", 3), 150);
    CHECK_EQ(loc("ju_after", 3), CLARUS_JU_PAUSE);
    CHECK_EQ(loc("pause_after", 13), CLARUS_PAUSE_BOUNDARY);
    CHECK_EQ(loc("pause_ms", 13), 400);
    CHECK_EQ(loc("snd_next", 13), FX_SN_PAUSE);
    CHECK_EQ(loc("snd_next2", 13), CLARUS_FEAT_EDGE);              /* the end of the stretch, all realised */
    CHECK_EQ(loc("pause_after", 14), 0);
    CHECK_EQ(loc("ju_after", 14), CLARUS_JU_EDGE);

    /* only word 0 realised, though the stretch holds the rest */
    S->words_realised = 1;
    CHECK_EQ(loc("snd_next", 3), NY);
    CHECK_EQ(loc("snd_next2", 2), NY);
    CHECK_EQ(loc("snd_next", 2), FX_SN_A);
    CHECK_EQ(loc("pause_after", 3), NY);
    CHECK_EQ(loc("pause_ms", 3), NYI);
    CHECK_EQ(loc("ju_after", 3), NY);
    CHECK_EQ(loc("same_word_next", 3), NY);
    CHECK_EQ(loc("same_syl_next", 3), NY);
    CHECK_EQ(loc("cls_next", 3), NY);
    CHECK_EQ(loc("same_syl_next", 2), 1);
    CHECK_EQ(loc("snd_prev", 3), FX_SN_K);                      /* what is behind is always there */
    CHECK_EQ(pau("next_snd", 4), NY);
    CHECK_EQ(pau("precedes_pause", 4), NY);
    S->words_realised = 0;
    CHECK_EQ(loc("snd_next", 1), NY);                           /* nothing realised: not even the next sound */
}

/* Stage F's local context and voice features. */
static void stage_f_block(void)
{
    rebuild();
    /* the stress of the syllables on either side: the plan's, ba.ka | sa | a | tai = 1 0 2 0 1 */
    CHECK_EQ(loc("stress_prev", 2), 1);
    CHECK_EQ(loc("stress_prev", 5), 0);
    CHECK_EQ(loc("stress_prev", 0), CLARUS_FEAT_EDGE);
    CHECK_EQ(loc("stress_prev", 4), CLARUS_FEAT_EDGE);              /* a pause is in no syllable */
    CHECK_EQ(loc("stress_next", 1), 0);
    CHECK_EQ(loc("stress_next", 3), 2);
    CHECK_EQ(loc("stress_next", 12), CLARUS_FEAT_EDGE);
    /* the onset note of the sound after */
    CHECK_EQ(loc("onset_next", 5), CLARUS_ONSET_H);
    CHECK_EQ(loc("onset_next", 8), CLARUS_ONSET_GLOTTAL);
    CHECK_EQ(loc("onset_next", 0), CLARUS_ONSET_NONE);
    CHECK_EQ(loc("onset_next", 14), CLARUS_FEAT_EDGE);
    /* membership two on */
    CHECK_EQ(loc("same_syl_next2", 0), 0);
    CHECK_EQ(loc("same_syl_next2", 10), 1);
    CHECK_EQ(loc("same_word_next2", 0), 1);
    CHECK_EQ(loc("same_word_next2", 2), 0);                      /* segment 4 is a pause */
    CHECK_EQ(loc("same_word_next2", 13), 0);                     /* beyond the end, all realised */
    /* whether the pauses that follow close the stretch */
    CHECK_EQ(loc("closing_next", 13), 1);
    CHECK_EQ(loc("closing_next", 6), 0);                         /* two pauses, then speech */
    CHECK_EQ(loc("closing_next", 3), 0);
    CHECK_EQ(loc("closing_next", 12), 0);
    CHECK_EQ(loc("closing_next", 14), 0);
    /* the horizon: word 0 realised only */
    S->words_realised = 1;
    CHECK_EQ(loc("onset_next", 3), NY);
    CHECK_EQ(loc("same_word_next2", 2), NY);
    CHECK_EQ(loc("closing_next", 3), NY);
    CHECK_EQ(loc("stress_next", 3), 2);                          /* the plan's, there before stage C */
    S->words_realised = 3;
    CHECK_EQ(loc("closing_next", 9), NY);                        /* segment 10 is word 3's */
    S->words_realised = 4;
    /* the number of formants and the 8 kHz rate class */
    CHECK_EQ(loc("v_nf", 1), 5);
    CHECK_EQ(loc("v_rate8k", 1), 0);
    S->voice[0].rate_hz = 8000;
    CHECK_EQ(loc("v_nf", 1), 4);
    CHECK_EQ(loc("v_rate8k", 1), 1);
    CHECK_EQ(loc("v_nf", 9), 5);                                 /* the second voice is still at 11,025 */
    S->voice[0].work[CLARUS_VW_HEAD] = 30;
    CHECK_EQ(loc("v_nf", 1), 3);
    S->voice[0].rate_hz = 0;                                     /* a voice read from a level file */
    CHECK_EQ(loc("v_nf", 1), 4);
    CHECK_EQ(loc("v_rate8k", 1), 0);
    S->voice[0].work[CLARUS_VW_HEAD] = 31;
    CHECK_EQ(loc("v_nf", 1), 5);
    S->voice[0].work[CLARUS_VW_GENDER] = 1;
    S->voice[0].work[CLARUS_VW_HEAD] = 40;
    CHECK_EQ(loc("v_nf", 1), 4);
    S->voice[0].work[CLARUS_VW_HEAD] = 41;
    CHECK_EQ(loc("v_nf", 1), 5);
    /* the class of the voice */
    CHECK_EQ(loc("v_class", 1), 1);
    CHECK_EQ(loc("v_class", 9), 0);                              /* the second voice is male */
    S->voice[0].work[CLARUS_VW_HEAD] = 29;
    CHECK_EQ(loc("v_class", 1), 2);
    S->voice[0].work[CLARUS_VW_HEAD] = 30;
    S->voice[0].work[CLARUS_VW_BREATH] = 100;
    CHECK_EQ(loc("v_class", 1), 3);
    S->voice[0].work[CLARUS_VW_HEAD] = 20;
    CHECK_EQ(loc("v_class", 1), 2);                              /* a small female voice whispering */
    S->voice[0].work[CLARUS_VW_BREATH] = 0;
}

static void pieces(void)
{
    rebuild();
    /* segment 1 is in the syllable of segments 0 and 1: its neighbour's lead is settled with it,
       the neighbour's span is not, whatever its flag says */
    CHECK_EQ(loc("lead", 1), 30);
    CHECK_EQ(loc("dur", 1), 100);
    CHECK_EQ(loc("tail", 1), 0);
    CHECK_EQ(loc("prev_dur", 1), 60);
    CHECK_EQ(loc("next_lead", 1), 20);
    CHECK_EQ(loc("next_dur", 1), NYI);
    CHECK_EQ(loc("next_lead", 0), 30);                           /* segment 1 is in the syllable */
    CHECK_EQ(loc("next_dur", 0), 100);
    CHECK_EQ(loc("interior", 1), 70);                            /* its span less its lead */
    for (uint32_t g = 0; g < S->nseg; g++) {
        int32_t d = loc("dur", g), l = loc("lead", g);
        CHECK_EQ(loc("interior", g), d >= 0 && l >= 0 ? d - l : NYI);
    }
    CHECK_EQ(loc("fold", 9), 12);
    /* dur: the pieces the stage has when it works on segment 2 (a consonant) and 3 (the nucleus) */
    CHECK_EQ(dur("lead", 2), 20);
    CHECK_EQ(dur("syl_pre_dur", 2), 0);
    CHECK_EQ(dur("syl_post_dur", 2), 120);
    CHECK_EQ(dur("syl_pre_dur", 3), 70);
    CHECK_EQ(dur("syl_post_dur", 3), 0);
    CHECK_EQ(dur("prev_lead", 3), 20);
    CHECK_EQ(dur("next_lead", 3), 30);                           /* the pause after the syllable */
    CHECK_EQ(dur("next_dur", 3), NYI);
    /* a span the stage has not settled is not a feature, flag or no flag in the rest of the stretch */
    S->seg[3].timed &= (uint8_t)~CLARUS_SEG_DUR_SET;
    CHECK_EQ(dur("syl_post_dur", 2), NYI);
    CHECK_EQ(dur("syl_pre_dur", 3), 70);
    CHECK_EQ(loc("next_dur", 2), NYI);
    S->seg[4].timed &= (uint8_t)~CLARUS_SEG_LEAD_SET;
    CHECK_EQ(dur("next_lead", 3), NYI);
    CHECK_EQ(dur("next_lead", 2), 25);                           /* the next segment is in the syllable */
    /* the nominal length of a boundary pause that stage D has not given yet */
    rebuild();
    S->brk[0].ms = CLARUS_MS_MODEL;
    CHECK_EQ(loc("pause_ms", 3), NYI);
    CHECK_EQ(pau("ms_in", 4), NYI);
}

static void pauses(void)
{
    rebuild();
    CHECK_EQ(pau("kind", 7), CLARUS_PAUSE_ANNOTATION);
    CHECK_EQ(pau("kind", 8), CLARUS_PAUSE_VOICE);
    CHECK_EQ(pau("in_phrase", 7), 1);
    CHECK_EQ(pau("in_phrase", 4), 0);
    CHECK_EQ(pau("prev_snd", 7), FX_SN_A);
    CHECK_EQ(pau("prev_cls", 7), CLARUS_CL_VOWEL);
    CHECK_EQ(pau("next_snd", 7), FX_SN_PAUSE);
    CHECK_EQ(pau("mark", 7), '`');
    CHECK_EQ(pau("mark2", 7), 'p');
    CHECK_EQ(pau("mark_len", 7), 5);
    CHECK_EQ(pau("mark", 4), ',');
    CHECK_EQ(pau("mark_len", 4), 1);
    CHECK_EQ(pau("follows_pause", 7), 0);
    CHECK_EQ(pau("follows_pause", 8), 1);
    CHECK_EQ(pau("precedes_pause", 7), 1);
    CHECK_EQ(pau("run_index", 7), 0);
    CHECK_EQ(pau("run_index", 8), 1);
    CHECK_EQ(pau("prev_stress", 7), 2);
    CHECK_EQ(pau("ms_in", 7), 300);
    CHECK_EQ(pau("ms_in", 4), 150);
    CHECK_EQ(pau("ms_in", 14), 400);
    CHECK_EQ(pau("closing", 14), 1);
    CHECK_EQ(pau("closing", 4), 0);
    CHECK_EQ(pau("at_start", 4), 0);
    /* the phrase it closes: segment 4 ends the first phrase, 7 lies in the second, 14 ends it */
    CHECK_EQ(pau("p_index", 4), 0);
    CHECK_EQ(pau("p_type", 4), 1);
    CHECK_EQ(pau("p_last", 4), 0);
    CHECK_EQ(pau("p_index", 7), 1);
    CHECK_EQ(pau("p_nuclear", 7), 2);
    CHECK_EQ(pau("p_nword", 7), 3);
    CHECK_EQ(pau("p_nsyl", 7), 3);
    CHECK_EQ(pau("p_last", 14), 1);
    CHECK_EQ(pau("w_accent", 7), -2);
    CHECK_EQ(pau("carry", 7), CLARUS_CARRY_BEFORE);                /* the word after it, word 2 */
    CHECK_EQ(pau("carry", 14), CLARUS_CARRY_ON);                   /* nothing follows: what the stretch leaves */
    CHECK_EQ(pau("lead", 7), 30);
    CHECK_EQ(pau("prev_dur", 7), 140);
    CHECK_EQ(pau("v_head", 7), 50);
    CHECK_EQ(pau("v_head", 14), 60);
    S->seg[7].timed = 0;
    S->seg[6].timed &= (uint8_t)~CLARUS_SEG_DUR_SET;
    CHECK_EQ(pau("lead", 7), NYI);
    CHECK_EQ(pau("prev_dur", 7), NYI);
}

static void phones(void)
{
    rebuild();
    CHECK_EQ(rea("ph", 3), FX_PH_A);
    CHECK_EQ(rea("ph_prev", 3), FX_PH_K);
    CHECK_EQ(rea("ph_next", 3), FX_PH_S);
    CHECK_EQ(rea("ph_prev", 0), CLARUS_FEAT_EDGE);
    CHECK_EQ(rea("cls_prev", 0), CLARUS_FEAT_EDGE);
    CHECK_EQ(rea("ph_next3", 7), CLARUS_FEAT_EDGE);
    CHECK_EQ(rea("ph_next3", 5), FX_PH_AI);
    CHECK_EQ(rea("ju_before", 3), CLARUS_JU_NONE);
    CHECK_EQ(rea("ju_after", 3), CLARUS_JU_PAUSE);                 /* a pause is due before word 1 */
    CHECK_EQ(rea("ju_after", 1), CLARUS_JU_SYLLABLE);
    CHECK_EQ(rea("ju_after", 5), CLARUS_JU_PAUSE);                 /* two annotation pauses before word 2 */
    CHECK_EQ(rea("ju_after", 6), CLARUS_JU_WORD);                  /* none before word 3 */
    CHECK_EQ(rea("ju_before", 0), CLARUS_JU_EDGE);
    CHECK_EQ(rea("ju_after", 8), CLARUS_JU_EDGE);
    CHECK_EQ(rea("pos_syl", 3), CLARUS_POS_LAST);
    CHECK_EQ(rea("pos_word", 3), CLARUS_POS_LAST);
    CHECK_EQ(rea("pos_word", 2), CLARUS_POS_MID);
    CHECK_EQ(rea("pos_word", 6), CLARUS_POS_ONLY);
    CHECK_EQ(rea("pos_phrase", 0), CLARUS_POS_FIRST);
    CHECK_EQ(rea("pos_phrase", 3), CLARUS_POS_LAST);               /* phrase 0 is the first word's alone */
    CHECK_EQ(rea("nucleus", 3), 1);
    CHECK_EQ(rea("nucleus", 2), 0);
    CHECK_EQ(rea("syl_nph", 3), 2);
    CHECK_EQ(rea("ph_in_syl", 3), 1);
    CHECK_EQ(rea("stress", 4), 2);
    CHECK_EQ(rea("stress_prev", 4), 0);
    CHECK_EQ(rea("stress_next", 4), 0);
    CHECK_EQ(rea("stress_prev", 0), CLARUS_FEAT_EDGE);
    CHECK_EQ(rea("same_syl_prev", 3), 1);
    CHECK_EQ(rea("same_syl_prev", 2), 0);
    CHECK_EQ(rea("same_word_next", 3), 0);
    CHECK_EQ(rea("same_word_next", 2), 1);
    CHECK_EQ(rea("w_accent", 4), -2);
    CHECK_EQ(rea("syl_last", 3), 1);
    CHECK_EQ(rea("w_first", 4), 1);
    CHECK_EQ(rea("w_last", 4), 0);
    CHECK_EQ(rea("w_to_end", 4), 2);
    CHECK_EQ(rea("p_type", 4), 0);
    CHECK_EQ(rea("place", 4), 0);
    CHECK_EQ(rea("voiced", 0), 1);
    CHECK_EQ(rea("voiced", 2), 0);
    /* a voided pause is no juncture */
    S->brk[0].voided = 1;
    CHECK_EQ(rea("ju_after", 3), CLARUS_JU_PHRASE);
}

static void syllables(void)
{
    clarus_pitch_state st;

    rebuild();
    CHECK_EQ(pit("stress", 0, NULL), 1);
    CHECK_EQ(pit("nuc_snd", 0, NULL), FX_SN_A);
    CHECK_EQ(pit("nuc_cls", 0, NULL), CLARUS_CL_VOWEL);
    CHECK_EQ(pit("syl_dur", 0, NULL), 160);
    CHECK_EQ(pit("nuc_dur", 0, NULL), 100);
    CHECK_EQ(pit("pre_dur", 0, NULL), 60);
    CHECK_EQ(pit("nuc_dur", 4, NULL), 180);                      /* the diphthong, two sounds */
    CHECK_EQ(pit("pos_word", 0, NULL), CLARUS_POS_FIRST);
    CHECK_EQ(pit("pos_word", 1, NULL), CLARUS_POS_LAST);
    CHECK_EQ(pit("stress_prev", 0, NULL), CLARUS_FEAT_EDGE);
    CHECK_EQ(pit("stress_next", 0, NULL), 0);
    CHECK_EQ(pit("syl_to_end", 0, NULL), 1);
    CHECK_EQ(pit("syl_to_end", 1, NULL), 0);
    CHECK_EQ(pit("syl_last", 1, NULL), 1);
    CHECK_EQ(pit("syl_in_phrase", 3, NULL), 1);
    CHECK_EQ(pit("p_nsyl", 3, NULL), 3);
    CHECK_EQ(pit("w_in_phrase", 4, NULL), 2);
    CHECK_EQ(pit("accent_prev", 0, NULL), CLARUS_FEAT_EDGE);
    CHECK_EQ(pit("accent_next", 0, NULL), -2);
    CHECK_EQ(pit("pause_after", 1, NULL), CLARUS_PAUSE_BOUNDARY);
    CHECK_EQ(pit("pause_ms", 1, NULL), 150);
    CHECK_EQ(pit("pause_after", 0, NULL), 0);
    CHECK_EQ(pit("v_pitch", 0, NULL), 786);
    CHECK_EQ(pit("v_head", 3, NULL), 60);
    /* the stage's state; none given is not yet */
    CHECK_EQ(pit("last_v", 2, NULL), NYI);
    CHECK_EQ(pit("same_phrase", 2, NULL), NY);
    st.last_t = 500;
    st.last_v = 1044;
    st.last_class = 3;
    st.accents_in_phrase = 2;
    st.phrase = 1;
    st.next_syl = 2;
    CHECK_EQ(pit("last_v", 2, &st), 1044);
    CHECK_EQ(pit("last_class", 2, &st), 3);
    CHECK_EQ(pit("last_dt", 2, &st), 30);
    CHECK_EQ(pit("accents_so_far", 2, &st), 2);
    CHECK_EQ(pit("same_phrase", 2, &st), 1);
    CHECK_EQ(pit("same_phrase", 0, &st), 0);
    CHECK_EQ(pit("accents_so_far", 0, &st), 0);
    st.last_t = -1;
    CHECK_EQ(pit("last_v", 2, &st), NYI);
    CHECK_EQ(pit("same_phrase", 2, &st), 0);
    /* a syllable whose pieces are not all settled has no length yet */
    S->seg[5].timed &= (uint8_t)~CLARUS_SEG_DUR_SET;
    CHECK_EQ(pit("syl_dur", 2, NULL), NYI);
    CHECK_EQ(pit("nuc_dur", 2, NULL), 140);
    CHECK_EQ(pit("pre_dur", 2, NULL), NYI);
}

static void anchors(void)
{
    int32_t a[CLARUS_AN_N];

    rebuild();
    /* segment 1: the nucleus of the first syllable of the stretch */
    clarus_feat_anchors(&L, S, 1, a);
    CHECK_EQ(a[CLARUS_AN_S], 60);
    CHECK_EQ(a[CLARUS_AN_A], 90);
    CHECK_EQ(a[CLARUS_AN_F], 60);
    CHECK_EQ(a[CLARUS_AN_R], 160);
    CHECK_EQ(a[CLARUS_AN_B], 160);
    CHECK_EQ(a[CLARUS_AN_M], 110);
    CHECK_EQ(a[CLARUS_AN_PA], 0);
    CHECK_EQ(a[CLARUS_AN_NA], 180);                    /* the lead of the first segment after the syllable */
    CHECK_EQ(a[CLARUS_AN_NF], 160);
    CHECK_EQ(a[CLARUS_AN_NB], UN);                     /* its end is not settled */
    CHECK_EQ(a[CLARUS_AN_N2A], UN);
    CHECK_EQ(a[CLARUS_AN_N2B], UN);
    CHECK_EQ(a[CLARUS_AN_N3A], UN);
    CHECK_EQ(a[CLARUS_AN_YNA], 180);
    CHECK_EQ(a[CLARUS_AN_YS], 0);
    CHECK_EQ(a[CLARUS_AN_YB], 160);
    CHECK_EQ(a[CLARUS_AN_NUS], 60);
    CHECK_EQ(a[CLARUS_AN_NUA], 90);
    CHECK_EQ(a[CLARUS_AN_NUB], 160);
    CHECK_EQ(a[CLARUS_AN_WS], 0);
    CHECK_EQ(a[CLARUS_AN_WB], UN);                     /* the word goes on in the next syllable */
    CHECK_EQ(a[CLARUS_AN_HS], 0);
    for (int i = CLARUS_AN_HS + 1; i < CLARUS_AN_N; i++)
        CHECK_EQ(a[i], UN);
    /* segment 0: a stop with a release piece */
    clarus_feat_anchors(&L, S, 0, a);
    CHECK_EQ(a[CLARUS_AN_R], 45);
    CHECK_EQ(a[CLARUS_AN_B], 60);
    CHECK_EQ(a[CLARUS_AN_PA], UN);                     /* nothing before the first segment */
    CHECK_EQ(a[CLARUS_AN_NB], 160);                    /* inside the syllable */
    CHECK_EQ(a[CLARUS_AN_N2A], 180);                   /* the transition into the segment after it */
    CHECK_EQ(a[CLARUS_AN_N2B], UN);
    /* the end of a syllable that ends a word */
    clarus_feat_anchors(&L, S, 3, a);
    CHECK_EQ(a[CLARUS_AN_WB], 350);
    CHECK_EQ(a[CLARUS_AN_YNA], 380);                   /* the pause's lead */
    CHECK_EQ(a[CLARUS_AN_NA], 380);
    /* an /h/ folded into a word's first sound: its lead is final only once its word is taken up */
    clarus_feat_anchors(&L, S, 6, a);
    CHECK_EQ(a[CLARUS_AN_A], 695);
    CHECK_EQ(a[CLARUS_AN_PA], 531);
    CHECK_EQ(a[CLARUS_AN_NUS], 620);
    CHECK_EQ(a[CLARUS_AN_WS], 530);
    CHECK_EQ(a[CLARUS_AN_WB], 760);
    CHECK_EQ(a[CLARUS_AN_HS], 530);                    /* the boundary pause before it is in no phrase */
    CHECK_EQ(a[CLARUS_AN_YNA], 790);
    S->seg[7].timed &= (uint8_t)~CLARUS_SEG_LEAD_FINAL;
    clarus_feat_anchors(&L, S, 6, a);
    CHECK_EQ(a[CLARUS_AN_NA], UN);
    CHECK_EQ(a[CLARUS_AN_YNA], UN);
    CHECK_EQ(a[CLARUS_AN_B], 760);
    S->seg[7].timed |= CLARUS_SEG_LEAD_FINAL;
    /* a lead of two pieces: where it is divided */
    clarus_feat_anchors(&L, S, 9, a);
    CHECK_EQ(a[CLARUS_AN_S], 1086);
    CHECK_EQ(a[CLARUS_AN_F], 1098);
    CHECK_EQ(a[CLARUS_AN_A], 1116);
    CHECK_EQ(a[CLARUS_AN_PA], 1036);
    CHECK_EQ(a[CLARUS_AN_NA], 1188);
    CHECK_EQ(a[CLARUS_AN_NB], UN);
    /* a longer syllable: three on, and the nucleus of two sounds */
    clarus_feat_anchors(&L, S, 10, a);
    CHECK_EQ(a[CLARUS_AN_R], 1229);
    CHECK_EQ(a[CLARUS_AN_B], 1238);
    CHECK_EQ(a[CLARUS_AN_NB], 1242);
    CHECK_EQ(a[CLARUS_AN_N2A], 1262);
    CHECK_EQ(a[CLARUS_AN_N2B], 1352);
    CHECK_EQ(a[CLARUS_AN_N3A], 1387);
    CHECK_EQ(a[CLARUS_AN_YNA], 1467);
    CHECK_EQ(a[CLARUS_AN_WB], 1422);
    CHECK_EQ(a[CLARUS_AN_NUS], 1242);
    CHECK_EQ(a[CLARUS_AN_NUA], 1262);
    CHECK_EQ(a[CLARUS_AN_NUB], 1422);
    /* a pause is a syllable of its own */
    clarus_feat_anchors(&L, S, 4, a);
    CHECK_EQ(a[CLARUS_AN_S], 350);
    CHECK_EQ(a[CLARUS_AN_B], 530);
    CHECK_EQ(a[CLARUS_AN_NA], 531);
    CHECK_EQ(a[CLARUS_AN_NUS], UN);
    CHECK_EQ(a[CLARUS_AN_WS], UN);
    CHECK_EQ(a[CLARUS_AN_HS], UN);
    CHECK_EQ(a[CLARUS_AN_PA], 230 + 25);
    /* a span not yet settled in the syllable: no anchor at its end */
    S->seg[3].timed &= (uint8_t)~CLARUS_SEG_DUR_SET;
    clarus_feat_anchors(&L, S, 2, a);
    CHECK_EQ(a[CLARUS_AN_B], 230);
    CHECK_EQ(a[CLARUS_AN_NB], UN);
    CHECK_EQ(a[CLARUS_AN_YB], UN);
    CHECK_EQ(a[CLARUS_AN_YNA], UN);
    /* out of range: all unset */
    clarus_feat_anchors(&L, S, 99, a);
    for (int i = 0; i < CLARUS_AN_N; i++)
        CHECK_EQ(a[i], UN);
}

static void syllable_tones(void)
{
    rebuild();
    CHECK(S->nsyl >= 3);
    S->syl[0].tone = 1;
    S->syl[1].tone = 3;
    S->syl[2].tone = 4;
    CHECK_EQ(dur("tone", 0), 1);
    CHECK_EQ(dur("tone_prev", 0), CLARUS_FEAT_EDGE);
    CHECK_EQ(dur("tone_next", 0), 3);
    CHECK_EQ(dur("tone", 2), 3);
    CHECK_EQ(dur("tone_prev", 2), 1);
    CHECK_EQ(dur("tone_next", 2), 4);
    CHECK_EQ(dur("tone", 4), CLARUS_FEAT_EDGE); /* pause is in no syllable */
    CHECK_EQ(pit("tone", 0, NULL), 1);
    CHECK_EQ(pit("tone_prev", 0, NULL), CLARUS_FEAT_EDGE);
    CHECK_EQ(pit("tone_next", 0, NULL), 3);
    CHECK_EQ(pit("tone", 1, NULL), 3);
    CHECK_EQ(pit("tone_prev", 1, NULL), 1);
    CHECK_EQ(pit("tone_next", 1, NULL), 4);
    CHECK_EQ(pit("tone", S->nsyl - 1, NULL), S->syl[S->nsyl - 1].tone);
    CHECK_EQ(pit("tone_next", S->nsyl - 1, NULL), CLARUS_FEAT_EDGE);
}

int main(int argc, char **argv)
{
    if (argc < 2 || feat_lang(&L, argv[1], "core") != 0) {
        fprintf(stderr, "no fixture pack\n");
        return 1;
    }
    segment_context();
    horizon_of_words();
    stage_f_block();
    pieces();
    pauses();
    phones();
    syllables();
    anchors();
    syllable_tones();
    return clarus_test_end();
}
