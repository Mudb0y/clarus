/*
 * tests/unit/t_dur_stage.c -- stage D on the hand-made stretch of t_utt_fixture.h, with the toy
 * model of tests/vectors/dur/packs/toy (every length in it invented), in the engine driver's order.
 *
 * Free: the lengths are the toy model's put through the duration stage arithmetic, worked out by hand.
 *   syllable 0 (b a, before k): b has no lead (the stretch's first sound) and a span of 50; the
 *     vowel's lead of 20 and the lead of 20 into k are its nucleus's fixed pieces (after the voiced
 *     b the lead is inside), the stressed nucleus has 30 of room, so it is squeezed:
 *     40 -> q 75, 30, f 750 -> 15 15; then 27, f 900 -> 14 14; the vowel 3. So a = 14 + 3, and
 *     the k of the next syllable has a lead of 14 (+ its span 50).
 *   syllable 1 (k a, before the comma's pause): after the voiceless k the vowel's lead is outside
 *     its nucleus and nothing follows in the phrase, so the vowel has all of its 100: 20 + 100.
 *   the comma: the pause lead of 30 and the 150 of its break: 180.
 * Every segment ends with all three flags and the stretch passes clarus_stretch_check when timed.
 * At P = 5 the squeezed pieces of syllable 0 are floored again; with the k moved into syllable 0
 * the next vowel's lead is inside its nucleus.
 *
 * Forced (the twin): with the fixture's own lengths given, the stage writes exactly them, and the
 * watch sees the engine evaluation order: when a consonant's span is computed the nucleus after it
 * is "not yet", and when the nucleus's is computed the consonant's span is settled.
 */
#include <string.h>

#include "test.h"
#include "t_feat_common.h"

#include "base/arena.h"
#include "model/dur.h"
#include "model/dur_int.h"

static clarus_langdata L;

typedef struct ref { clarus_ms lead, fold, dur, tail; } ref;
static ref R[FX_NSEG];

static int given(void *ctx, const clarus_stretch *s, uint32_t seg, int want,
                 clarus_ms *lead, clarus_ms *fold, clarus_ms *dur, clarus_ms *tail)
{
    (void)ctx; (void)s; (void)want;
    *lead = R[seg].lead;
    *fold = R[seg].fold;
    *dur = R[seg].dur;
    *tail = R[seg].tail;
    return 0;
}

/* What the watch saw of the DUR set: syl_pre_dur and syl_post_dur of each segment. */
static int32_t pre[FX_NSEG], post[FX_NSEG];
static int seen_dur;

static void watch(void *ctx, const clarus_stretch *s, int set, uint32_t item, const int32_t *vec, int n)
{
    (void)ctx; (void)s; (void)n;
    if (set != CLARUS_FS_DUR || item >= FX_NSEG)
        return;
    pre[item] = vec[clarus_feat_index(CLARUS_FS_DUR, "syl_pre_dur")];
    post[item] = vec[clarus_feat_index(CLARUS_FS_DUR, "syl_post_dur")];
    seen_dur++;
}

/* The driver's order (src/engine/drive.c): word k with words up to k+2 realised. */
static int time_all(clarus_stretch *s, const clarus_dur_given *gv, const clarus_feat_watch *w)
{
    clarus_dur_state st;
    uint32_t i = 0;
    int rc;

    clarus_dur_begin(&st);
    for (uint32_t k = 0; k <= s->nword; k++) {
        s->words_realised = k + 3 < s->nword ? k + 3 : s->nword;
        uint32_t end = s->nseg;
        if (k < s->nword) {
            const clarus_word *wd = &s->word[k];
            if (wd->nsyl != 0) {
                const clarus_syl *y = &s->syl[wd->syl0 + wd->nsyl - 1];
                end = (uint32_t)y->seg0 + y->nseg;
            } else {
                end = i;
                while (end < s->nseg && s->seg[end].kind != CLARUS_SEG_PHONE)
                    end++;
            }
        }
        for (; i < end; i++) {
            clarus_seg *g = &s->seg[i];
            if (g->kind != CLARUS_SEG_PHONE)
                rc = clarus_dur_pause(&L, s, i, &st, gv, w);
            else if (g->syl < s->nsyl && s->syl[g->syl].seg0 == i)
                rc = clarus_dur_syllable(&L, s, g->syl, &st, gv, w);
            else
                rc = 0;
            if (rc != 0)
                return rc;
        }
    }
    return 0;
}

static clarus_stretch *fresh(clarus_arena *a)
{
    clarus_stretch *s = NULL;
    CHECK_EQ(fx_build(a, &s, CLARUS_CHK_TIMED), 0);
    for (uint32_t i = 0; s != NULL && i < s->nseg; i++) {
        clarus_seg *g = &s->seg[i];
        R[i] = (ref){ g->lead, g->fold, g->dur, g->tail };
        g->timed = 0;
        g->lead = g->fold = g->dur = g->tail = g->start = 0;
    }
    return s;
}

int main(int argc, char **argv)
{
    char path[512];
    size_t size = 0;
    clarus_arena *a = NULL;

    if (argc < 2) {
        fprintf(stderr, "usage: t_dur_stage BUILD\n");
        return 1;
    }
    snprintf(path, sizeof path, "%s/tests/packs/dur-toy.pack", argv[1]);
    uint8_t *bytes = feat_slurp(path, &size);
    CHECK(bytes != NULL);
    if (bytes == NULL)
        return clarus_test_end();
    CHECK_EQ(clarus_langdata_open(&L, bytes, size, clarus_feat_schema_at, NULL), 0);
    L.inv = fx_inventory();
    CHECK(L.bound_timing == NULL);
    CHECK_EQ(clarus_dur_ready(&L), 0);
    clarus_dur_bind(&L);
    CHECK(L.bound_timing == L.model[CLARUS_MODEL_TIMING].blob);
    CHECK_EQ(clarus_dur_ready(&L), 0);
    /* A replacement model must ignore even a completely empty set of
       indices from a previously bound program. */
    L.bound_timing = bytes;
    CHECK(L.bound_timing != L.model[CLARUS_MODEL_TIMING].blob);
    memset(L.timing_output, 0, sizeof L.timing_output);
    CHECK_EQ(clarus_dur_ready(&L), 0);
    L.has_model[CLARUS_MODEL_TIMING] = false;
    clarus_dur_bind(&L);
    CHECK(L.bound_timing == NULL);
    CHECK_EQ(clarus_dur_ready(&L), CLARUS_E_DATA);
    L.has_model[CLARUS_MODEL_TIMING] = true;
    clarus_dur_bind(&L);
    CHECK_EQ(clarus_dur_ready(&L), 0);
    CHECK_EQ(clarus_arena_create(&a, 1u << 16, 1u << 22), 0);

    /* free */
    clarus_stretch *s = fresh(a);
    CHECK_EQ(clarus_feat_carry(&L, s, CLARUS_CARRY_BEFORE) >= 0, 1);
    CHECK_EQ(time_all(s, NULL, NULL), 0);
    CHECK_EQ(s->seg[0].lead, 0);
    CHECK_EQ(s->seg[0].dur, 50);
    CHECK_EQ(s->seg[1].lead, 14);
    CHECK_EQ(s->seg[1].dur, 17);
    CHECK_EQ(s->seg[2].lead, 14);
    CHECK_EQ(s->seg[2].dur, 64);
    CHECK_EQ(s->seg[3].lead, 20);
    CHECK_EQ(s->seg[3].dur, 120);
    CHECK_EQ(s->seg[4].lead, 30);
    CHECK_EQ(s->seg[4].dur, 180);
    CHECK_EQ(s->seg[4].start, 50 + 17 + 64 + 120);
    for (uint32_t i = 0; i < s->nseg; i++)
        CHECK_EQ(s->seg[i].timed, CLARUS_SEG_LEAD_SET | CLARUS_SEG_LEAD_FINAL | CLARUS_SEG_DUR_SET);
    const char *where = NULL;
    CHECK_EQ(clarus_stretch_check(&L.inv, s, CLARUS_CHK_TIMED, &where), 0);
    if (where != NULL && *where)
        printf("free run: %s\n", where);

    /* fast (P = 5): syllable 0's nucleus, 30 at speed 50, has room for 1 and pieces of 1 and 1;
       the squeeze takes both to 0 and the floors raise them to 1 again, so a is 1 + 3 and k has
       a lead of 1 */
    clarus_arena_reset(a);
    s = fresh(a);
    for (uint32_t i = 0; i < s->nvoice; i++)
        s->voice[i].work[CLARUS_VW_SPEED] = 5;
    CHECK_EQ(clarus_feat_carry(&L, s, CLARUS_CARRY_BEFORE) >= 0, 1);
    CHECK_EQ(time_all(s, NULL, NULL), 0);
    CHECK_EQ(s->seg[1].lead, 1);
    CHECK_EQ(s->seg[1].dur, 4);
    CHECK_EQ(s->seg[2].lead, 1);
    CHECK_EQ(s->seg[2].dur, 4);
    CHECK_EQ(s->seg[3].lead, 1);
    CHECK_EQ(s->seg[3].dur, 6);

    /* the k made the coda of syllable 0: a stop of an earlier syllable leaves the next vowel's
       transition voiced and inside its nucleus, so the a of syllable 1 is 100 in all and not
       20 + 100 */
    clarus_arena_reset(a);
    s = fresh(a);
    s->seg[2].syl = 0;
    s->syl[0].nseg++;
    s->syl[1].seg0++;
    s->syl[1].nseg--;
    CHECK_EQ(clarus_feat_carry(&L, s, CLARUS_CARRY_BEFORE) >= 0, 1);
    CHECK_EQ(time_all(s, NULL, NULL), 0);
    CHECK_EQ(s->seg[3].lead, 20);
    CHECK_EQ(s->seg[3].dur, 100);

    /* syllable 1 made a vowel and an `l` before the comma's pause (the glide of the toy inventory
       made a lateral liquid): unstressed, the `l` keeps its span of 50 at P = 272 where a scaled
       one would be 136, and the nucleus of 272 has room for it; stressed, it is an ordinary `l` */
    {
        clarus_pk_sound snd[FX_NSN];
        memcpy(snd, fx_sounds, sizeof snd);
        snd[FX_SN_Y].klass = CLARUS_CL_LIQUID;
        snd[FX_SN_Y].feat = CLARUS_FT_VOICED | CLARUS_FT_LATERAL;
        L.inv.sound = snd;
        for (int stressed = 0; stressed < 2; stressed++) {
            clarus_arena_reset(a);
            s = fresh(a);
            s->seg[2].sound = FX_SN_A;
            s->seg[3].sound = FX_SN_Y;
            s->syl[1].stress = (uint8_t)stressed;
            for (uint32_t i = 0; i < s->nvoice; i++)
                s->voice[i].work[CLARUS_VW_SPEED] = 272;
            CHECK_EQ(clarus_dur_l_unscaled(&L, s, 3), !stressed);
            CHECK_EQ(clarus_dur_l_unscaled(&L, s, 2), false);
            if (stressed)
                continue;
            CHECK_EQ(clarus_feat_carry(&L, s, CLARUS_CARRY_BEFORE) >= 0, 1);
            CHECK_EQ(time_all(s, NULL, NULL), 0);
            CHECK_EQ(s->seg[3].dur - s->seg[3].lead, 50);
            CHECK_EQ(s->seg[3].lead, 54);
        }
        L.inv = fx_inventory();
    }

    /* out of order */
    clarus_arena_reset(a);
    s = fresh(a);
    clarus_dur_state st;
    clarus_dur_begin(&st);
    s->words_realised = s->nword;
    CHECK_EQ(clarus_dur_syllable(&L, s, 1, &st, NULL, NULL), CLARUS_E_STATE);

    /* forced */
    clarus_arena_reset(a);
    s = fresh(a);
    CHECK_EQ(clarus_feat_carry(&L, s, CLARUS_CARRY_BEFORE) >= 0, 1);
    clarus_dur_given gv = { NULL, given, NULL };
    clarus_feat_watch w = { NULL, watch };
    memset(pre, 0x7f, sizeof pre);
    CHECK_EQ(time_all(s, &gv, &w), 0);
    for (uint32_t i = 0; i < s->nseg; i++) {
        CHECK_EQ(s->seg[i].lead, R[i].lead);
        CHECK_EQ(s->seg[i].fold, R[i].fold);
        CHECK_EQ(s->seg[i].dur, R[i].dur);
        CHECK_EQ(s->seg[i].tail, R[i].tail);
    }
    CHECK_EQ(s->seg[13].start + s->seg[13].dur + s->seg[14].dur, 1867);
    CHECK(seen_dur > 0);
    CHECK_EQ(post[2], CLARUS_FEAT_NOTYET_INT);     /* k before its nucleus: not yet */
    CHECK_EQ(pre[3], R[2].dur);                 /* the nucleus sees k's span     */
    CHECK_EQ(pre[0], 0);
    CHECK_EQ(post[0], CLARUS_FEAT_NOTYET_INT);

    /* dur-toy97: the same model with `lead.target` 1, a pitch target at 97 % of every vowel's
       transition. The a of syllable 1 after the voiceless k: its lead of 20 is 19 + 3 = 22 and its
       interior 100. At P = 5 the lead scales to 1, the target stands at 0 and the part after it is
       3; the interior is 5. With the k made the coda of syllable 0 the lead is inside the nucleus of
       100, and the interior is 100 - 20, reckoned without the raise, so the segment is 22 + 80.
       P = 300 is where the 97 % is told from a neighbouring share. */
    free(bytes);                                /* the langdata only points into it */
    snprintf(path, sizeof path, "%s/tests/packs/dur-toy97.pack", argv[1]);
    bytes = feat_slurp(path, &size);
    CHECK(bytes != NULL);
    if (bytes == NULL)
        return clarus_test_end();
    CHECK_EQ(clarus_langdata_open(&L, bytes, size, clarus_feat_schema_at, NULL), 0);
    L.inv = fx_inventory();
    /* At P = 300 the lead scales to 60, where 97 % and 96 % part (a point at 20 cannot tell them:
       both give 19): ⌊0.97·60⌋ = 58 leaves 2, raised to 3, so the lead is 61 where a target at 96 %
       (57, leaving 3) would leave it at 60; the interior is the nucleus's 300. At P = 250 the lead
       of 50 tells 97 % from 98 %: 48 + 3 = 51 against 49 + 3 = 52. */
    static const struct { int32_t P, lead, dur, plead; } sp97[] = {
        { 100, 22, 122, 30 }, { 5, 3, 8, 1 }, { 300, 61, 361, 90 }, { 250, 51, 301, 75 },
    };
    for (size_t c = 0; c < sizeof sp97 / sizeof sp97[0]; c++) {
        clarus_arena_reset(a);
        s = fresh(a);
        for (uint32_t i = 0; i < s->nvoice; i++)
            s->voice[i].work[CLARUS_VW_SPEED] = sp97[c].P;
        CHECK_EQ(clarus_feat_carry(&L, s, CLARUS_CARRY_BEFORE) >= 0, 1);
        CHECK_EQ(time_all(s, NULL, NULL), 0);
        CHECK_EQ(s->seg[3].lead, sp97[c].lead);
        CHECK_EQ(s->seg[3].dur, sp97[c].dur);
        CHECK_EQ(s->seg[4].lead, sp97[c].plead);    /* nor is a pause's lead raised */
    }
    /* the k made the coda of syllable 0: the lead is inside the nucleus, whose interior is reckoned
       without the raise: 100 - 20 at P = 100, 300 - 60 at P = 300 */
    for (int c = 0; c < 2; c++) {
        clarus_arena_reset(a);
        s = fresh(a);
        s->seg[2].syl = 0;
        s->syl[0].nseg++;
        s->syl[1].seg0++;
        s->syl[1].nseg--;
        for (uint32_t i = 0; i < s->nvoice; i++)
            s->voice[i].work[CLARUS_VW_SPEED] = c ? 300 : 100;
        CHECK_EQ(clarus_feat_carry(&L, s, CLARUS_CARRY_BEFORE) >= 0, 1);
        CHECK_EQ(time_all(s, NULL, NULL), 0);
        CHECK_EQ(s->seg[3].lead, c ? 61 : 22);
        CHECK_EQ(s->seg[3].dur, c ? 301 : 102);
    }

    /* dur-toyscale: the toy model with two factors after the nucleus total, 90 % of an unstressed
       nucleus and then 90 % of any. Syllable 1's 100 is 90 and then 81, all of it the vowel's (its
       lead lies outside); syllable 0's 30 stays 30 and is then 27, so its pieces of 20 and 20 are
       squeezed: q 67, 26, f 650 -> 13 13; then 23, f 884 -> 11 11; the vowel 3. */
    free(bytes);
    snprintf(path, sizeof path, "%s/tests/packs/dur-toyscale.pack", argv[1]);
    bytes = feat_slurp(path, &size);
    CHECK(bytes != NULL);
    if (bytes == NULL)
        return clarus_test_end();
    CHECK_EQ(clarus_langdata_open(&L, bytes, size, clarus_feat_schema_at, NULL), 0);
    clarus_dur_bind(&L);
    L.inv = fx_inventory();
    clarus_arena_reset(a);
    s = fresh(a);
    CHECK_EQ(clarus_feat_carry(&L, s, CLARUS_CARRY_BEFORE) >= 0, 1);
    CHECK_EQ(time_all(s, NULL, NULL), 0);
    CHECK_EQ(s->seg[1].lead, 11);
    CHECK_EQ(s->seg[1].dur, 14);
    CHECK_EQ(s->seg[2].lead, 11);
    CHECK_EQ(s->seg[2].dur, 61);
    CHECK_EQ(s->seg[3].lead, 20);
    CHECK_EQ(s->seg[3].dur, 101);

    /* dur-toydec: the toy model held in tenths of a millisecond with the form `speed`, d * P /
       1000 rounded, halves away from nought (a later-lineage model, dur.c scale()). The a of
       syllable 1: its lead of 20.5 is 21 at P = 100 and round(55.76) = 56 at P = 272 (where the
       whole-number rule would give 20 and 54); its nucleus of 100.3 is round(100.3) = 100 and
       round(272.816) = 273, all of it the vowel's interior. The pause: a lead of 30.5 is 31 and
       round(82.96) = 83; its silence, the break's nominal 150 ms in tenths, 150 and 408. */
    free(bytes);
    snprintf(path, sizeof path, "%s/tests/packs/dur-toydec.pack", argv[1]);
    bytes = feat_slurp(path, &size);
    CHECK(bytes != NULL);
    if (bytes == NULL)
        return clarus_test_end();
    CHECK_EQ(clarus_langdata_open(&L, bytes, size, clarus_feat_schema_at, NULL), 0);
    clarus_dur_bind(&L);
    L.inv = fx_inventory();
    CHECK_EQ(clarus_dur_ready(&L), 0);
    static const struct { int32_t P, lead, dur, plead, pdur; } dec[] = {
        { 100, 21, 121, 31, 181 }, { 272, 56, 329, 83, 491 },
    };
    for (size_t c = 0; c < sizeof dec / sizeof dec[0]; c++) {
        clarus_arena_reset(a);
        s = fresh(a);
        for (uint32_t i = 0; i < s->nvoice; i++)
            s->voice[i].work[CLARUS_VW_SPEED] = dec[c].P;
        CHECK_EQ(clarus_feat_carry(&L, s, CLARUS_CARRY_BEFORE) >= 0, 1);
        CHECK_EQ(time_all(s, NULL, NULL), 0);
        CHECK_EQ(s->seg[3].lead, dec[c].lead);
        CHECK_EQ(s->seg[3].dur, dec[c].dur);
        CHECK_EQ(s->seg[4].lead, dec[c].plead);
        CHECK_EQ(s->seg[4].dur, dec[c].pdur);
    }

    /* dur-toystop: the toy model with `lead.stop` 0, a language whose voiceless stops are not
       aspirated. The a of syllable 1 follows the voiceless k that opens its syllable, so its lead
       of 20 is now inside its nucleus of 100 (with the toy model it lay outside: 20 + 100): the
       interior is 100 - 20 = 80 at P = 100, and 272 - 54 = 218 at P = 272, where the lead is
       ⌊20·2.72⌋ = 54. The segment is the nucleus's whole length at both speeds. */
    free(bytes);
    snprintf(path, sizeof path, "%s/tests/packs/dur-toystop.pack", argv[1]);
    bytes = feat_slurp(path, &size);
    CHECK(bytes != NULL);
    if (bytes == NULL)
        return clarus_test_end();
    CHECK_EQ(clarus_langdata_open(&L, bytes, size, clarus_feat_schema_at, NULL), 0);
    L.inv = fx_inventory();
    CHECK_EQ(clarus_dur_ready(&L), 0);
    static const struct { int32_t P, lead, dur; } stop[] = { { 100, 20, 100 }, { 272, 54, 272 } };
    for (size_t c = 0; c < sizeof stop / sizeof stop[0]; c++) {
        clarus_arena_reset(a);
        s = fresh(a);
        for (uint32_t i = 0; i < s->nvoice; i++)
            s->voice[i].work[CLARUS_VW_SPEED] = stop[c].P;
        CHECK_EQ(clarus_feat_carry(&L, s, CLARUS_CARRY_BEFORE) >= 0, 1);
        CHECK_EQ(time_all(s, NULL, NULL), 0);
        CHECK_EQ(s->seg[3].lead, stop[c].lead);
        CHECK_EQ(s->seg[3].dur, stop[c].dur);
    }

    /* dur-toymem1 and dur-toymem0: every nucleus 200 ms, with `nucleus.members` 1 and 0. The a of
       syllable 4 ("tai") is followed by the glide y in its syllable, then the closing pause. Every
       lead is 20 and the y's span 50; at P = 272 a lead is ⌊20·2.72⌋ = 54, the span ⌊50·2.72⌋ = 136
       and the nucleus ⌊200·2.72⌋ = 544.
         members 1, the y inside: the a's interior is 200 - (20 + 20 + 50) = 110 at P = 100, and
         544 - (54 + 54 + 136) = 300 at P = 272.
         members 0, the y outside: the nucleus ends with the transition into the y, so the
         interior is 200 - (20 + 20) = 160, and 544 - (54 + 54) = 436.
       The y itself is 20 + 50 and 54 + 136 either way. */
    static const struct { const char *pack; int32_t P, a_dur, y_dur; } mem[] = {
        { "dur-toymem1", 100, 130, 70 }, { "dur-toymem1", 272, 354, 190 },
        { "dur-toymem0", 100, 180, 70 }, { "dur-toymem0", 272, 490, 190 },
    };
    for (size_t c = 0; c < sizeof mem / sizeof mem[0]; c++) {
        free(bytes);
        snprintf(path, sizeof path, "%s/tests/packs/%s.pack", argv[1], mem[c].pack);
        bytes = feat_slurp(path, &size);
        CHECK(bytes != NULL);
        if (bytes == NULL)
            return clarus_test_end();
        CHECK_EQ(clarus_langdata_open(&L, bytes, size, clarus_feat_schema_at, NULL), 0);
        L.inv = fx_inventory();
        CHECK_EQ(clarus_dur_ready(&L), 0);
        clarus_arena_reset(a);
        s = fresh(a);
        for (uint32_t i = 0; i < s->nvoice; i++)
            s->voice[i].work[CLARUS_VW_SPEED] = mem[c].P;
        CHECK_EQ(clarus_feat_carry(&L, s, CLARUS_CARRY_BEFORE) >= 0, 1);
        CHECK_EQ(time_all(s, NULL, NULL), 0);
        CHECK_EQ(s->seg[12].dur, mem[c].a_dur);
        CHECK_EQ(s->seg[13].dur, mem[c].y_dur);
    }
    clarus_arena_destroy(a);
    free(bytes);
    return clarus_test_end();
}
