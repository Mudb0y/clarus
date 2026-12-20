/*
 * tests/unit/t_realise_toy.c -- stage C on a fixture language (model/realise.h).
 *
 * The pack is tests/vectors/realise/packs/toy: seven phonemes, seven sounds, and a synthetic
 * realisation model in which every leaf kind is exercised: a phone with no segment (/h/, noted
 * on the following sound), a phone with two sounds (a diphthong), a `glottal` note at the start
 * of a stretch, and a flap whose `of` is another output's guess. All values are constructed for
 * test coverage.
 *
 * What is held: the segments and their fields, word by word and across a pause that lies inside
 * a phrase; the positions in syllable, word and phrase, the last of a phrase being decided by
 * what comes after it; the syllables' runs; the pauses (kind, break, phrase, voice) and the
 * closing pause, which is final; the invariants of utt.h on the result; the feature watch; and
 * the refusals (a word out of turn, a close before the words, a second close, a language with
 * no model).
 */
#include "test.h"

#include <stdio.h>
#include <stdlib.h>

#include "base/arena.h"
#include "lang/langdata.h"
#include "model/feat_schema.h"
#include "model/realise.h"
#include "model/segment_rule.h"
#include "pack/pack.h"
#include "utt/utt.h"

enum { PH_A, PH_I, PH_T, PH_K, PH_H, PH_F, PH_AI };
enum { SN_PAUSE, SN_A, SN_I, SN_T, SN_K, SN_Y, SN_F };

static uint8_t *slurp(const char *path, size_t *size)
{
    FILE *fp = fopen(path, "rb");
    uint8_t *buf;
    long n;

    if (fp == NULL)
        return NULL;
    fseek(fp, 0, SEEK_END);
    n = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    buf = malloc(n > 0 ? (size_t)n : 1);
    if (buf == NULL || fread(buf, 1, (size_t)n, fp) != (size_t)n) {
        fclose(fp);
        free(buf);
        return NULL;
    }
    fclose(fp);
    *size = (size_t)n;
    return buf;
}

static int ph_of(char c)
{
    switch (c) {
    case 'a': return PH_A;
    case 'i': return PH_I;
    case 't': return PH_T;
    case 'k': return PH_K;
    case 'h': return PH_H;
    case 'F': return PH_F;
    default:  return PH_AI;         /* 'A' */
    }
}

/* Appends a word of the given phrase made of the syllables of `text`, which are separated by '.'
   and whose phones are single characters (A is the diphthong). The first syllable is stressed. */
static void add_word(clarus_stretch *s, uint16_t phrase, const char *text, uint16_t nbrk_before, uint16_t brk_before)
{
    int w = clarus_stretch_add_word(s), y = -1;
    int first = 1;

    CHECK(w >= 0);
    s->word[w].phrase = phrase;
    s->word[w].syl0 = (uint16_t)s->nsyl;
    s->word[w].nbrk_before = (uint8_t)nbrk_before;
    s->word[w].brk_before = brk_before;
    for (const char *p = text; *p; p++) {
        if (y < 0 || *p == '.') {
            y = clarus_stretch_add_syl(s);
            CHECK(y >= 0);
            s->syl[y].word = (uint16_t)w;
            s->syl[y].phone0 = (uint16_t)s->nphone;
            s->syl[y].stress = first ? 1 : 0;
            first = 0;
            s->word[w].nsyl++;
            if (*p == '.')
                continue;
        }
        int k = clarus_stretch_add_phone(s);
        CHECK(k >= 0);
        s->phone[k].ph = (uint16_t)ph_of(*p);
        s->phone[k].syl = (uint16_t)y;
        s->syl[y].nphone++;
    }
}

static int add_break(clarus_stretch *s, int pause, int in_phrase, uint16_t phrase, uint16_t after_word, int ms)
{
    int b = clarus_stretch_add_break(s);

    CHECK(b >= 0);
    s->brk[b].kind = in_phrase ? CLARUS_BK_ANNOT : CLARUS_BK_SENTENCE;
    s->brk[b].pause = (uint8_t)pause;
    s->brk[b].in_phrase = (uint8_t)in_phrase;
    s->brk[b].phrase = in_phrase ? phrase : CLARUS_NONE;
    s->brk[b].after_word = after_word;
    s->brk[b].ctl = CLARUS_NONE;
    s->brk[b].ms = ms;
    return b;
}

static clarus_stretch *new_stretch(clarus_arena **a)
{
    clarus_stretch *s = NULL;
    clarus_voice_state v;

    if (*a != NULL)
        clarus_arena_destroy(*a);
    CHECK_EQ(clarus_arena_create(a, 1 << 12, 1 << 24), 0);
    CHECK_EQ(clarus_stretch_new(*a, &s), 0);
    memset(&v, 0, sizeof v);
    v.preset = 1;
    v.rate_hz = 11025;
    CHECK(clarus_stretch_add_voice(s, &v) >= 0);
    s->close = CLARUS_CLOSE_SENTENCE;
    return s;
}

/* `hat` and `A.Fi`, one phrase, an annotation pause inside it between the words, then the closing
   pause. */
static clarus_stretch *two_words(clarus_arena **a)
{
    clarus_stretch *s = new_stretch(a);
    int p = clarus_stretch_add_phrase(s);

    CHECK(p >= 0);
    s->phrase[p].word0 = 0;
    s->phrase[p].nword = 2;
    add_word(s, 0, "hat", 0, 0);
    add_break(s, CLARUS_PAUSE_ANNOTATION, 1, 0, 0, 300);
    add_word(s, 0, "A.Fi", 1, 0);
    s->brk_final = (uint16_t)add_break(s, CLARUS_PAUSE_BOUNDARY, 0, 0, 1, CLARUS_MS_MODEL);
    return s;
}

static struct { int calls; int bad; uint32_t last_phone; } watched;

static void watch_vector(void *ctx, const clarus_stretch *s, int set, uint32_t item, const int32_t *vec, int n)
{
    int ph_index = clarus_feat_index(CLARUS_FS_REALISE, "ph");

    (void)ctx;
    watched.calls++;
    if (set != CLARUS_FS_REALISE || n <= ph_index || ph_index < 0 || item >= s->nphone ||
        vec[ph_index] != s->phone[item].ph)
        watched.bad++;
    watched.last_phone = item;
}

static void check_two_words(const clarus_langdata *L)
{
    clarus_arena *a = NULL;
    clarus_stretch *s = two_words(&a);
    clarus_feat_watch w = { NULL, watch_vector };
    const char *where = NULL;
    int rc;
    static const struct { uint16_t sound, of; uint8_t onset, kind, stress; uint16_t syl, word; uint8_t sp, wp, pp; } want[] = {
        /* hat: the /h/ is folded into the vowel */
        { SN_A,     CLARUS_NONE, CLARUS_ONSET_H,    CLARUS_SEG_PHONE,  1, 0, 0, CLARUS_POS_FIRST, CLARUS_POS_FIRST, CLARUS_POS_FIRST },
        { SN_T,     CLARUS_NONE, CLARUS_ONSET_NONE, CLARUS_SEG_PHONE,  1, 0, 0, CLARUS_POS_LAST,  CLARUS_POS_LAST,  CLARUS_POS_MID },
        /* the annotation pause, inside the phrase */
        { SN_PAUSE, CLARUS_NONE, CLARUS_ONSET_NONE, CLARUS_SEG_PAUSE,  0, CLARUS_NONE, CLARUS_NONE, 0, 0, CLARUS_POS_MID },
        /* A.Fi: the diphthong is two sounds, each a part of it; the flap's `of` is the guess */
        { SN_A,     PH_AI,    CLARUS_ONSET_NONE, CLARUS_SEG_PHONE,  1, 1, 1, CLARUS_POS_FIRST, CLARUS_POS_FIRST, CLARUS_POS_MID },
        { SN_Y,     PH_AI,    CLARUS_ONSET_NONE, CLARUS_SEG_PHONE,  1, 1, 1, CLARUS_POS_LAST,  CLARUS_POS_MID,   CLARUS_POS_MID },
        { SN_F,     PH_K,     CLARUS_ONSET_NONE, CLARUS_SEG_PHONE,  0, 2, 1, CLARUS_POS_FIRST, CLARUS_POS_MID,   CLARUS_POS_MID },
        { SN_I,     CLARUS_NONE, CLARUS_ONSET_NONE, CLARUS_SEG_PHONE,  0, 2, 1, CLARUS_POS_LAST,  CLARUS_POS_LAST,  CLARUS_POS_LAST },
        /* the closing pause lies in no phrase */
        { SN_PAUSE, CLARUS_NONE, CLARUS_ONSET_NONE, CLARUS_SEG_CLOSING_PAUSE, 0, CLARUS_NONE, CLARUS_NONE, 0, 0, 0 }
    };

    CHECK_EQ(clarus_realise_ready(L), 0);
    /* out of turn, and a close before the words are all realised */
    CHECK_EQ(clarus_realise_word(L, s, 1, NULL), CLARUS_E_STATE);
    CHECK_EQ(clarus_realise_close(L, s), CLARUS_E_STATE);
    /* the features alone realise nothing */
    CHECK_EQ(clarus_realise_features(L, s, 0, &w), 0);
    CHECK_EQ(s->nseg, 0);
    CHECK_EQ(watched.calls, 3);
    CHECK_EQ(watched.bad, 0);
    CHECK_EQ(s->words_realised, 0);

    CHECK_EQ(clarus_realise_word(L, s, 0, NULL), 0);
    CHECK_EQ(s->words_realised, 1);
    CHECK_EQ(s->nseg, 2);
    CHECK_EQ(clarus_realise_word(L, s, 0, NULL), CLARUS_E_STATE);
    CHECK_EQ(clarus_realise_word(L, s, 1, &w), 0);
    CHECK_EQ(watched.calls, 3 + 3);
    CHECK_EQ(watched.last_phone, 5);
    CHECK_EQ(watched.bad, 0);
    CHECK_EQ(s->nseg, 7);
    CHECK_EQ(clarus_realise_close(L, s), 0);
    CHECK_EQ(clarus_realise_close(L, s), CLARUS_E_STATE);
    CHECK_EQ(s->nseg, 8);
    for (uint32_t i = 0; i < 8 && i < s->nseg; i++) {
        const clarus_seg *g = &s->seg[i];

        CHECK_EQ(g->sound, want[i].sound);
        CHECK_EQ(g->of, want[i].of);
        CHECK_EQ(g->onset, want[i].onset);
        CHECK_EQ(g->kind, want[i].kind);
        CHECK_EQ(g->stress, want[i].stress);
        CHECK_EQ(g->syl, want[i].syl);
        CHECK_EQ(g->word, want[i].word);
        CHECK_EQ(g->link, 0);
        CHECK_EQ(g->voice, 0);
        if (g->kind == CLARUS_SEG_PHONE) {
            CHECK_EQ(g->syl_pos, want[i].sp);
            CHECK_EQ(g->word_pos, want[i].wp);
            CHECK_EQ(g->phrase, 0);
            CHECK_EQ(g->brk, CLARUS_NONE);
        } else {
            CHECK(g->brk < s->nbrk);
        }
        if (g->phrase != CLARUS_NONE)
            CHECK_EQ(g->phrase_pos, want[i].pp);
        CHECK_EQ(g->final, i == 7);
    }
    CHECK_EQ(s->seg[2].brk, 0);
    CHECK_EQ(s->seg[2].phrase, 0);
    CHECK_EQ(s->seg[7].brk, s->brk_final);
    CHECK_EQ(s->seg[7].phrase, CLARUS_NONE);
    /* each syllable's segments are a run */
    CHECK_EQ(s->syl[0].seg0, 0);
    CHECK_EQ(s->syl[0].nseg, 2);
    CHECK_EQ(s->syl[1].seg0, 3);
    CHECK_EQ(s->syl[1].nseg, 2);
    CHECK_EQ(s->syl[2].seg0, 5);
    CHECK_EQ(s->syl[2].nseg, 2);
    rc = clarus_stretch_check(&L->inv, s, CLARUS_CHK_PLAN, &where);
    CHECK_EQ(rc, 0);
    if (rc != 0)
        fprintf(stderr, "the plan fails: %s\n", where != NULL ? where : "(no reason given)");
    clarus_arena_destroy(a);
    a = NULL;
}

static void check_start_of_stretch(const clarus_langdata *L)
{
    clarus_arena *a = NULL;
    clarus_stretch *s = new_stretch(&a);
    int p = clarus_stretch_add_phrase(s);
    const char *where = NULL;

    s->phrase[p].word0 = 0;
    s->phrase[p].nword = 1;
    add_word(s, 0, "ik", 0, 0);
    s->brk_final = (uint16_t)add_break(s, CLARUS_PAUSE_BOUNDARY, 0, 0, 0, CLARUS_MS_MODEL);
    CHECK_EQ(clarus_realise_word(L, s, 0, NULL), 0);
    CHECK_EQ(clarus_realise_close(L, s), 0);
    CHECK_EQ(s->nseg, 3);
    CHECK_EQ(s->seg[0].sound, SN_I);
    CHECK_EQ(s->seg[0].onset, CLARUS_ONSET_GLOTTAL);        /* a vowel that begins a stretch */
    CHECK_EQ(s->seg[1].sound, SN_K);
    CHECK_EQ(s->seg[1].onset, CLARUS_ONSET_NONE);
    CHECK_EQ(s->seg[0].syl_pos, CLARUS_POS_FIRST);
    CHECK_EQ(s->seg[1].syl_pos, CLARUS_POS_LAST);
    CHECK_EQ(s->seg[0].word_pos, CLARUS_POS_FIRST);
    CHECK_EQ(s->seg[0].phrase_pos, CLARUS_POS_FIRST);
    CHECK_EQ(s->seg[1].phrase_pos, CLARUS_POS_LAST);        /* the closing pause lies in no phrase */
    CHECK_EQ(s->seg[2].kind, CLARUS_SEG_CLOSING_PAUSE);
    CHECK_EQ(s->seg[2].voice, s->seg[1].voice);
    CHECK_EQ(clarus_stretch_check(&L->inv, s, CLARUS_CHK_PLAN, &where), 0);
    clarus_arena_destroy(a);
    a = NULL;

    /* a stretch with no word is the closing pause alone */
    s = new_stretch(&a);
    s->brk_final = (uint16_t)add_break(s, CLARUS_PAUSE_BOUNDARY, 0, CLARUS_NONE, CLARUS_NONE, CLARUS_MS_MODEL);
    CHECK_EQ(clarus_realise_close(L, s), 0);
    CHECK_EQ(s->nseg, 1);
    CHECK_EQ(s->seg[0].kind, CLARUS_SEG_CLOSING_PAUSE);
    CHECK_EQ(s->seg[0].final, 1);
    CHECK_EQ(clarus_stretch_check(&L->inv, s, CLARUS_CHK_PLAN, &where), 0);
    clarus_arena_destroy(a);
    a = NULL;
}

static void check_voided_pause(const clarus_langdata *L)
{
    clarus_arena *a = NULL;
    clarus_stretch *s = new_stretch(&a);
    int p = clarus_stretch_add_phrase(s);

    s->phrase[p].word0 = 0;
    s->phrase[p].nword = 2;
    add_word(s, 0, "ta", 0, 0);
    add_break(s, CLARUS_PAUSE_ANNOTATION, 1, 0, 0, 100);
    s->brk[0].voided = 1;
    add_word(s, 0, "ka", 1, 0);
    s->brk_final = (uint16_t)add_break(s, CLARUS_PAUSE_BOUNDARY, 0, 0, 1, CLARUS_MS_MODEL);
    CHECK_EQ(clarus_realise_word(L, s, 0, NULL), 0);
    CHECK_EQ(clarus_realise_word(L, s, 1, NULL), 0);
    CHECK_EQ(clarus_realise_close(L, s), 0);
    CHECK_EQ(s->nseg, 5);                       /* t a k a and the closing pause: the voided one makes none */
    for (uint32_t i = 0; i < s->nseg; i++)
        CHECK(s->seg[i].kind != CLARUS_SEG_PAUSE);
    CHECK_EQ(s->seg[1].phrase_pos, CLARUS_POS_MID);
    CHECK_EQ(s->seg[2].phrase_pos, CLARUS_POS_MID);
    CHECK_EQ(s->seg[3].phrase_pos, CLARUS_POS_LAST);
    clarus_arena_destroy(a);
    a = NULL;
}

#ifdef CLARUS_RULE_VM
static void test_segment_program(void)
{
    /* Phone 0 yields one sound, phone 1 yields two with source.
       Fold an h onset into the first sound at the left edge. */
    uint8_t bytes[] = {
        1, 0, RULE_SOURCE | 2, RULE_SOURCE | 3,
        1, 0, 0, 0, 0, 0, 0, 0, 128,
        1, RULE_H, RULE_PREV, 0, 0, RULE_PLAIN
    };
    clarus_seg_vm seg;
    int16_t result[RULE_RECORD];
    int32_t features[SEG_FEATURES] = { 0 };
    unsigned clause = 0;

    for (size_t size = 0; size < sizeof bytes; size++) {
        CHECK_EQ(clarus_seg_open(&seg, bytes, size, 2, 4, RULE_SEG_VERSION), CLARUS_E_DATA);
        CHECK(seg.spelling == NULL);
    }
    CHECK_EQ(clarus_seg_open(&seg, bytes, sizeof bytes, 2, 4, RULE_SEG_VERSION), CLARUS_E_OK);
    features[SEG_R_PH] = 1;
    features[SEG_R_PH_PREV] = CLARUS_FEAT_EDGE;
    CHECK_EQ(clarus_run_segments(&seg, features, result, &clause), 7);
    CHECK_EQ(clause, 0);
    CHECK_EQ(result[0], 2);
    CHECK_EQ(result[1], 2);
    CHECK_EQ(result[2], 1);
    CHECK_EQ(result[3], CLARUS_ONSET_H);
    CHECK_EQ(result[4], 3);
    CHECK_EQ(result[5], 1);
    CHECK_EQ(result[6], 0);
    features[SEG_R_PH_PREV] = 0;
    CHECK_EQ(clarus_run_segments(&seg, features, result, &clause), 7);
    CHECK_EQ(clause, 1);
    CHECK_EQ(result[3], CLARUS_ONSET_NONE);
    features[SEG_R_PH_NEXT] = 256;
    CHECK_EQ(clarus_run_segments(&seg, features, result, NULL), 0);
    features[SEG_R_PH_NEXT] = 0;
    features[SEG_R_PH] = -1;
    CHECK_EQ(clarus_run_segments(&seg, features, result, NULL), 0);

    /* A source substitution only changes the first sound. The upper
       bound is the last phone, not the last sound. */
    bytes[18] = RULE_FROM;
    features[SEG_R_PH] = 1;
    features[SEG_R_CLS_NEXT] = CLARUS_FEAT_EDGE;
    CHECK_EQ(clarus_seg_open(&seg, bytes, sizeof bytes, 2, 4, RULE_SEG_VERSION), CLARUS_E_OK);
    CHECK_EQ(clarus_run_segments(&seg, features, result, NULL), 7);
    CHECK_EQ(result[2], 0);
    CHECK_EQ(result[3], CLARUS_ONSET_NONE);
    CHECK_EQ(result[5], 1);
    features[SEG_R_CLS_NEXT] = 256;
    CHECK_EQ(clarus_run_segments(&seg, features, result, NULL), 0);
    features[SEG_R_CLS_NEXT] = 0;
    features[SEG_R_STRESS] = 4;
    CHECK_EQ(clarus_run_segments(&seg, features, result, NULL), 0);
    bytes[18] = RULE_PLAIN;

    const uint8_t corrupt[][2] = {
        { 0, 4 }, { 1, RULE_SOURCE }, { 4, 255 }, { 13, 0 }, { 14, RULE_FROM + 2 },
        { 15, RULE_INPUTS }, { 16, 1 }, { 17, 1 }, { 18, 255 }
    };
    for (size_t i = 0; i < sizeof corrupt / sizeof corrupt[0]; i++) {
        unsigned offset = corrupt[i][0];
        uint8_t saved = bytes[offset];

        bytes[offset] = corrupt[i][1];
        CHECK_EQ(clarus_seg_open(&seg, bytes, sizeof bytes, 2, 4, RULE_SEG_VERSION), CLARUS_E_DATA);
        bytes[offset] = saved;
    }
}

static void test_scoped_spellings(void)
{
    /* A nested test can fall through on either miss. The indexed phone
       has two traced sounds, with a possible third at a word join. */
    uint8_t bytes[] = {
        1, 0, RULE_SOURCE | 2, RULE_SOURCE | 3,
        1, 0, 5, 0, 0, 0, 0, 0, 0, 0,
        0, 0, 1, 0,
        RULE_PLAIN,
        RULE_IF | RULE_PREV2, CLARUS_RULE_EDGE, 0, 15, 0,
        RULE_IF | RULE_NOT | RULE_PH_INDEX, RULE_SINGLE, 0, 10, 0,
        RULE_EMIT + 2, 1, 1, 2, 2, 3, 4, 3, 0, 1,
        RULE_IF | RULE_AFTER, CLARUS_JU_WORD, 0, 2, 0,
        RULE_LINK, 1, RULE_LINKED
    };
    clarus_seg_vm seg;
    int32_t v[SEG_FEATURES] = { 0 };
    int16_t out[RULE_RECORD];
    unsigned at = 0;
    for (size_t size = 0; size < sizeof bytes; size++) {
        CHECK_EQ(clarus_seg_open(&seg, bytes, size, 2, 4, RULE_SCOPED), CLARUS_E_DATA);
        CHECK(seg.spelling == NULL);
    }
    CHECK_EQ(clarus_seg_open(&seg, bytes, sizeof bytes, 2, 4, 3), CLARUS_E_DATA);
    CHECK_EQ(clarus_seg_open(&seg, bytes, sizeof bytes, 2, 4, RULE_SCOPED), CLARUS_E_OK);
    CHECK_EQ(clarus_run_segments(&seg, v, out, &at), 4);
    CHECK_EQ(at, 0);
    v[SEG_R_PH] = 1;
    CHECK_EQ(clarus_run_segments(&seg, v, out, &at), 7);
    CHECK_EQ(out[3], 4);
    v[SEG_R_PH_PREV2] = CLARUS_FEAT_EDGE;
    v[SEG_R_PH_IN_SYL] = 2;
    v[SEG_R_JU_AFTER] = CLARUS_JU_WORD;
    CHECK_EQ(clarus_run_segments(&seg, v, out, &at), 10);
    CHECK_EQ(out[2], 1);
    CHECK_EQ(out[7], 1);
    CHECK_EQ(out[8], -1);
    CHECK_EQ(out[9], 4);
    v[SEG_R_PH_IN_SYL] = INT32_MAX;
    CHECK_EQ(clarus_run_segments(&seg, v, out, &at), 10);
    CHECK_EQ(at, 11);
    CHECK_EQ(out[2], -1);
    CHECK_EQ(out[3], 2);
    CHECK_EQ(out[5], 1);
    CHECK_EQ(out[6], 4);
    CHECK_EQ(out[8], -2);
    CHECK_EQ(out[9], 1);
    v[SEG_R_STRESS_PREV] = CLARUS_FEAT_EDGE;
    CHECK_EQ(clarus_run_segments(&seg, v, out, NULL), 10);
    v[SEG_R_STRESS_PREV] = 4;
    CHECK_EQ(clarus_run_segments(&seg, v, out, NULL), 0);
    v[SEG_R_STRESS_PREV] = 0;
    v[SEG_R_PH_NEXT3] = 2;
    CHECK_EQ(clarus_run_segments(&seg, v, out, NULL), 0);

    /* A dispatch into a guard operand or into an inner scope is invalid,
       even when its byte would be a perfectly valid return instruction. */
    const uint8_t bad[][2] = {
        { 4, 255 }, { 14, 2 }, { 16, 11 }, { 17, 1 }, { 19, RULE_IF | RULE_INPUTS },
        { 20, RULE_SINGLE + 1 }, { 22, 0 }, { 22, 14 }, { 22, 16 }, { 27, 11 },
        { 29, RULE_EMIT + 3 }, { 30, 0 }, { 33, 4 }, { 34, 4 }, { 38, 5 },
        { 42, 3 }, { 45, 0 }, { 45, 4 }, { 46, RULE_FROM + 2 }, { 46, RULE_IF }
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        unsigned off = bad[i][0];
        uint8_t original = bytes[off];
        bytes[off] = bad[i][1];
        CHECK_EQ(clarus_seg_open(&seg, bytes, sizeof bytes, 2, 4, RULE_SCOPED), CLARUS_E_DATA);
        bytes[off] = original;
    }
}
#endif

static void test_segment_rules(void)
{
    const uint8_t map[] = { 3, SEG_GIVE_H, 5 | SEG_ACCEPT_H, 0, 6, 9 };
    int32_t vec[SEG_FEATURES] = { 0 };
    int16_t rec[7];

    vec[SEG_R_PH] = 0;
    vec[SEG_R_PH_NEXT] = 1;
    CHECK_EQ(clarus_segment_rule(map, 3, vec, rec), 1);
    CHECK_EQ(rec[0], 0);
    vec[SEG_R_PH_NEXT] = CLARUS_FEAT_EDGE;
    CHECK_EQ(clarus_segment_rule(map, 3, vec, rec), 4);
    CHECK_EQ(rec[1], 3);
    CHECK_EQ(rec[3], 0);
    vec[SEG_R_PH] = 1;
    vec[SEG_R_PH_PREV] = 0;
    CHECK_EQ(clarus_segment_rule(map, 3, vec, rec), 4);
    CHECK_EQ(rec[1], 5);
    CHECK_EQ(rec[2], -1);
    CHECK_EQ(rec[3], 1);
    vec[SEG_R_PH_PREV] = CLARUS_FEAT_EDGE;
    CHECK_EQ(clarus_segment_rule(map, 3, vec, rec), 4);
    CHECK_EQ(rec[3], 0);
    vec[SEG_R_PH] = 2;
    CHECK_EQ(clarus_segment_rule(map, 3, vec, rec), 7);
    CHECK_EQ(rec[0], 2);
    CHECK_EQ(rec[1], 6);
    CHECK_EQ(rec[4], 9);
    CHECK_EQ(rec[5], -1);
    CHECK_EQ(rec[6], 0);
    vec[SEG_R_PH] = -1;
    CHECK_EQ(clarus_segment_rule(map, 3, vec, rec), 0);
    vec[SEG_R_PH] = 3;
    CHECK_EQ(clarus_segment_rule(map, 3, vec, rec), 0);
}

int main(int argc, char **argv)
{
    clarus_langdata L;
    char path[512];
    size_t size = 0;
    uint8_t *bytes;
    int rc;

    if (argc < 2) {
        fprintf(stderr, "usage: t_realise_toy BUILD_DIR\n");
        return 2;
    }
    snprintf(path, sizeof path, "%s/tests/packs/realise-toy.pack", argv[1]);
    bytes = slurp(path, &size);
    CHECK(bytes != NULL);
    if (bytes == NULL)
        return clarus_test_end();
    CHECK_EQ(clarus_langdata_open(&L, bytes, size, clarus_feat_schema_at, NULL), CLARUS_E_OK);

    rc = clarus_realise_ready(&L);
    SKIP_IF_NOSYS(rc, "stage C is a stub");
    CHECK_EQ(rc, 0);
#ifdef CLARUS_RULE_VM
    test_segment_program();
    test_scoped_spellings();
#endif
    test_segment_rules();
    check_two_words(&L);
    check_start_of_stretch(&L);
    check_voided_pause(&L);

    /* a language with no realise model cannot realise */
    {
        clarus_langdata none = L;

        none.has_model[CLARUS_MODEL_REALISE] = false;
        CHECK_EQ(clarus_realise_ready(&none), CLARUS_E_DATA);
        none = L;
        none.inv.nsound = 0;
        CHECK_EQ(clarus_realise_ready(&none), CLARUS_E_DATA);
        CHECK_EQ(clarus_realise_ready(NULL), CLARUS_E_ARG);
    }
    free(bytes);
    return clarus_test_end();
}
