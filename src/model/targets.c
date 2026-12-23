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
#include "model/delivery.h"
#ifdef CLARUS_STYLE
#include "model/style.h"
#endif

#include <stdio.h>
#include <string.h>

#include "base/scratch.h"
#include "model/voice.h"
#include "seam/frame.h"

static const clarus_clm *model_of(const clarus_langdata *L)
{
    if (L == NULL || !L->has_model[CLARUS_MODEL_TARGETS] || L->model[CLARUS_MODEL_TARGETS].blob == NULL)
        return NULL;
    return &L->model[CLARUS_MODEL_TARGETS];
}

/* Bundled models put the ordinary outputs in track order followed
   by a subset of voice outputs, also in track order. Prove the layout
   once on open. Arbitrary output orders remain valid. */
_Static_assert(CLARUS_TRACK_N <= 32, "one voice bit per driven track");

static const char *track_name(int tr)
{
    return clarus_frame_name[clarus_track_pos[tr]];
}

static void voice_name(char name[16], int tr)
{
    snprintf(name, 16, "%s.voice", track_name(tr));
}

void clarus_targets_bind(clarus_langdata *L)
{
    const clarus_clm *m = model_of(L);
    uint32_t mask = 0;
    int o = 0;

    L->ordered_targets = NULL;
    L->voice_tracks = 0;
    if (!m || clarus_clm_outputs(m) < CLARUS_TRACK_N - 1)
        return;
    for (int tr = CLARUS_T_AV; tr <= CLARUS_T_AB; tr++)
        if (strcmp(clarus_clm_output_name(m, o++), track_name(tr)))
            return;
    int n = clarus_clm_outputs(m);
    for (int tr = CLARUS_T_AV; tr <= CLARUS_T_AB && o < n; tr++) {
        char name[16];
        voice_name(name, tr);
        if (!strcmp(clarus_clm_output_name(m, o), name)) {
            mask |= 1u << tr;
            o++;
        }
    }
    if (o == n) {
        L->ordered_targets = m->blob;
        L->voice_tracks = mask;
    }
}

static int track_output(const clarus_langdata *L, const clarus_clm *m, int tr)
{
    return L->ordered_targets == m->blob ? tr - CLARUS_T_AV : clarus_clm_find(m, track_name(tr));
}

int clarus_targets_ready(const clarus_langdata *L)
{
    const clarus_clm *m = model_of(L);

    if (m == NULL)
        return CLARUS_E_DATA;
    if (L->ordered_targets == m->blob)
        return 0;
    /* Every output is a track's or a track's voice adjustment. */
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

static bool enus_sound_is(const clarus_langdata *L, const clarus_seg *g, uint8_t symbol)
{
    if (!symbol || g->kind != CLARUS_SEG_PHONE || !L->inv.sound || g->sound >= L->inv.nsound)
        return false;
    const clarus_pk_sound *sound = &L->inv.sound[g->sound];
    return sound->name[0] == symbol && sound->name[1] == 0;
}

/* Return the time to remove from both the stop's next anchor and
   the following sound's attack. Never lengthen an already short lead. */
static int32_t release_advance(const clarus_langdata *L, const clarus_stretch *s, uint32_t stop)
{
    const clarus_delivery *d = &clarus_us_delivery;
    const clarus_seg *g = &s->seg[stop];
    if (!d->release || stop + 1 >= s->nseg || g->kind != CLARUS_SEG_PHONE || g->sound >= L->inv.nsound)
        return 0;
    const clarus_seg *next = g + 1;
    if (next->syl != g->syl || next->lead <= d->release || !enus_sound_is(L, next, d->follower))
        return 0;
    const clarus_pk_sound *snd = &L->inv.sound[g->sound];
    return snd->klass == CLARUS_CL_STOP && !(snd->feat & CLARUS_FT_VOICED) ? next->lead - d->release : 0;
}

static bool delivery_anchors(const clarus_langdata *L, const clarus_stretch *s, uint32_t seg,
                             int32_t *an, bool short_na)
{
    if (!short_na && an[CLARUS_AN_NA] != CLARUS_ANCHOR_UNSET) {
        int32_t advance = release_advance(L, s, seg);
        if (advance) {
            if (an[CLARUS_AN_NUA] == an[CLARUS_AN_NA])
                an[CLARUS_AN_NUA] -= advance;
            an[CLARUS_AN_NA] -= advance;
            short_na = true;
        }
    }
    if (seg && an[CLARUS_AN_A] != CLARUS_ANCHOR_UNSET)
        an[CLARUS_AN_A] -= release_advance(L, s, seg - 1);
    return short_na;
}

/* The formant tracks can have a shorter approach than the voicing tracks. */
static bool formant_anchors(const clarus_langdata *L, const clarus_stretch *s, uint32_t seg,
                            const int32_t *an, int32_t *an_f)
{
    const clarus_delivery *d = &clarus_us_delivery;
    if (!seg || !d->lead || !enus_sound_is(L, &s->seg[seg], d->to) ||
        !enus_sound_is(L, &s->seg[seg - 1], d->from) ||
        an[CLARUS_AN_S] == CLARUS_ANCHOR_UNSET || an[CLARUS_AN_A] == CLARUS_ANCHOR_UNSET ||
        an[CLARUS_AN_S] > INT32_MAX - d->lead || an[CLARUS_AN_A] <= an[CLARUS_AN_S] + d->lead)
        return false;
    memcpy(an_f, an, CLARUS_AN_N * sizeof *an_f);
    an_f[CLARUS_AN_A] = an[CLARUS_AN_S] + d->lead;
    return true;
}

/* Apply US English reduced-vowel lead halving and return segment context flags. */
static void enus_vowel_ctx(const clarus_langdata *L, const clarus_stretch *s, uint32_t seg,
                           int32_t *an, bool *is_vow_out, bool *is_red_out, bool *is_schwa_out,
                           bool *after_vless_stop_out, bool *before_nasal_out)
{
    const clarus_seg *g = &s->seg[seg];
    const clarus_pk_sound *snd = (L != NULL && L->inv.sound != NULL && g->kind == CLARUS_SEG_PHONE &&
                                  g->sound < L->inv.nsound)
                                     ? &L->inv.sound[g->sound]
                                     : NULL;
    bool is_vow = snd != NULL && (snd->klass == CLARUS_CL_VOWEL || snd->klass == CLARUS_CL_DIPHTHONG);
    bool is_red = is_vow && (L->acoustic_donor || !clarus_us_delivery.light) && (snd->feat & CLARUS_FT_REDUCED) != 0;
    bool is_schwa = is_red && CLARUS_FT_HEIGHT(snd->feat) == 3;
    bool after_vless_stop = false;
    bool after_vless_fric = false;
    bool before_nasal = false;

    if (is_vow && seg > 0 && L->inv.sound != NULL) {
        const clarus_seg *pv = &s->seg[seg - 1];

        if (pv->kind == CLARUS_SEG_PHONE && pv->sound < L->inv.nsound &&
            pv->syl == g->syl && g->syl < s->nsyl && s->syl[g->syl].seg0 == seg - 1) {
            const clarus_pk_sound *ps = &L->inv.sound[pv->sound];

            if (!(ps->feat & CLARUS_FT_VOICED)) {
                if (ps->klass == CLARUS_CL_STOP)
                    after_vless_stop = true;
                else if (ps->klass == CLARUS_CL_FRICATIVE)
                    after_vless_fric = true;
            }
        }
    }
    if (is_red && (after_vless_stop || after_vless_fric) && g->stress == 0 && g->fold == 0 &&
        an[CLARUS_AN_A] != CLARUS_ANCHOR_UNSET && g->lead > 3)
        an[CLARUS_AN_A] -= g->lead / 2;
    if (is_vow && seg + 1 < s->nseg && L->inv.sound != NULL) {
        const clarus_seg *nx = &s->seg[seg + 1];

        if (nx->kind == CLARUS_SEG_PHONE && nx->sound < L->inv.nsound &&
            L->inv.sound[nx->sound].klass == CLARUS_CL_NASAL)
            before_nasal = true;
    }
    *is_vow_out = is_vow;
    *is_red_out = is_red;
    *is_schwa_out = is_schwa;
    *after_vless_stop_out = after_vless_stop;
    *before_nasal_out = before_nasal;
}

static bool enus_short_na(const clarus_langdata *L, const clarus_stretch *s, uint32_t seg,
                          int32_t *an)
{
    const clarus_seg *g = &s->seg[seg];
    const clarus_pk_sound *snd = (L != NULL && L->inv.sound != NULL && g->kind == CLARUS_SEG_PHONE &&
                                  g->sound < L->inv.nsound)
                                     ? &L->inv.sound[g->sound]
                                     : NULL;

    if (snd != NULL && (L->acoustic_donor || !clarus_us_delivery.light) && snd->klass == CLARUS_CL_STOP &&
        !(snd->feat & CLARUS_FT_VOICED) &&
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
            return true;
        }
    }
    return false;
}

static bool is_stop_devoiced_w(const clarus_langdata *L, const clarus_stretch *s, uint32_t seg)
{
    const clarus_seg *g = &s->seg[seg];
    const clarus_pk_sound *snd, *ps;

    if (seg == 0 || L == NULL || L->inv.sound == NULL || g->kind != CLARUS_SEG_PHONE ||
        g->sound >= L->inv.nsound)
        return false;
    snd = &L->inv.sound[g->sound];
    if (snd->klass != CLARUS_CL_GLIDE || !(snd->feat & CLARUS_FT_ROUNDED))
        return false;
    const clarus_seg *pv = &s->seg[seg - 1];
    if (pv->syl != g->syl || pv->kind != CLARUS_SEG_PHONE || pv->sound >= L->inv.nsound)
        return false;
    ps = &L->inv.sound[pv->sound];
    return ps->klass == CLARUS_CL_STOP && !(ps->feat & CLARUS_FT_VOICED);
}

static clarus_ms shift_after_vless_stop(clarus_ms t, const int32_t *an)
{
    if (an[CLARUS_AN_A] != CLARUS_ANCHOR_UNSET && an[CLARUS_AN_S] != CLARUS_ANCHOR_UNSET &&
        an[CLARUS_AN_A] > an[CLARUS_AN_S] && t < an[CLARUS_AN_A]) {
        clarus_ms moved = t + (an[CLARUS_AN_A] - an[CLARUS_AN_S]);

        if (t > an[CLARUS_AN_S] && moved > an[CLARUS_AN_A] + 1)
            moved = an[CLARUS_AN_A] + 1;
        return moved;
    }
    return t;
}

static bool ah_has_asp_lead(const clarus_langdata *L, const clarus_clm *m, const int32_t *vec, const int32_t *an)
{
    int o = track_output(L, m, CLARUS_T_AH);
    clarus_clm_tform forms[CLARUS_CLM_SHAPE_MAX];
    const int16_t *rec;
    int width = 0, nf;

    if (o < 0 || an[CLARUS_AN_A] == CLARUS_ANCHOR_UNSET)
        return false;
    rec = clarus_clm_record(m, o, vec, &width, NULL);
    if (rec == NULL || width < 1)
        return false;
    nf = clarus_clm_shape(m, rec[0], forms);
    for (int k = 0; k < nf && k + 1 < width; k++) {
        clarus_ms t;

        if (form_time(&forms[k], an, &t) == 0 && t <= an[CLARUS_AN_A] && rec[1 + k] > 34)
            return true;
    }
    return false;
}

static bool h_after_pause(const clarus_stretch *s, uint32_t seg)
{
    return seg > 0 && s->seg[seg - 1].kind == CLARUS_SEG_PAUSE && s->seg[seg].onset == CLARUS_ONSET_H;
}

/* The features and anchors enus_track_cap reads of a following segment: room its callers take
   from the scratch stack (base/scratch.h), with their own temporaries. */
struct cap_tmp {
    int32_t vec_j[CLARUS_FEAT_MAX];
    int32_t an_j[CLARUS_AN_N];
};

/* Earliest timestamp on track `tr` that a following US English segment will emit, so `seg`
   never writes past its successor and avoids CLARUS_PT_REFUSED drops. */
static clarus_ms enus_track_cap(const clarus_langdata *L, const clarus_clm *m,
                                const clarus_stretch *s, uint32_t seg, int tr,
                                const int32_t *cur_an, struct cap_tmp *ct)
{
    int o = track_output(L, m, tr);

    if (o < 0)
        return INT32_MAX;
    for (uint32_t j = seg + 1; j < s->nseg; j++) {
        int32_t *vec_j = ct->vec_j, *an_j = ct->an_j;
        clarus_clm_tform forms_j[CLARUS_CLM_SHAPE_MAX];
        const int16_t *rec_j;
        int width_j = 0, nf_j;
        bool j_vow, j_red, j_schwa, j_avstop, j_bnas;
        clarus_ms t_first;

        if (j == seg + 1 && (tr == CLARUS_T_AV || tr == CLARUS_T_AH) && h_after_pause(s, j) &&
            cur_an[CLARUS_AN_B] != CLARUS_ANCHOR_UNSET)
            return cur_an[CLARUS_AN_B];
        if (timed(s, j) != 0) {
            const clarus_seg *gj = &s->seg[j];
            const clarus_pk_sound *sj =
                (L->inv.sound != NULL && gj->kind == CLARUS_SEG_PHONE && gj->sound < L->inv.nsound)
                    ? &L->inv.sound[gj->sound]
                    : NULL;
            const clarus_seg *gcur = &s->seg[seg];
            const clarus_pk_sound *scur =
                (L->inv.sound != NULL && gcur->kind == CLARUS_SEG_PHONE &&
                 gcur->sound < L->inv.nsound)
                    ? &L->inv.sound[gcur->sound]
                    : NULL;
            clarus_ms j_s = CLARUS_ANCHOR_UNSET;
            clarus_ms j_a = CLARUS_ANCHOR_UNSET;

            if (j == seg + 1 && cur_an[CLARUS_AN_B] != CLARUS_ANCHOR_UNSET)
                j_s = cur_an[CLARUS_AN_B];
            else if (j > 0 && (s->seg[j - 1].timed & CLARUS_SEG_DUR_SET))
                j_s = s->seg[j - 1].start + s->seg[j - 1].dur;
            if (j == seg + 1 && cur_an[CLARUS_AN_NA] != CLARUS_ANCHOR_UNSET)
                j_a = cur_an[CLARUS_AN_NA];
            else if (j_s != CLARUS_ANCHOR_UNSET && (gj->timed & CLARUS_SEG_LEAD_SET))
                j_a = j_s + gj->lead;
            if (sj != NULL && (sj->klass == CLARUS_CL_GLIDE || sj->klass == CLARUS_CL_LIQUID)) {
                bool vless_stop_to_glide = j == seg + 1 && scur != NULL &&
                                           scur->klass == CLARUS_CL_STOP &&
                                           !(scur->feat & CLARUS_FT_VOICED) &&
                                           sj->klass == CLARUS_CL_GLIDE;
                if (!vless_stop_to_glide && j_s != CLARUS_ANCHOR_UNSET)
                    return j_s;
            }
            if (j_a != CLARUS_ANCHOR_UNSET)
                return j_a;
            return j_s != CLARUS_ANCHOR_UNSET ? j_s : INT32_MAX;
        }
        observe(L, s, j, vec_j, an_j, NULL);
        enus_vowel_ctx(L, s, j, an_j, &j_vow, &j_red, &j_schwa, &j_avstop, &j_bnas);
        rec_j = clarus_clm_record(m, o, vec_j, &width_j, NULL);
        if (rec_j == NULL || width_j < 1)
            return INT32_MAX;
        nf_j = clarus_clm_shape(m, rec_j[0], forms_j);
        if (nf_j <= 0) {
            if (nf_j < 0)
                return INT32_MAX;
            continue;
        }
        if (tr == CLARUS_T_AV && j_vow && an_j[CLARUS_AN_S] != CLARUS_ANCHOR_UNSET &&
            an_j[CLARUS_AN_A] != CLARUS_ANCHOR_UNSET && an_j[CLARUS_AN_A] > an_j[CLARUS_AN_S] &&
            ah_has_asp_lead(L, m, vec_j, an_j))
            return an_j[CLARUS_AN_S];
        if ((tr == CLARUS_T_AV || tr == CLARUS_T_AH) && is_stop_devoiced_w(L, s, j) &&
            an_j[CLARUS_AN_A] != CLARUS_ANCHOR_UNSET && an_j[CLARUS_AN_B] != CLARUS_ANCHOR_UNSET &&
            an_j[CLARUS_AN_B] > an_j[CLARUS_AN_A]) {
            bool trig = false;

            for (int k = 0; k < nf_j && k + 1 < width_j; k++) {
                if ((tr == CLARUS_T_AV && rec_j[1 + k] == 0) ||
                    (tr == CLARUS_T_AH && rec_j[1 + k] > 34))
                    trig = true;
            }
            if (trig)
                return an_j[CLARUS_AN_A] + 1 <= an_j[CLARUS_AN_B]
                           ? an_j[CLARUS_AN_A] + 1
                           : an_j[CLARUS_AN_A];
        }
        if (form_time(&forms_j[0], an_j, &t_first) != 0)
            return INT32_MAX;
        if (j_avstop)
            t_first = shift_after_vless_stop(t_first, an_j);
        if (tr == CLARUS_T_AH && s->seg[j].onset == CLARUS_ONSET_H &&
            an_j[CLARUS_AN_S] != CLARUS_ANCHOR_UNSET &&
            an_j[CLARUS_AN_A] != CLARUS_ANCHOR_UNSET &&
            an_j[CLARUS_AN_A] > an_j[CLARUS_AN_S] &&
            t_first <= an_j[CLARUS_AN_A] && rec_j[1] <= 34)
            return an_j[CLARUS_AN_A] + 1;
        if (an_j[CLARUS_AN_S] != CLARUS_ANCHOR_UNSET && t_first < an_j[CLARUS_AN_S])
            t_first = an_j[CLARUS_AN_S];
        return t_first;
    }
    return INT32_MAX;
}

/* Insert two points with value v before out[at], at the start and the end of the lead. */
static int hold_lead(clarus_point *out, int n, int cap, int at, const int32_t *an, int32_t v)
{
    if (n + 2 > cap)
        return CLARUS_E_LIMIT;
    memmove(&out[at + 2], &out[at], (size_t)(n - at) * sizeof *out);
    out[at] = out[at + 2];
    out[at].t = an[CLARUS_AN_S];
    out[at].v = v;
    out[at + 1] = out[at];
    out[at + 1].t = an[CLARUS_AN_A];
    return n + 2;
}

/* Where the first stop or fricative after seg ends its transition and sets its own voicing, within
   the sounds already timed, or INT32_MAX. */
static clarus_ms engb_voicing_end(const clarus_langdata *L, const clarus_stretch *s, uint32_t seg)
{
    clarus_ms start = s->seg[seg].start + s->seg[seg].dur;

    for (uint32_t j = seg + 1; j < s->nseg; j++) {
        const clarus_seg *g = &s->seg[j];

        if (g->kind != CLARUS_SEG_PHONE || L->inv.sound == NULL || g->sound >= L->inv.nsound ||
            !(g->timed & CLARUS_SEG_LEAD_SET))
            break;
        uint32_t k = L->inv.sound[g->sound].klass;
        if (k == CLARUS_CL_STOP || k == CLARUS_CL_FRICATIVE)
            return start + g->lead;
        if (!(g->timed & CLARUS_SEG_DUR_SET))
            break;
        start = g->start + g->dur;
    }
    return INT32_MAX;
}

/* Some British English leaves end the voicing of a vowel before an l up to 200 ms late (salt, belt,
   self). The t could then not stop it, its own points being refused for coming earlier, and the l
   droned on through it. The voicing ends where the stop or fricative sets its own. */
static void engb_end_voicing(const clarus_langdata *L, const clarus_stretch *s, uint32_t seg,
                             clarus_point *out, int n)
{
    clarus_ms end = engb_voicing_end(L, s, seg);

    for (int i = 0; i < n; i++)
        if (out[i].track == CLARUS_T_AV && out[i].v > 0 && out[i].t > end)
            out[i].t = end;
}

/* British English /h/ is the lead of the vowel after it. Some leaves voice that lead from its start
   (how, house, hide, hair), and some leave it to the pause or the sound before, so that the h is not
   heard. Breath without voicing fills the whole lead, and the vowel's own points wait for its end.
   Returns the new number of points. */
static int engb_h_lead(clarus_point *out, int n, int cap, const int32_t *an)
{
    static const uint8_t tracks[2] = { CLARUS_T_AH, CLARUS_T_AV };
    enum { IDLE = 34, BREATH = 42 };

    for (int k = 0; k < 2; k++) {
        clarus_ms t_vowel = an[CLARUS_AN_A] + 1;
        bool held = false;
        int p0 = -1, p1 = -1;

        if (an[CLARUS_AN_B] != CLARUS_ANCHOR_UNSET && an[CLARUS_AN_B] < t_vowel)
            t_vowel = an[CLARUS_AN_A];
        for (int i = 0; i < n; i++)
            if (out[i].track == tracks[k]) {
                if (p0 < 0) p0 = i;
                p1 = i + 1;
            }
        if (p0 < 0)
            continue;
        /* held: the leaf has breath in the lead, or no voicing up to its end */
        for (int i = p0; i < p1; i++)
            if (k == 0 ? out[i].t <= an[CLARUS_AN_A] && out[i].v > IDLE
                       : out[i].t >= an[CLARUS_AN_A] && out[i].v == 0 && out[p0].v == 0)
                held = true;
        if (held)
            continue;
        for (int i = p0; i < p1; i++) {
            if (out[i].t < t_vowel)
                out[i].t = t_vowel;
            if (i > p0 && out[i].t < out[i - 1].t)
                out[i].t = out[i - 1].t;
        }
        n = hold_lead(out, n, cap, p0, an, k == 0 ? BREATH : 0);
        if (n < 0)
            return n;
    }
    return n;
}

/* clarus_targets_default, leaving the segment's feature vector in vec; ct is room for
   enus_track_cap. */
static int default_points(const clarus_langdata *L, const clarus_stretch *s, uint32_t seg,
                          clarus_point *out, int cap, const clarus_feat_watch *watch, int32_t *vec,
                          struct cap_tmp *ct)
{
    int32_t an[CLARUS_AN_N];
    const clarus_clm *m = model_of(L);
    const clarus_seg *g;
    bool is_enus, short_na = false, is_vow = false, is_red = false, is_schwa = false;
    bool after_vless_stop = false, before_nasal = false, stop_devoiced_w = false;
    const clarus_delivery *delivery = &clarus_us_delivery;
    bool shaped = false, fast_formants = false;
    int32_t an_f[CLARUS_AN_N];
    clarus_ms av_cap = INT32_MAX, ah_cap = INT32_MAX;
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
    if (is_enus) {
        short_na = enus_short_na(L, s, seg, an);
        if (!L->acoustic_donor)
            short_na = delivery_anchors(L, s, seg, an, short_na);
        enus_vowel_ctx(L, s, seg, an, &is_vow, &is_red, &is_schwa,
                       &after_vless_stop, &before_nasal);
        stop_devoiced_w = is_stop_devoiced_w(L, s, seg);
        if (!L->acoustic_donor) {
            shaped = enus_sound_is(L, g, delivery->sound);
            fast_formants = formant_anchors(L, s, seg, an, an_f);
        }
    }
    for (int tr = CLARUS_T_AV; tr <= CLARUS_T_AB; tr++) {
        clarus_clm_tform forms[CLARUS_CLM_SHAPE_MAX];
        const int16_t *rec;
        uint32_t entry = 0;
        int o = track_output(L, m, tr), width = 0, nf;
        clarus_ms cap_t = INT32_MAX;
        bool is_env_tr = (tr == CLARUS_T_AV || tr == CLARUS_T_AH || tr == CLARUS_T_TL);

        if (o < 0)
            continue;
        rec = clarus_clm_record(m, o, vec, &width, s->omit_point_log ? NULL : &entry);
        if (rec == NULL || width < 1)
            return CLARUS_E_DATA;
        nf = clarus_clm_shape(m, rec[0], forms);
        if (nf < 0 || nf != width - 1)
            return CLARUS_E_DATA;
        if (is_enus && is_env_tr) {
            cap_t = enus_track_cap(L, m, s, seg, tr, an, ct);
            if (an[CLARUS_AN_S] != CLARUS_ANCHOR_UNSET && cap_t < an[CLARUS_AN_S])
                cap_t = an[CLARUS_AN_S];
            if (tr == CLARUS_T_AV)
                av_cap = cap_t;
            else if (tr == CLARUS_T_AH)
                ah_cap = cap_t;
        }
        if (nf == 0 && tr == CLARUS_T_F2 && is_red &&
            an[CLARUS_AN_A] != CLARUS_ANCHOR_UNSET && an[CLARUS_AN_B] != CLARUS_ANCHOR_UNSET) {
            int32_t f2v = is_schwa ? 1280 : 1550;

            for (int k = 0; k < 2; k++) {
                if (n == cap)
                    return CLARUS_E_LIMIT;
                out[n].t = k == 0 ? an[CLARUS_AN_A] : an[CLARUS_AN_B];
                out[n].v = f2v;
                out[n].track = (uint8_t)tr;
                out[n].kind = CLARUS_PT_POINT;
                out[n].seg = 0;
                out[n].rule = (uint32_t)tr << 24;
                n++;
            }
            nf = 2;
        } else if (stop_devoiced_w && (tr == CLARUS_T_AV || tr == CLARUS_T_AH) && nf > 0 &&
                   an[CLARUS_AN_A] != CLARUS_ANCHOR_UNSET && an[CLARUS_AN_B] != CLARUS_ANCHOR_UNSET &&
                   an[CLARUS_AN_B] > an[CLARUS_AN_A] &&
                   ((tr == CLARUS_T_AV && rec[1] == 0) || (tr == CLARUS_T_AH && rec[1] > 34))) {
            clarus_ms t0 = an[CLARUS_AN_A] + 1 <= an[CLARUS_AN_B] ? an[CLARUS_AN_A] + 1 : an[CLARUS_AN_A];
            clarus_ms t1 = an[CLARUS_AN_B];

            if (t0 > cap_t)
                t0 = cap_t;
            if (t1 > cap_t)
                t1 = cap_t;
            if (t1 < t0)
                t1 = t0;
            for (int k = 0; k < 2; k++) {
                if (n == cap)
                    return CLARUS_E_LIMIT;
                out[n].t = k == 0 ? t0 : t1;
                out[n].v = tr == CLARUS_T_AV ? (k == 0 ? 50 : 48) : 34;
                out[n].track = (uint8_t)tr;
                out[n].kind = CLARUS_PT_POINT;
                out[n].seg = 0;
                out[n].rule = ((uint32_t)tr << 24) | (entry & 0xFFFFFFu);
                n++;
            }
            nf = 2;
        } else {
            for (int k = 0; k < nf; k++) {
                clarus_ms t;
                int32_t v = rec[1 + k];

                rc = form_time(&forms[k],
                               fast_formants && tr >= CLARUS_T_F1 && tr <= CLARUS_T_B5 ? an_f : an, &t);
                if (rc != 0)
                    return rc;
                if (short_na && is_env_tr && t > an[CLARUS_AN_NA])
                    t = an[CLARUS_AN_NA];
                if (after_vless_stop && is_env_tr)
                    t = shift_after_vless_stop(t, an);
                if (is_enus && (tr == CLARUS_T_OQ || tr == CLARUS_T_DI || is_env_tr) &&
                    an[CLARUS_AN_S] != CLARUS_ANCHOR_UNSET && t < an[CLARUS_AN_S])
                    t = an[CLARUS_AN_S];
                if (is_enus && is_env_tr && t > cap_t)
                    t = cap_t;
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
                else if (shaped && tr == CLARUS_T_F1)
                    v += delivery->f1_add;
                else if (shaped && tr == CLARUS_T_B2)
                    v += delivery->b2_add;
                else if (shaped && tr == CLARUS_T_B3)
                    v = delivery->b3;
                else if (shaped && tr == CLARUS_T_AV && v > delivery->av_sub)
                    v -= delivery->av_sub;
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
    if (is_enus && is_vow && an[CLARUS_AN_S] != CLARUS_ANCHOR_UNSET &&
        an[CLARUS_AN_A] != CLARUS_ANCHOR_UNSET && an[CLARUS_AN_A] > an[CLARUS_AN_S]) {
        int av0 = -1, av1 = -1, ah0 = -1, ah1 = -1;
        bool has_ah_asp = false, av_has_zero_a = false;

        for (int i = 0; i < n; i++) {
            if (out[i].track == CLARUS_T_AV) {
                if (av0 < 0) av0 = i;
                av1 = i + 1;
            } else if (out[i].track == CLARUS_T_AH) {
                if (ah0 < 0) ah0 = i;
                ah1 = i + 1;
            }
        }
        for (int i = ah0; i >= 0 && i < ah1; i++) {
            if (out[i].t <= an[CLARUS_AN_A] && out[i].v > 34) {
                has_ah_asp = true;
                /* The vowel's lead is the entire /h/. Its quietest targets sit only
                   2 dB above idle, making e.g. "hat" sound like "at". Lift just this
                   breath noise, keeping the vowel and aspirated stops unchanged. */
                if (g->onset == CLARUS_ONSET_H && out[i].v < 52)
                    out[i].v = out[i].v + 9 > 52 ? 52 : out[i].v + 9;
            }
        }
        if (g->onset == CLARUS_ONSET_H && !has_ah_asp && ah0 >= 0 &&
            out[ah0].t <= an[CLARUS_AN_A] && out[ah0].v <= 34) {
            clarus_ms t_sh = an[CLARUS_AN_A] + 1 <= ah_cap ? an[CLARUS_AN_A] + 1 : ah_cap;
            for (int i = ah0; i < ah1; i++) {
                if (out[i].t < t_sh && out[i].v <= 34)
                    out[i].t = t_sh;
                if (i > ah0 && out[i].t < out[i - 1].t)
                    out[i].t = out[i - 1].t;
            }
        }
        /* Some vowels inherit aspiration from the preceding segment. After a
           pause that segment supplies silence, as in the second "help, help".
           Supply the missing lead here and let the usual AV rule delay voicing. */
        if (h_after_pause(s, seg) && !has_ah_asp && ah0 >= 0 && out[ah0].t > an[CLARUS_AN_A]) {
            if (n + 2 > cap)
                return CLARUS_E_LIMIT;
            memmove(&out[ah0 + 2], &out[ah0], (size_t)(n - ah0) * sizeof *out);
            out[ah0].t = an[CLARUS_AN_S];
            out[ah0].v = 50;
            out[ah0 + 1] = out[ah0];
            out[ah0 + 1].t = an[CLARUS_AN_A];
            n += 2;
            has_ah_asp = true;
        }
        for (int i = av0; i >= 0 && i < av1; i++) {
            if (out[i].v == 0 && out[i].t >= an[CLARUS_AN_A])
                av_has_zero_a = true;
        }
        /* Preserve voicing across plain vowel links such as "the old" in a
           tag. Drop the silent lead so AV interpolates from the last vowel. */
        if (!has_ah_asp && g->onset == CLARUS_ONSET_NONE && seg > 0 &&
            av0 >= 0 && av1 - av0 >= 3 && out[av0].v == 0 && out[av0 + 1].v == 0 &&
            out[av0].t == an[CLARUS_AN_S] && out[av0 + 1].t == an[CLARUS_AN_A] &&
            out[av0 + 2].v > 0 && g->phrase < s->nphrase && clarus_us_tag(L, s->phrase[g->phrase].nuclear)) {
            const clarus_seg *prev = g - 1;
            if (prev->kind == CLARUS_SEG_PHONE && prev->word != g->word && prev->sound < L->inv.nsound &&
                (L->inv.sound[prev->sound].klass == CLARUS_CL_VOWEL ||
                 L->inv.sound[prev->sound].klass == CLARUS_CL_DIPHTHONG)) {
                memmove(out + av0, out + av0 + 2, (size_t)(n - av0 - 2) * sizeof *out);
                n -= 2;
            }
        } else if (has_ah_asp && !av_has_zero_a && av0 >= 0) {
            clarus_ms t_voice = an[CLARUS_AN_A] + 1 <= av_cap ? an[CLARUS_AN_A] + 1 : av_cap;

            if (out[av0].v > 0) {
                if (n + 2 > cap)
                    return CLARUS_E_LIMIT;
                for (int i = n - 1; i >= av0; i--)
                    out[i + 2] = out[i];
                out[av0] = out[av0 + 2];
                out[av0].t = an[CLARUS_AN_S];
                out[av0].v = 0;
                out[av0 + 1] = out[av0];
                out[av0 + 1].t = an[CLARUS_AN_A] <= av_cap ? an[CLARUS_AN_A] : av_cap;
                out[av0 + 1].v = 0;
                n += 2;
                av0 += 2;
                av1 += 2;
            }
            for (int i = av0; i < av1; i++) {
                if (out[i].t < t_voice && out[i].v > 0)
                    out[i].t = t_voice;
                if (i > av0 && out[i].t < out[i - 1].t)
                    out[i].t = out[i - 1].t;
            }
        }
    }
    if (L != NULL && L->inv.facts != NULL && L->inv.facts->id == 0x00010001u) {
        if (g->kind == CLARUS_SEG_PHONE)
            engb_end_voicing(L, s, seg, out, n);
        if (g->onset == CLARUS_ONSET_H && an[CLARUS_AN_S] != CLARUS_ANCHOR_UNSET &&
            an[CLARUS_AN_A] != CLARUS_ANCHOR_UNSET && an[CLARUS_AN_A] > an[CLARUS_AN_S])
            return engb_h_lead(out, n, cap, an);
    }
    return n;
}

/* clarus_targets_default's feature vector and room, on the scratch stack (base/scratch.h). */
struct default_tmp {
    int32_t        vec[CLARUS_FEAT_MAX];
    struct cap_tmp ct;
};

int clarus_targets_default(const clarus_langdata *L, const clarus_stretch *s, uint32_t seg,
                        clarus_point *out, int cap, const clarus_feat_watch *watch)
{
    size_t mark = clarus_scratch_mark();
    struct default_tmp *t = CLARUS_SCRATCH_NEW(struct default_tmp, 1);
    int rc = t != NULL ? default_points(L, s, seg, out, cap, watch, t->vec, &t->ct) : CLARUS_E_NOMEM;

    clarus_scratch_release(mark);
    return rc;
}

/*
 * The voice. The shared laws (clarus_voice_adjust) give every point its value under the voice; where
 * the voice asks for codes (clarus_voice_coded) and the model has a track's "<track>.voice" tree, the
 * record that tree gives the segment holds one code a point of the track (three numbers each:
 * model/voice.h), and the codes decide that track's values in place of the laws' guesses at
 * what is idle and what is the sound's own. A record whose length is not the track's count of
 * points was fitted on another context (off support): the laws' values stand.
 */
/* clarus_targets_segment's large temporaries, on the scratch stack (base/scratch.h). */
struct segment_tmp {
    int32_t        vec[CLARUS_FEAT_MAX];
    int32_t        orig[CLARUS_TARGETS_MAX];
    struct cap_tmp ct;
};

static int segment_with(const clarus_langdata *L, const clarus_stretch *s, uint32_t seg,
                        clarus_point *out, int cap, const clarus_feat_watch *watch, struct segment_tmp *t)
{
    int32_t *vec = t->vec, *orig = t->orig;
    const clarus_voice_state *v;
    const clarus_clm *m = model_of(L);
    int n = default_points(L, s, seg, out, cap, watch, vec, &t->ct), k;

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
    /* Points are emitted by track. Insertions stay within the same
       track, and shared voice adjustments only change values. Walk
       the runs once, even when the model uses arbitrary output order. */
    int next = 0, voice = CLARUS_TRACK_N - 1;
    for (int tr = CLARUS_T_AV; tr <= CLARUS_T_AB; tr++) {
        int begin = next, o, width = 0;
        while (next < n && out[next].track == tr)
            next++;
        if (L->ordered_targets == m->blob) {
            if (!(L->voice_tracks & (1u << tr)))
                continue;
            o = voice++;
        } else {
            char name[16];
            voice_name(name, tr);
            if ((o = clarus_clm_find(m, name)) < 0)
                continue;
        }
        if (begin == next)
            continue;
        const int16_t *rec = clarus_clm_record(m, o, vec, &width, NULL);
        if (!rec || width != 3 * (next - begin))
            continue;
        for (int i = begin; i < next; i++, rec += 3) {
            int rc = clarus_voice_code(L, v, tr, rec[0], rec[1], rec[2], orig[i], &out[i].v);
            if (rc != 0)
                return rc;
        }
    }
    return n;
}

int clarus_targets_segment(const clarus_langdata *L, const clarus_stretch *s, uint32_t seg,
                        clarus_point *out, int cap, const clarus_feat_watch *watch)
{
    size_t mark = clarus_scratch_mark();
    struct segment_tmp *t = CLARUS_SCRATCH_NEW(struct segment_tmp, 1);
    int rc = t != NULL ? segment_with(L, s, seg, out, cap, watch, t) : CLARUS_E_NOMEM;
#ifdef CLARUS_STYLE
    /* Shape the actual vowel targets after preset and head-size changes. */
    if (rc > 0) {
        const clarus_seg *g = &s->seg[seg];
        if (g->kind == CLARUS_SEG_PHONE && g->syl < s->nsyl &&
            L->inv.sound != NULL && g->sound < L->inv.nsound) {
            unsigned cls = L->inv.sound[g->sound].klass;
            if (cls == CLARUS_CL_VOWEL || cls == CLARUS_CL_DIPHTHONG)
                for (int i = 0; i < rc; i++)
                    if (out[i].kind == CLARUS_PT_POINT && out[i].track >= CLARUS_T_F1 && out[i].track <= CLARUS_T_F3)
                        out[i].v = clarus_style_eval(clarus_style_program, CLARUS_STYLE_F1 + out[i].track - CLARUS_T_F1,
                                                     s->syl[g->syl].stress, out[i].v);
        }
    }
#endif

    clarus_scratch_release(mark);
    return rc;
}
