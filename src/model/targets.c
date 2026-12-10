/*
 * model/targets.c -- stage F: synthesis parameter targets across all 27 formant/gain tracks.
 * Contract: model/targets.h.
 *
 * The pack's "model/targets" CLM contains one tree output per populated track ("AV", "F1", ...),
 * keyed by local features and returning records from a shaped pool. Each shape specifies time
 * forms over segment anchors paired with target values (docs/FORMATS.md). Empty shapes intentionally
 * omit points on that track for a given context, and unpopulated tracks produce no points.
 *
 * Points within a track preserve the shape's order (equal timestamps form an intentional step from
 * earlier to later value). Across tracks, points are emitted in track-table order (`CLARUS_T_*`),
 * which does not affect synthesis frame interpolation.
 *
 * Everything here uses integer arithmetic; time forms are evaluated by pack/clm.h (`clarus_clm_time`).
 */
#include "model/targets.h"

#include <stdio.h>
#include <string.h>

#include "model/voice.h"
#include "seam/frame.h"

static const clarus_clm *model_of(const clarus_langdata *L)
{
    if (L == NULL || !L->has_model[CLARUS_MODEL_TARGETS] || L->model[CLARUS_MODEL_TARGETS].blob == NULL)
        return NULL;
    return &L->model[CLARUS_MODEL_TARGETS];
}

int clarus_targets_ready(const clarus_langdata *L)
{
    const clarus_clm *m = model_of(L);

    if (m == NULL)
        return CLARUS_E_DATA;
    /* every output is a track's, and a track's output is a tree of records */
    for (int o = 0; o < clarus_clm_outputs(m); o++) {
        const char *name = clarus_clm_output_name(m, o);
        char base[16];
        size_t n = name != NULL ? strlen(name) : 0;
        int pos, tr;

        /* a track's voice codes: "<track>.voice" */
        if (n > 6 && n - 6 < sizeof base && strcmp(name + n - 6, ".voice") == 0) {
            memcpy(base, name, n - 6);
            base[n - 6] = 0;
            name = base;
        }
        pos = name != NULL ? clarus_frame_find(name) : -1;
        tr = pos >= 0 ? clarus_frame_track(pos) : -1;
        if (tr <= CLARUS_T_F0)
            return CLARUS_E_DATA;
    }
    return 0;
}

/* The segment's points can be computed once its own pieces are settled (the driver settles the
   whole syllable and the lead after it before it asks: model/targets.h). */
static int timed(const clarus_stretch *s, uint32_t seg)
{
    if (s == NULL || seg >= s->nseg)
        return CLARUS_E_ARG;
    return (s->seg[seg].timed & CLARUS_SEG_DUR_SET) ? 0 : CLARUS_E_STATE;
}

static void observe(const clarus_langdata *L, const clarus_stretch *s, uint32_t seg, int32_t *vec,
                    int32_t an[CLARUS_AN_N], const clarus_feat_watch *watch)
{
    int n = 0;

    clarus_feat_schema(CLARUS_FS_LOCAL, &n);
    clarus_feat_local(L, s, seg, vec);
    clarus_feat_anchors(L, s, seg, an);
    if (watch != NULL && watch->vector != NULL) {
        watch->vector(watch->ctx, s, CLARUS_FS_LOCAL, seg, vec, n);
        watch->vector(watch->ctx, s, CLARUS_FEAT_ANCHORS, seg, an, CLARUS_AN_N);
    }
}

int clarus_targets_features(const clarus_langdata *L, const clarus_stretch *s, uint32_t seg,
                         const clarus_feat_watch *watch)
{
    int32_t vec[CLARUS_FEAT_MAX], an[CLARUS_AN_N];
    int rc = timed(s, seg);

    if (rc != 0)
        return rc;
    observe(L, s, seg, vec, an, watch);
    return 0;
}

/*
 * Evaluate a time form against settled anchors. In an unseen context, a tree may reference an
 * anchor that has not yet been settled at this point in the schedule; clamp such an anchor to the
 * current causality horizon (end of the lead of the first segment after the syllable, or the
 * segment's own end if that is unset) instead of failing the entire segment.
 */
static int form_time(const clarus_clm_tform *f, const int32_t an[CLARUS_AN_N], clarus_ms *t)
{
    int32_t clamped[CLARUS_AN_N];
    int32_t horizon;
    int rc = clarus_clm_time(f, an, t);

    if (rc != CLARUS_E_STATE)
        return rc;
    horizon = an[CLARUS_AN_YNA] != CLARUS_ANCHOR_UNSET ? an[CLARUS_AN_YNA] : an[CLARUS_AN_B];
    if (horizon == CLARUS_ANCHOR_UNSET)
        return CLARUS_E_DATA;
    for (int i = 0; i < CLARUS_AN_N; i++)
        clamped[i] = an[i] == CLARUS_ANCHOR_UNSET ? horizon : an[i];
    return clarus_clm_time(f, clamped, t);
}

/* clarus_targets_default, leaving the segment's feature vector in vec. */
static int default_points(const clarus_langdata *L, const clarus_stretch *s, uint32_t seg,
                          clarus_point *out, int cap, const clarus_feat_watch *watch, int32_t *vec)
{
    int32_t an[CLARUS_AN_N];
    const clarus_clm *m = model_of(L);
    const clarus_seg *g;
    const clarus_pk_sound *snd;
    bool is_enus, short_na = false, is_vow, is_red, is_schwa, after_vless_stop = false, before_nasal = false;
    int rc = timed(s, seg), n = 0;

    if (rc != 0)
        return rc;
    if (m == NULL)
        return CLARUS_E_DATA;
    if (out == NULL || cap < 0)
        return CLARUS_E_ARG;
    observe(L, s, seg, vec, an, watch);
    g = &s->seg[seg];
    is_enus = L != NULL && L->inv.facts != NULL && L->inv.facts->id == 0x00010000u;
    snd = (L != NULL && L->inv.sound != NULL && g->kind == CLARUS_SEG_PHONE && g->sound < L->inv.nsound)
              ? &L->inv.sound[g->sound]
              : NULL;
    if (is_enus && snd != NULL && snd->klass == CLARUS_CL_STOP && !(snd->feat & CLARUS_FT_VOICED) &&
        g->syl < s->nsyl && s->syl[g->syl].seg0 == seg && seg + 1 < s->nseg &&
        an[CLARUS_AN_NA] != CLARUS_ANCHOR_UNSET) {
        const clarus_seg *nx = &s->seg[seg + 1];

        if (nx->syl == g->syl && nx->kind == CLARUS_SEG_PHONE && nx->sound < L->inv.nsound &&
            (L->inv.sound[nx->sound].klass == CLARUS_CL_VOWEL ||
             L->inv.sound[nx->sound].klass == CLARUS_CL_DIPHTHONG) &&
            (L->inv.sound[nx->sound].feat & CLARUS_FT_REDUCED) != 0 &&
            nx->stress == 0 && nx->fold == 0 && nx->lead > 3) {
            int32_t old_na = an[CLARUS_AN_NA];

            an[CLARUS_AN_NA] -= nx->lead / 2;
            if (an[CLARUS_AN_NUA] == old_na)
                an[CLARUS_AN_NUA] = an[CLARUS_AN_NA];
            short_na = true;
        }
    }
    is_vow = is_enus && snd != NULL && (snd->klass == CLARUS_CL_VOWEL || snd->klass == CLARUS_CL_DIPHTHONG);
    is_red = is_vow && (snd->feat & CLARUS_FT_REDUCED) != 0;
    is_schwa = is_red && CLARUS_FT_HEIGHT(snd->feat) == 3;
    if (is_vow && seg > 0 && L->inv.sound != NULL) {
        const clarus_seg *pv = &s->seg[seg - 1];

        if (pv->kind == CLARUS_SEG_PHONE && pv->sound < L->inv.nsound &&
            L->inv.sound[pv->sound].klass == CLARUS_CL_STOP &&
            !(L->inv.sound[pv->sound].feat & CLARUS_FT_VOICED) &&
            pv->syl == g->syl && g->syl < s->nsyl && s->syl[g->syl].seg0 == seg - 1)
            after_vless_stop = true;
    }
    if (is_red && after_vless_stop && g->stress == 0 && g->fold == 0 &&
        an[CLARUS_AN_A] != CLARUS_ANCHOR_UNSET && g->lead > 3)
        an[CLARUS_AN_A] -= g->lead / 2;
    if (is_vow && seg + 1 < s->nseg && L->inv.sound != NULL) {
        const clarus_seg *nx = &s->seg[seg + 1];

        if (nx->kind == CLARUS_SEG_PHONE && nx->sound < L->inv.nsound &&
            L->inv.sound[nx->sound].klass == CLARUS_CL_NASAL)
            before_nasal = true;
    }
    for (int tr = CLARUS_T_AV; tr <= CLARUS_T_AB; tr++) {
        const clarus_clm_tform *forms;
        const int16_t *rec;
        uint32_t entry = 0;
        int o = clarus_clm_find(m, clarus_frame_name[clarus_track_pos[tr]]), width = 0, nf;

        if (o < 0)
            continue;
        rec = clarus_clm_record(m, o, vec, &width, &entry);
        if (rec == NULL || width < 1)
            return CLARUS_E_DATA;
        nf = clarus_clm_shape(m, rec[0], &forms);
        if (nf < 0 || nf != width - 1)
            return CLARUS_E_DATA;
        if (nf == 0 && tr == CLARUS_T_F2 && is_schwa && (after_vless_stop || before_nasal) &&
            an[CLARUS_AN_A] != CLARUS_ANCHOR_UNSET && an[CLARUS_AN_B] != CLARUS_ANCHOR_UNSET) {
            for (int k = 0; k < 2; k++) {
                if (n == cap)
                    return CLARUS_E_LIMIT;
                out[n].t = k == 0 ? an[CLARUS_AN_A] : an[CLARUS_AN_B];
                out[n].v = 1280;
                out[n].track = (uint8_t)tr;
                out[n].kind = CLARUS_PT_POINT;
                out[n].seg = 0;
                out[n].rule = (uint32_t)tr << 24;
                n++;
            }
            nf = 2;
        } else {
            for (int k = 0; k < nf; k++) {
                clarus_ms t;
                int32_t v = rec[1 + k];

                rc = form_time(&forms[k], an, &t);
                if (rc != 0)
                    return rc;
                if (short_na && (tr == CLARUS_T_AV || tr == CLARUS_T_AH || tr == CLARUS_T_TL) &&
                    t > an[CLARUS_AN_NA])
                    t = an[CLARUS_AN_NA];
                if (after_vless_stop && (tr == CLARUS_T_AV || tr == CLARUS_T_AH || tr == CLARUS_T_TL) &&
                    an[CLARUS_AN_A] != CLARUS_ANCHOR_UNSET && an[CLARUS_AN_S] != CLARUS_ANCHOR_UNSET &&
                    an[CLARUS_AN_A] > an[CLARUS_AN_S] && t < an[CLARUS_AN_A]) {
                    clarus_ms moved = t + (an[CLARUS_AN_A] - an[CLARUS_AN_S]);

                    if (t > an[CLARUS_AN_S] && moved > an[CLARUS_AN_A] + 1)
                        moved = an[CLARUS_AN_A] + 1;
                    t = moved;
                }
                /* a point placed on the horizon can stand later than the one after it: the track's
                   times stay non-decreasing (model/targets.h), the later point waiting for it */
                if (k > 0 && t < out[n - 1].t)
                    t = out[n - 1].t;
                if (tr == CLARUS_T_B1 && is_red && v > 140)
                    v = 140;
                else if (tr == CLARUS_T_F1 && is_schwa && (after_vless_stop || before_nasal) && v < 540)
                    v = 540;
                else if (tr == CLARUS_T_AV && is_red && (after_vless_stop || before_nasal) && v > 0 && v < 54)
                    v = v + 4 > 54 ? 54 : v + 4;
                else if (tr == CLARUS_T_AH && is_red && after_vless_stop &&
                         an[CLARUS_AN_A] != CLARUS_ANCHOR_UNSET && t >= an[CLARUS_AN_A])
                    v = 0;
                if (n == cap)
                    return CLARUS_E_LIMIT;
                out[n].t = t;
                out[n].v = v;
                out[n].track = (uint8_t)tr;
                out[n].kind = CLARUS_PT_POINT;
                out[n].seg = 0;
                out[n].rule = ((uint32_t)tr << 24) | (entry & 0xFFFFFFu);
                n++;
            }
        }
        /* Short interior rule: when F1, F2, or F3 writes 2 targets and (E - L) < 16 ms, collapse
           both endpoints to their mean truncated toward zero. */
        if (nf == 2 && tr >= CLARUS_T_F1 && tr <= CLARUS_T_F3 && an[CLARUS_AN_A] != CLARUS_ANCHOR_UNSET &&
            an[CLARUS_AN_B] != CLARUS_ANCHOR_UNSET && an[CLARUS_AN_B] - an[CLARUS_AN_A] < CLARUS_TARGETS_SHORT_INTERIOR) {
            int32_t mean = (out[n - 2].v + out[n - 1].v) / 2;

            out[n - 2].v = out[n - 1].v = mean;
        }
    }
    return n;
}

int clarus_targets_default(const clarus_langdata *L, const clarus_stretch *s, uint32_t seg,
                        clarus_point *out, int cap, const clarus_feat_watch *watch)
{
    int32_t vec[CLARUS_FEAT_MAX];

    return default_points(L, s, seg, out, cap, watch, vec);
}

/*
 * The voice. The shared laws (clarus_voice_adjust) give every point its value under the voice; where
 * the voice asks for codes (clarus_voice_coded) and the model has a track's "<track>.voice" tree, the
 * record that tree gives the segment holds one code a point of the track (three numbers each:
 * model/voice.h), and the codes decide that track's values in place of the laws' guesses at
 * what is idle and what is the sound's own. A record whose length is not the track's count of
 * points was fitted on another context (off support): the laws' values stand.
 */
int clarus_targets_segment(const clarus_langdata *L, const clarus_stretch *s, uint32_t seg,
                        clarus_point *out, int cap, const clarus_feat_watch *watch)
{
    int32_t vec[CLARUS_FEAT_MAX], orig[CLARUS_TARGETS_MAX];
    const clarus_voice_state *v;
    const clarus_clm *m = model_of(L);
    int n = default_points(L, s, seg, out, cap, watch, vec), k;

    if (n < 0)
        return n;
    if (s->seg[seg].voice >= s->nvoice)
        return CLARUS_E_STATE;
    v = &s->voice[s->seg[seg].voice];
    if (!clarus_voice_coded(v) || n > CLARUS_TARGETS_MAX)
        return clarus_voice_adjust(L, v, out, n, cap);
    for (int i = 0; i < n; i++)
        orig[i] = out[i].v;
    if ((k = clarus_voice_adjust(L, v, out, n, cap)) != n)
        return k < 0 ? k : CLARUS_E_DATA;
    for (int tr = CLARUS_T_AV; tr <= CLARUS_T_AB; tr++) {
        char name[16];
        const int16_t *rec;
        int o, width = 0, count = 0, j = 0;

        snprintf(name, sizeof name, "%s.voice", clarus_frame_name[clarus_track_pos[tr]]);
        if ((o = clarus_clm_find(m, name)) < 0)
            continue;
        for (int i = 0; i < n; i++)
            count += out[i].track == tr;
        rec = clarus_clm_record(m, o, vec, &width, NULL);
        if (rec == NULL || width != 3 * count)
            continue;
        for (int i = 0; i < n; i++) {
            int rc;
            if (out[i].track != tr)
                continue;
            rc = clarus_voice_code(L, v, tr, rec[3 * j], rec[3 * j + 1], rec[3 * j + 2], orig[i], &out[i].v);
            if (rc != 0)
                return rc;
            j++;
        }
    }
    return n;
}
