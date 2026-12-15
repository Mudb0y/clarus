/*
 * tests/unit/t_utt_fixture.h -- one hand-made stretch, complete to level L5, and a toy inventory.
 *
 * Shared by the tests of the stretch (t_utt_*) and of the level files (t_levels_*). Every number
 * in it is synthetic for test coverage. The text it represents would be something like
 *
 *     baka, <index 7> sa `p300 `vh60 a tai. <string mark "end">
 *
 * in a language of six phonemes: two phrases, four words, five syllables, fifteen segments. It
 * holds one of everything the plan can hold: a stop with a release piece, a lead of two pieces,
 * both onset notes, a phoneme spoken as two sounds, an inserted sound, a boundary pause between
 * phrases, an annotation pause and a head-size pause standing together before one word and
 * inside its phrase, a voice that changes at that word with a flush, marks before a word and
 * after the last word, and the closing pause.
 */
#ifndef CLARUS_T_UTT_FIXTURE_H
#define CLARUS_T_UTT_FIXTURE_H

#include <string.h>

#include "pack/schema.h"
#include "utt/utt.h"

/* ---- the toy inventory ------------------------------------------------------------------------ */

enum { FX_PH_A = 0, FX_PH_B, FX_PH_K, FX_PH_S, FX_PH_T, FX_PH_AI, FX_NPH };
enum { FX_SN_PAUSE = 0, FX_SN_A, FX_SN_B, FX_SN_K, FX_SN_S, FX_SN_T, FX_SN_Y, FX_SN_Q, FX_NSN };

static const clarus_pk_lang fx_facts = {
    0x7FFE0000u, "zz", 5, CLARUS_ENC_CP1252, 0, 0, CLARUS_LF_STRESS_2, { 0, 0, 0 }
};
static const clarus_pk_lang fx_facts_later = {
    0x7FFD0000u, "zy", 1, CLARUS_ENC_CP1252, 0, 0, CLARUS_LF_STRESS_2 | CLARUS_LF_LATER_LINEAGE, { 0, 0, 0 }
};

static const clarus_pk_phoneme fx_phonemes[FX_NPH] = {
    { "a",  CLARUS_CL_VOWEL,     CLARUS_PHF_NUCLEUS | CLARUS_PHF_TYPABLE, CLARUS_FT_VOICED, 0 },
    { "b",  CLARUS_CL_STOP,      CLARUS_PHF_TYPABLE, CLARUS_FT_VOICED, 0 },
    { "k",  CLARUS_CL_STOP,      CLARUS_PHF_TYPABLE, 0, 0 },
    { "s",  CLARUS_CL_FRICATIVE, CLARUS_PHF_TYPABLE, CLARUS_FT_SIBILANT, 0 },
    { "t",  CLARUS_CL_STOP,      CLARUS_PHF_TYPABLE, 0, 0 },
    { "ai", CLARUS_CL_DIPHTHONG, CLARUS_PHF_NUCLEUS | CLARUS_PHF_TYPABLE, CLARUS_FT_VOICED, 0 }
};

static const clarus_pk_sound fx_sounds[FX_NSN] = {
    { "\xa4", CLARUS_CL_PAUSE,     CLARUS_SNF_PAUSE | CLARUS_SNF_REPLY, 0, { 0 }, 0, 0 },
    { "a",    CLARUS_CL_VOWEL,     CLARUS_SNF_REPLY, 0, { 0 }, CLARUS_FT_VOICED, 0 },
    { "b",    CLARUS_CL_STOP,      CLARUS_SNF_REPLY, 0, { 0 }, CLARUS_FT_VOICED, 0 },
    { "k",    CLARUS_CL_STOP,      CLARUS_SNF_REPLY, 0, { 0 }, 0, 0 },
    { "s",    CLARUS_CL_FRICATIVE, CLARUS_SNF_REPLY, 0, { 0 }, CLARUS_FT_SIBILANT, 0 },
    { "t",    CLARUS_CL_STOP,      CLARUS_SNF_REPLY, 0, { 0 }, 0, 0 },
    { "y",    CLARUS_CL_GLIDE,     CLARUS_SNF_REPLY, 0, { 0 }, CLARUS_FT_VOICED, 0 },
    { "?",    CLARUS_CL_GLOTTAL,   0,             0, { 0 }, 0, 0 }
};

static inline clarus_inventory fx_inventory(void)
{
    clarus_inventory inv;
    inv.facts = &fx_facts;
    inv.phoneme = fx_phonemes;
    inv.nphoneme = FX_NPH;
    inv.sound = fx_sounds;
    inv.nsound = FX_NSN;
    return inv;
}

/* ---- the stretch ------------------------------------------------------------------------------- */

enum { FX_NSEG = 15, FX_NWORD = 4, FX_NSYL = 5, FX_NPHRASE = 2, FX_NBRK = 4, FX_NCTL = 4 };

/* only / first / mid / last, from whether the neighbours are of the same unit. */
static inline uint8_t fx_pos(bool before, bool after)
{
    if (before)
        return after ? CLARUS_POS_MID : CLARUS_POS_LAST;
    return after ? CLARUS_POS_FIRST : CLARUS_POS_ONLY;
}

/* One row of the table the segments are made from. */
typedef struct fx_segrow {
    uint16_t sound, of;
    uint8_t  onset, stress;
    uint16_t syl, word, phrase;     /* CLARUS_NONE on a pause, but a pause in a phrase keeps it */
    uint16_t brk;
    clarus_ms   dur, lead, fold, tail;
    uint8_t  flush;
} fx_segrow;

#define FX_N CLARUS_NONE
static const fx_segrow fx_segs[FX_NSEG] = {
    /* sound      of        onset             st  syl   word  phr   brk   dur  lead fold tail fl */
    { FX_SN_B,    FX_N,     CLARUS_ONSET_NONE,    1, 0,    0,    0,    FX_N,  60,   0,  0,  15, 0 },
    { FX_SN_A,    FX_N,     CLARUS_ONSET_NONE,    1, 0,    0,    0,    FX_N, 100,  30,  0,   0, 0 },
    { FX_SN_K,    FX_N,     CLARUS_ONSET_NONE,    0, 1,    0,    0,    FX_N,  70,  20,  0,  10, 0 },
    { FX_SN_A,    FX_N,     CLARUS_ONSET_NONE,    0, 1,    0,    0,    FX_N, 120,  25,  0,   0, 0 },
    { FX_SN_PAUSE, FX_N,    CLARUS_ONSET_NONE,    0, FX_N, FX_N, FX_N, 0,    180,  30,  0,   0, 0 },
    { FX_SN_S,    FX_N,     CLARUS_ONSET_NONE,    2, 2,    1,    1,    FX_N,  90,   1,  0,   0, 0 },
    { FX_SN_A,    FX_N,     CLARUS_ONSET_H,       2, 2,    1,    1,    FX_N, 140,  75,  0,   0, 0 },
    { FX_SN_PAUSE, FX_N,    CLARUS_ONSET_NONE,    0, FX_N, FX_N, 1,    1,    231,  30,  0,   0, 0 },
    { FX_SN_PAUSE, FX_N,    CLARUS_ONSET_NONE,    0, FX_N, FX_N, 1,    2,     95,  45,  0,   0, 0 },
    { FX_SN_A,    FX_N,     CLARUS_ONSET_GLOTTAL, 0, 3,    2,    1,    FX_N,  88,  30, 12,   0, 1 },
    { FX_SN_T,    FX_N,     CLARUS_ONSET_NONE,    1, 4,    3,    1,    FX_N,  64,  14,  0,   9, 0 },
    { FX_SN_Q,    CLARUS_OF_INSERTED, CLARUS_ONSET_NONE, 1, 4, 3,   1,    FX_N,   4,   1,  0,   0, 0 },
    { FX_SN_A,    FX_PH_AI, CLARUS_ONSET_NONE,    1, 4,    3,    1,    FX_N, 110,  20,  0,   0, 0 },
    { FX_SN_Y,    FX_PH_AI, CLARUS_ONSET_NONE,    1, 4,    3,    1,    FX_N,  70,  35,  0,   0, 0 },
    { FX_SN_PAUSE, FX_N,    CLARUS_ONSET_NONE,    0, FX_N, FX_N, FX_N, 3,    445,  45,  0,   0, 0 }
};
/* The stretch is 1,867 ms long; segment 9, where the voice changes, starts at 1,086. */

/*
 * Builds the stretch in `a` up to `level` (CLARUS_CHK_TEXT, _PLAN or _TIMED) and returns 0, or a
 * negative error. At CLARUS_CHK_TIMED seven points are logged as well: points, a hold, a refused
 * point, and one appended when no further segment was to be requested.
 */
static inline int fx_build(clarus_arena *a, clarus_stretch **out, int level)
{
    clarus_stretch *s;
    int rc = clarus_stretch_new(a, &s);
    if (rc != CLARUS_E_OK)
        return rc;
    *out = s;

    /* voices: the one in force at the start, and the one a head-size setting makes */
    clarus_voice_state v;
    memset(&v, 0, sizeof v);
    static const int32_t work0[CLARUS_VW_N] = { 0, 50, 786, 30, 0, 0, 100, 62, 100 };
    memcpy(v.work, work0, sizeof work0);
    v.v[1] = 50;
    v.preset = 1;
    v.rate_hz = 11025;
    if ((rc = clarus_stretch_add_voice(s, &v)) < 0)
        return rc;
    v.work[CLARUS_VW_HEAD] = 60;
    v.v[1] = 60;
    if ((rc = clarus_stretch_add_voice(s, &v)) < 0)
        return rc;

    /* control items: a mark before word 1; the two annotations before word 2; a mark at the end */
    clarus_ctl c;
    memset(&c, 0, sizeof c);
    c.kind = CLARUS_C_MARK_INDEX;
    c.value = 7;
    c.src_len = 4;
    if ((rc = clarus_stretch_add_ctl(s, &c)) < 0)
        return rc;
    memset(&c, 0, sizeof c);
    c.kind = CLARUS_C_PAUSE;
    c.value = 300;
    c.src_len = 5;
    c.route = CLARUS_RT_TEXT;
    if ((rc = clarus_stretch_add_ctl(s, &c)) < 0)
        return rc;
    memset(&c, 0, sizeof c);
    c.kind = CLARUS_C_HEAD;
    c.value = 60;
    c.src_len = 5;
    c.route = CLARUS_RT_TEXT;
    if ((rc = clarus_stretch_add_ctl(s, &c)) < 0)
        return rc;
    memset(&c, 0, sizeof c);
    c.kind = CLARUS_C_MARK_STRING;
    c.ptr = "end";
    c.len = 3;
    c.src_len = 9;
    c.route = CLARUS_RT_TEXT;
    if ((rc = clarus_stretch_add_ctl(s, &c)) < 0)
        return rc;
    s->tail_ctl0 = 3;
    s->ntail_ctl = 1;

    /* phrases */
    for (int p = 0; p < FX_NPHRASE; p++) {
        if ((rc = clarus_stretch_add_phrase(s)) < 0)
            return rc;
        clarus_phrase *ph = &s->phrase[rc];
        ph->word0 = p == 0 ? 0 : 1;
        ph->nword = p == 0 ? 1 : 3;
        ph->type = p == 0 ? 1 : 0;
        ph->nuclear = p == 0 ? 0 : 2;
        ph->tone = p == 0 ? 0 : 1;
        ph->boundary = p == 0 ? 1 : 0;
        ph->brk = p == 0 ? 1 : 2;
    }

    /* words: syllables, levels, items, pauses */
    static const struct { uint16_t phrase, syl0, nsyl; int16_t accent, type, step, emph, brk;
                          int8_t level; uint16_t ctl0, nctl, brk_before; uint8_t nbrk_before;
                          uint16_t voice; int32_t chars; uint8_t carry; } wt[FX_NWORD] = {
        { 0, 0, 2,  5, 1, 0, 0, 3,  1, 0, 0, 0, 0, 0, 11,           0 },
        { 1, 2, 1, -2, 0, 1, 0, 0, -1, 0, 1, 0, 1, 0, 14,           2 },
        { 1, 3, 1,  3, 2, 0, 2, 1,  2, 1, 2, 1, 2, 1, CLARUS_NO_CHARS, 1 },
        { 1, 4, 1,  5, 1, 0, 0, 3,  0, 3, 0, 0, 0, 1, 33,           3 }
    };
    for (int w = 0; w < FX_NWORD; w++) {
        if ((rc = clarus_stretch_add_word(s)) < 0)
            return rc;
        clarus_word *wd = &s->word[rc];
        wd->phrase = wt[w].phrase;
        wd->syl0 = wt[w].syl0;
        wd->nsyl = wt[w].nsyl;
        wd->accent = wt[w].accent;
        wd->type = wt[w].type;
        wd->step = wt[w].step;
        wd->emph = wt[w].emph;
        wd->brk = wt[w].brk;
        wd->level = wt[w].level;
        wd->ctl0 = wt[w].ctl0;
        wd->nctl = wt[w].nctl;
        wd->brk_before = wt[w].brk_before;
        wd->nbrk_before = wt[w].nbrk_before;
        wd->voice = wt[w].voice;
        wd->chars = wt[w].chars;
        wd->carry = wt[w].carry;
    }
    s->word[3].after[0] = '.';

    /* syllables and phones: ba.ka | sa | a | tai */
    static const struct { uint16_t word; uint8_t stress, nphone; uint16_t ph[2]; } yt[FX_NSYL] = {
        { 0, 1, 2, { FX_PH_B, FX_PH_A } },
        { 0, 0, 2, { FX_PH_K, FX_PH_A } },
        { 1, 2, 2, { FX_PH_S, FX_PH_A } },
        { 2, 0, 1, { FX_PH_A, 0 } },
        { 3, 1, 2, { FX_PH_T, FX_PH_AI } }
    };
    for (int y = 0; y < FX_NSYL; y++) {
        if ((rc = clarus_stretch_add_syl(s)) < 0)
            return rc;
        int yi = rc;
        s->syl[yi].word = yt[y].word;
        s->syl[yi].stress = yt[y].stress;
        s->syl[yi].phone0 = (uint16_t)s->nphone;
        s->syl[yi].nphone = yt[y].nphone;
        for (int k = 0; k < yt[y].nphone; k++) {
            if ((rc = clarus_stretch_add_phone(s)) < 0)
                return rc;
            s->phone[rc].ph = yt[y].ph[k];
            s->phone[rc].syl = (uint16_t)yi;
        }
    }

    /* breaks, in the order of the stream */
    static const struct { uint8_t kind, pause, in_phrase; uint16_t phrase, after_word, ctl;
                          int32_t ms, chars; const char *text; } bt[FX_NBRK] = {
        { CLARUS_BK_COMMA,     CLARUS_PAUSE_BOUNDARY,   0, CLARUS_NONE, 0, CLARUS_NONE, 150, 11, "," },
        { CLARUS_BK_ANNOT,     CLARUS_PAUSE_ANNOTATION, 1, 1,        1, 1,        300, 20, "`p300" },
        { CLARUS_BK_HEAD_SIZE, CLARUS_PAUSE_VOICE,      1, 1,        1, 2,        0,   26, "`vh60" },
        { CLARUS_BK_SENTENCE,  CLARUS_PAUSE_BOUNDARY,   0, CLARUS_NONE, 3, CLARUS_NONE, 400, 33, "." }
    };
    for (int b = 0; b < FX_NBRK; b++) {
        if ((rc = clarus_stretch_add_break(s)) < 0)
            return rc;
        clarus_break *bk = &s->brk[rc];
        bk->kind = bt[b].kind;
        bk->pause = bt[b].pause;
        bk->in_phrase = bt[b].in_phrase;
        bk->phrase = bt[b].phrase;
        bk->after_word = bt[b].after_word;
        bk->ctl = bt[b].ctl;
        bk->ms = bt[b].ms;
        bk->chars = bt[b].chars;
        memcpy(bk->text, bt[b].text, strlen(bt[b].text));
    }
    s->brk_final = FX_NBRK - 1;
    s->close = CLARUS_CLOSE_SENTENCE;
    s->utt = 1;
    s->index = 0;
    s->first_seg = 0;
    if (level < CLARUS_CHK_PLAN)
        return CLARUS_E_OK;

    /* segments */
    clarus_ms at = 0;
    for (int i = 0; i < FX_NSEG; i++) {
        const fx_segrow *r = &fx_segs[i];
        if ((rc = clarus_stretch_add_seg(s)) < 0)
            return rc;
        clarus_seg *g = &s->seg[rc];
        bool pause = r->sound == FX_SN_PAUSE;
        g->sound = r->sound;
        g->of = r->of;
        g->onset = r->onset;
        g->stress = r->stress;
        g->kind = !pause ? CLARUS_SEG_PHONE : i == FX_NSEG - 1 ? CLARUS_SEG_CLOSING_PAUSE : CLARUS_SEG_PAUSE;
        g->syl = r->syl;
        g->word = r->word;
        g->phrase = r->phrase;
        g->brk = r->brk;
        g->setup = CLARUS_NONE;
        g->flush = r->flush;
        if (!pause) {
            g->voice = s->word[r->word].voice;
            if (s->syl[r->syl].nseg++ == 0)
                s->syl[r->syl].seg0 = (uint16_t)i;
        } else {
            g->voice = (uint16_t)(i < 9 ? 0 : 1);     /* that of the last sound before it */
        }
        if (level >= CLARUS_CHK_TIMED) {
            g->start = at;
            g->dur = r->dur;
            g->lead = r->lead;
            g->fold = r->fold;
            g->tail = r->tail;
            g->timed = CLARUS_SEG_LEAD_SET | CLARUS_SEG_LEAD_FINAL | CLARUS_SEG_DUR_SET;
            g->final = i == FX_NSEG - 1;
            at += r->dur;
        }
    }
    for (int i = 0; i < FX_NSEG; i++) {
        clarus_seg *g = &s->seg[i];
        const clarus_seg *b = i > 0 ? &s->seg[i - 1] : NULL;
        const clarus_seg *n = i + 1 < FX_NSEG ? &s->seg[i + 1] : NULL;
        if (g->kind == CLARUS_SEG_PHONE) {
            g->syl_pos = fx_pos(b && b->syl == g->syl, n && n->syl == g->syl);
            g->word_pos = fx_pos(b && b->word == g->word, n && n->word == g->word);
        }
        if (g->phrase != CLARUS_NONE)
            g->phrase_pos = fx_pos(b && b->phrase == g->phrase, n && n->phrase == g->phrase);
    }
    s->words_realised = FX_NWORD;
    if (level < CLARUS_CHK_TIMED)
        return CLARUS_E_OK;
    s->segs_requested = FX_NSEG;

    /* a few points, in the order appended, stamped with the segment about to be requested */
    static const struct { clarus_ms t; int32_t v; uint8_t track, kind; uint16_t seg; uint32_t rule; } pt[] = {
        { 0,    0,    CLARUS_T_AV, CLARUS_PT_POINT,   0,        0 },
        { 60,   51,   CLARUS_T_AV, CLARUS_PT_POINT,   0,        3 },
        { 45,   1044, CLARUS_T_F0, CLARUS_PT_POINT,   1,        17 },
        { 160,  1650, CLARUS_T_F2, CLARUS_PT_POINT,   1,        0 },
        { 1086, 47,   CLARUS_T_AV, CLARUS_PT_HOLD,    9,        0 },
        { 1000, -3,   CLARUS_T_AB, CLARUS_PT_REFUSED, 9,        4000000000u },
        { 1783, 0,    CLARUS_T_AV, CLARUS_PT_POINT,   CLARUS_NONE, 1 }
    };
    for (size_t k = 0; k < CLARUS_COUNT(pt); k++) {
        clarus_point p;
        memset(&p, 0, sizeof p);
        p.t = pt[k].t;
        p.v = pt[k].v;
        p.track = pt[k].track;
        p.kind = pt[k].kind;
        p.seg = pt[k].seg;
        p.rule = pt[k].rule;
        if ((rc = clarus_stretch_log_point(s, &p)) < 0)
            return rc;
    }
    return CLARUS_E_OK;
}

/*
 * A second, small stretch modelling cross-word liaison (utt/utt.h, clarus_seg.link): four words in
 * one phrase, three syllables, six sounds and the closing pause.
 * The last sound of word 0 is carried over into word 1's syllable, and word 2 is one sound,
 * carried over into word 3's, so word 2 has no syllable of its own:
 *
 *     sound      b   a   k   a   s   a   _
 *     word       0   0   0   1   2   3
 *     syllable   0   0   1   1   2   2
 *     link               x       x
 *
 * Built to CLARUS_CHK_TIMED. Returns 0 or a negative error.
 */
enum { FXL_NSEG = 7, FXL_NWORD = 4, FXL_NSYL = 3 };

static inline int fx_build_linked(clarus_arena *a, clarus_stretch **out)
{
    static const struct { uint16_t sound, syl, word; uint8_t link; clarus_ms dur, lead; } row[FXL_NSEG] = {
        { FX_SN_B,     0,        0,        0, 50,  0 },
        { FX_SN_A,     0,        0,        0, 80, 20 },
        { FX_SN_K,     1,        0,        1, 60, 15 },
        { FX_SN_A,     1,        1,        0, 90, 30 },
        { FX_SN_S,     2,        2,        1, 70, 20 },
        { FX_SN_A,     2,        3,        0, 95, 25 },
        { FX_SN_PAUSE, CLARUS_NONE, CLARUS_NONE, 0, 445, 45 }
    };
    static const struct { uint16_t syl0, nsyl; int16_t accent; } wt[FXL_NWORD] = {
        { 0, 1, -1 }, { 1, 1, 2 }, { 2, 0, -1 }, { 2, 1, 2 }
    };
    static const struct { uint16_t word; uint8_t nphone; uint16_t ph[2]; } yt[FXL_NSYL] = {
        { 0, 2, { FX_PH_B, FX_PH_A } }, { 1, 2, { FX_PH_K, FX_PH_A } }, { 3, 2, { FX_PH_S, FX_PH_A } }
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
    s->phrase[0].nword = FXL_NWORD;
    s->phrase[0].brk = 2;
    for (int w = 0; w < FXL_NWORD; w++) {
        if ((rc = clarus_stretch_add_word(s)) < 0)
            return rc;
        s->word[rc].syl0 = wt[w].syl0;
        s->word[rc].nsyl = wt[w].nsyl;
        s->word[rc].accent = wt[w].accent;
        s->word[rc].chars = 6 + 4 * w;
    }
    for (int y = 0; y < FXL_NSYL; y++) {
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
    s->brk[0].after_word = FXL_NWORD - 1;
    s->brk[0].ctl = CLARUS_NONE;
    s->brk[0].ms = 400;
    s->brk[0].chars = 18;
    s->brk[0].text[0] = '.';
    s->brk_final = 0;
    s->close = CLARUS_CLOSE_SENTENCE;
    s->utt = 1;
    clarus_ms at = 0;
    for (int i = 0; i < FXL_NSEG; i++) {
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
    for (int i = 0; i < FXL_NSEG; i++) {
        clarus_seg *g = &s->seg[i];
        const clarus_seg *b = i > 0 ? &s->seg[i - 1] : NULL;
        const clarus_seg *n = i + 1 < FXL_NSEG ? &s->seg[i + 1] : NULL;
        if (g->kind != CLARUS_SEG_PHONE)
            continue;
        g->syl_pos = fx_pos(b && b->syl == g->syl, n && n->syl == g->syl);
        g->word_pos = fx_pos(b && b->word == g->word, n && n->word == g->word);
        g->phrase_pos = fx_pos(b && b->phrase == g->phrase, n && n->phrase == g->phrase);
    }
    s->words_realised = FXL_NWORD;
    s->segs_requested = FXL_NSEG;
    return CLARUS_E_OK;
}

#endif /* CLARUS_T_UTT_FIXTURE_H */
