/*
 * engine/drive.c -- stretch execution driver: stages C..F, request scheduling, and mark dispatch
 * (docs/DESIGN.md; engine/engine.h).
 *
 * Iterates in segment order within each word's span (pauses due before the word followed by
 * segments of syllables ending in that word; liaison-linked segments whose syllable ends in a
 * subsequent word keep their word ordering via clarus_seg.link while requests stay strictly sorted).
 *
 * Each stage runs through a single helper that dispatches either live models or forced trace
 * hooks (engine/trace.h), ensuring forced and free runs share identical stage timing/state.
 *
 * Contract: engine/engine.h, engine/trace.h.
 */
#include <string.h>

#include "engine/engine_int.h"
#include "model/feat.h"
#include "model/polish.h"
#include "model/realise.h"
#include "model/voice.h"
#include "model/vstate.h"
#include "text/pron.h"

/* ---- the watch ------------------------------------------------------------------------------- */

/* The tap's features hook as the stages' watch (model/feat.h), or NULL when nobody watches. */
static const clarus_feat_watch *watch_of(clarus_core *e)
{
    return e->watch.vector != NULL ? &e->watch : NULL;
}

/* ---- set-ups ---------------------------------------------------------------------------------- */

/* The index in s->setup of the set-up of voice v, made the first time it is asked for. */
static int setup_of_voice(clarus_core *e, clarus_stretch *s, uint32_t v, uint16_t *cache)
{
    if (cache[v] != CLARUS_NONE)
        return cache[v];
    clarus_setup su;
    /* B5F state tracks the previous setup in this stretch, or the last setup sent to the
       synthesiser on this instance, or none on a new instance. */
    const clarus_setup *prev = s->nsetup != 0 ? &s->setup[s->nsetup - 1] : e->have_last_su ? &e->last_su : NULL;
    int rc = clarus_voice_setup_from(&e->L, &s->voice[v], prev, &su);
    if (rc != 0)
        return rc;
    rc = clarus_stretch_add_setup(s, &su);
    if (rc >= 0)
        cache[v] = (uint16_t)rc;
    return rc;
}

/* The set-up of each segment [a, b) just realised (utt.h clarus_seg.setup has the rule): a pause
   keeps the set-up in force before it, and whatever is requested before the stretch's first word
   takes that word's; a linking consonant takes the next word's. With a forced set-up nothing is
   assigned here: the force is asked for each segment when its request is about to be made
   (forced_setup), which is when a stage of ours would have had to know it, and so the force can
   read what has been produced up to then. */
static int assign_setups(clarus_core *e, clarus_stretch *s, uint32_t a, uint32_t b, uint16_t *cache)
{
    for (uint32_t i = a; i < b; i++) {
        clarus_seg *g = &s->seg[i];
        int rc;
        if (e->force != NULL && e->force->setup != NULL) {
            g->setup = CLARUS_NONE;
            continue;
        }
        if (g->kind != CLARUS_SEG_PHONE) {
            g->setup = CLARUS_NONE;            /* settled below, once a word's set-up is known */
            continue;
        }
        uint32_t v = g->voice;
        if (g->link && g->word + 1u < s->nword)
            v = s->word[g->word + 1].voice;
        if (v >= s->nvoice)
            return CLARUS_E_INTERNAL;
        if ((rc = setup_of_voice(e, s, v, cache)) < 0)
            return rc;
        g->setup = (uint16_t)rc;
    }
    /* Pauses: the set-up in force before them; before the first sound, the first sound's. */
    if (e->force == NULL || e->force->setup == NULL) {
        for (uint32_t i = a; i < b; i++) {
            clarus_seg *g = &s->seg[i];
            if (g->setup != CLARUS_NONE)
                continue;
            if (i > 0 && s->seg[i - 1].setup != CLARUS_NONE) {
                g->setup = s->seg[i - 1].setup;
                continue;
            }
            uint32_t j = i + 1;
            while (j < s->nseg && s->seg[j].setup == CLARUS_NONE)
                j++;
            if (j < s->nseg) {
                g->setup = s->seg[j].setup;
            } else {                         /* a stretch of pauses alone: the voice in force */
                int rc = setup_of_voice(e, s, 0, cache);
                if (rc < 0)
                    return rc;
                g->setup = (uint16_t)rc;
            }
        }
    }
    return 0;
}

/* ---- realisation, two words ahead (stage C) ----------------------------------------------------- */

static int realise_to(clarus_core *e, clarus_stretch *s, uint32_t upto, bool *closed, uint16_t *cache)
{
    if (e->plan_forced) {           /* the free run's count, whatever the stretch holds */
        if (upto > s->words_realised)
            s->words_realised = upto;
        *closed = s->words_realised >= s->nword;
        return 0;
    }
    uint32_t a = s->nseg;
    while (s->words_realised < upto) {
        if (clarus_eng_cancelled(e))
            return CLARUS_E_CANCELLED;
        uint32_t w = s->words_realised;
        int rc;
        if (e->force != NULL && e->force->realise != NULL) {
            /* Observe feature vectors at the exact pre-realisation stage boundary. */
            if (watch_of(e) != NULL && e->have_L &&
                (rc = clarus_realise_features(&e->L, s, w, watch_of(e))) < 0)
                return rc;
            if ((rc = e->force->realise(e->force->ctx, s, w)) < 0)
                return rc;
            s->words_realised = w + 1;
        } else if ((rc = clarus_realise_word(&e->L, s, w, watch_of(e))) != 0) {
            return rc;
        }
    }
    if (!*closed && s->words_realised >= s->nword) {
        int rc;
        if (e->force != NULL && e->force->realise != NULL)
            rc = e->force->realise(e->force->ctx, s, s->nword);
        else
            rc = clarus_realise_close(&e->L, s);
        if (rc < 0)
            return rc;
        *closed = true;
    }
    return assign_setups(e, s, a, s->nseg, cache);
}

/* ---- timing (stage D) --------------------------------------------------------------------------- */

/* Is the lead of segment i, settled as the lead after a syllable, provisional? (utt.h,
   CLARUS_SEG_LEAD_FINAL: a word-initial sound with an /h/ folded into it.) */
static bool lead_waits(const clarus_seg *g)
{
    return clarus_dur_lead_waits(g);
}

/* A forced length: from the hook, or with a forced plan and no hook the plan's own. */
static int given(clarus_core *e, clarus_stretch *s, uint32_t i, int want)
{
    clarus_seg *g = &s->seg[i];
    if (e->force != NULL && e->force->timing != NULL) {
        clarus_ms lead = g->lead, fold = g->fold, dur = g->dur, tail = g->tail;
        int rc = e->force->timing(e->force->ctx, s, i, want, &lead, &fold, &dur, &tail);
        if (rc < 0)
            return rc;
        g->lead = lead;
        g->fold = fold;
        if (want == CLARUS_DUR_ALL) {
            g->dur = dur;
            g->tail = tail;
        }
    }
    if (want == CLARUS_DUR_ALL) {
        if (e->force != NULL && e->force->timing != NULL)
            g->start = e->clock;
        e->clock = g->start + g->dur;
        g->timed |= CLARUS_SEG_LEAD_SET | CLARUS_SEG_LEAD_FINAL | CLARUS_SEG_DUR_SET;
    } else {
        g->timed |= CLARUS_SEG_LEAD_SET;
        if (!lead_waits(g))
            g->timed |= CLARUS_SEG_LEAD_FINAL;
    }
    return 0;
}

static bool timing_forced(const clarus_core *e)
{
    if (e->force != NULL && e->force->timing != NULL)
        return true;
    return e->plan_forced && (e->force->free & CLARUS_FREE_TIMING) == 0;
}

/* Forced timing provider (model/dur.h, clarus_dur_given): delegates to timing hook or
   reads preloaded lengths from the forced segment plan. */
static int given_lengths(void *ctx, const clarus_stretch *s, uint32_t seg, int want,
                         clarus_ms *lead, clarus_ms *fold, clarus_ms *dur, clarus_ms *tail)
{
    clarus_core *e = ctx;
    if (e->force != NULL && e->force->timing != NULL)
        return e->force->timing(e->force->ctx, s, seg, want, lead, fold, dur, tail);
    const clarus_seg *g = &e->plan_len[seg];
    *lead = g->lead;
    *fold = g->fold;
    *dur = g->dur;
    *tail = g->tail;
    return 1;
}

/* A forced plan's boundary pause length, held back until the stage would give it. */
static int given_nominal(void *ctx, const clarus_stretch *s, uint32_t seg, int32_t *ms)
{
    clarus_core *e = ctx;
    uint32_t b = s->seg[seg].brk;
    if (e->plan_ms == NULL || b >= s->nbrk)
        return CLARUS_E_STATE;
    *ms = e->plan_ms[b];
    return 1;
}

/* Is stage D run with the forced lengths given (somebody watches its features), rather than the
   driver timing the segment itself? The two write the same pieces. */
static const clarus_dur_given *dur_given(clarus_core *e)
{
    if (!e->dur_watched)
        return NULL;
    e->given.ctx = e;
    e->given.lengths = given_lengths;
    e->given.nominal = e->plan_ms != NULL ? given_nominal : NULL;
    return &e->given;
}

static int time_syllable(clarus_core *e, clarus_stretch *s, uint32_t syl)
{
    if (e->voice_frames != NULL)
        return 0;
    if (!timing_forced(e) || dur_given(e) != NULL)
        return clarus_dur_syllable(&e->L, s, syl, &e->dst, dur_given(e), watch_of(e));
    const clarus_syl *y = &s->syl[syl];
    for (uint32_t i = y->seg0; i < (uint32_t)y->seg0 + y->nseg; i++) {
        int rc = given(e, s, i, CLARUS_DUR_ALL);
        if (rc != 0)
            return rc;
    }
    uint32_t after = (uint32_t)y->seg0 + y->nseg;
    return after < s->nseg ? given(e, s, after, CLARUS_DUR_LEAD) : 0;
}

static int time_pause(clarus_core *e, clarus_stretch *s, uint32_t i)
{
    if (e->voice_frames != NULL)
        return 0;
    if (!timing_forced(e) || dur_given(e) != NULL)
        return clarus_dur_pause(&e->L, s, i, &e->dst, dur_given(e), watch_of(e));
    int rc = given(e, s, i, CLARUS_DUR_ALL);
    if (rc == 0 && i + 1 < s->nseg)
        rc = given(e, s, i + 1, CLARUS_DUR_LEAD);
    return rc;
}

/* ---- points (stages E and F) -------------------------------------------------------------------- */

static int append_points(clarus_core *e, clarus_stretch *s, uint32_t seg, clarus_point *p, int n)
{
    for (int k = 0; k < n; k++) {
        clarus_point q = p[k];
        q.seg = (uint16_t)seg;
        if (q.kind == CLARUS_PT_POINT || q.kind == CLARUS_PT_REFUSED) {
            /* A point a track refuses does not end the unit: it is logged as refused. */
            int rc = clarus_track_append(e->tracks, q.track, q.t, q.v);
            if (rc == CLARUS_E_NOMEM)
                return rc;
            q.kind = rc == 0 ? CLARUS_PT_POINT : CLARUS_PT_REFUSED;
        }
        if (s->omit_point_log)
            continue;
        int rc = clarus_stretch_log_point(s, &q);
        if (rc < 0)
            return rc;
        if (e->tap != NULL && e->tap->point != NULL)
            e->tap->point(e->tap->ctx, s, &q);
    }
    return 0;
}

/* The F0 points of a syllable (pause false) or a pause, appended before its first request. */
static int pitch_points(clarus_core *e, clarus_stretch *s, uint32_t item, bool pause)
{
    uint32_t seg = pause ? item : s->syl[item].seg0;
    if (e->force != NULL && e->force->f0 != NULL) {
        /* Forced F0 points arrive per segment in seg_points, but when feature-watching is active
           we pull and expose points at the syllable/pause moment where stage E normally runs. */
        if (!e->pitch_watched)
            return 0;
        int n = 0;
        int rc = e->force->f0(e->force->ctx, s, seg, e->pts, CLARUS_ENG_F0_MAX, &n);
        if (rc < 0)
            return rc;
        if ((rc = clarus_pitch_observe(&e->L, s, item, pause, &e->pst, e->pts, n, watch_of(e))) < 0)
            return rc;
        e->f0_taken = seg;
        return append_points(e, s, seg, e->pts, n);
    }
    int n = pause ? clarus_pitch_pause(&e->L, s, item, &e->pst, e->pts, CLARUS_ENG_F0_MAX, watch_of(e))
                  : clarus_pitch_syllable(&e->L, s, item, &e->pst, e->pts, CLARUS_ENG_F0_MAX, watch_of(e));
    if (n < 0)
        return n;
    return append_points(e, s, seg, e->pts, n);
}

static bool is_resonant(const clarus_langdata *L, const clarus_seg *g)
{
    if (g->kind != CLARUS_SEG_PHONE || g->sound >= L->inv.nsound)
        return false;
    switch (L->inv.sound[g->sound].klass) {
    case CLARUS_CL_VOWEL: case CLARUS_CL_DIPHTHONG: case CLARUS_CL_GLIDE: case CLARUS_CL_LIQUID:
    case CLARUS_CL_NASAL: case CLARUS_CL_SYLLABIC:
        return true;
    default:
        return false;
    }
}

/* An English consonant can hold the voicing off past its own end: the th of with until the glottal
   lead of only is over, a breathy t until the vowel after it. The leaf of some vowels starts their
   voicing before that. The track would refuse the point, and the vowel would rise from silence to
   its last point, all but unvoiced; it starts where the silence ends instead.
   The other way round, a few leaves switch the voicing off in the transition from one resonant to
   the next (the i of US with before a consonant), which leaves a hole in the word. Voicing that is
   on stays on there, at the level the leaf goes on with. */
static void english_voicing(const clarus_core *e, const clarus_stretch *s, uint32_t seg, clarus_point *p, int n)
{
    const clarus_seg *g = &s->seg[seg];
    const struct clarus_pk_lang *facts = e->L.inv.facts;
    clarus_ms end;
    int32_t level;
    int k = 0;

    if (facts == NULL || facts->id >> 16 != 1 || !clarus_track_wrote(e->tracks, CLARUS_T_AV, &end, &level))
        return;
    while (k < n && p[k].track != CLARUS_T_AV)
        k++;
    if (k == n || p[k].kind != CLARUS_PT_POINT)
        return;
    if (level > 0) {
        int on = k;

        if (g->onset != CLARUS_ONSET_NONE || seg == 0 || !is_resonant(&e->L, g) || !is_resonant(&e->L, g - 1))
            return;
        while (on < n && p[on].track == CLARUS_T_AV && p[on].v == 0 && p[on].t <= g->start + g->lead)
            on++;
        if (on == n || p[on].track != CLARUS_T_AV || p[on].v == 0)
            return;
        for (; k < on; k++)
            p[k].v = p[on].v;
        return;
    }
    if (p[k].v <= 0 || p[k].t >= end)
        return;
    for (; k < n && p[k].track == CLARUS_T_AV; k++)
        if (p[k].t <= end)
            p[k].t = end + 1;
}

static int seg_points(clarus_core *e, clarus_stretch *s, uint32_t seg)
{
    int n = 0, rc;
    if (e->force != NULL && e->force->f0 != NULL && e->f0_taken != seg) {
        if ((rc = e->force->f0(e->force->ctx, s, seg, e->pts, CLARUS_TARGETS_MAX, &n)) < 0)
            return rc;
        if ((rc = append_points(e, s, seg, e->pts, n)) != 0)
            return rc;
    }
    if (seg >= s->nseg)
        return 0;
    s->seg[seg].point0 = s->nlog;
    if (e->force != NULL && e->force->targets != NULL) {
        n = 0;
        /* Observe stage F local features before reading forced targets. */
        if (e->targets_watched && (rc = clarus_targets_features(&e->L, s, seg, watch_of(e))) < 0)
            return rc;
        if ((rc = e->force->targets(e->force->ctx, s, seg, e->pts, CLARUS_TARGETS_MAX, &n)) < 0)
            return rc;
    } else if ((n = clarus_targets_segment(&e->L, s, seg, e->pts, CLARUS_TARGETS_MAX, watch_of(e))) < 0) {
        return n;
    } else {
        english_voicing(e, s, seg, e->pts, n);
    }
    rc = append_points(e, s, seg, e->pts, n);
    s->seg[seg].npoint = s->nlog - s->seg[seg].point0;
    return rc;
}

/* ---- marks -------------------------------------------------------------------------------------- */

static int place_ctl(clarus_core *e, const clarus_ctl *c)
{
    switch (c->kind) {
    case CLARUS_C_MARK_INDEX:  return clarus_eng_place(e, CLARUS_EV_INDEX, false, c->value, NULL, 0);
    case CLARUS_C_MARK_STRING: return clarus_eng_place(e, CLARUS_EV_STRING, false, 0, c->ptr, c->len);
    case CLARUS_C_MARK_AUDIO:  return clarus_eng_place(e, CLARUS_EV_AUDIO, false, 0, c->ptr, c->len);
    default:                return 0;
    }
}

/* The marks a force places before segment seg (seg == nseg: after the last request). */
static int forced_marks(clarus_core *e, const clarus_stretch *s, uint32_t seg)
{
    if (e->force == NULL || e->force->marks == NULL)
        return 0;
    int n = 0;
    int rc = e->force->marks(e->force->ctx, s, seg, e->mctl, CLARUS_ENG_MARKS_MAX, &n);
    for (int k = 0; rc >= 0 && k < n; k++)
        rc = place_ctl(e, &e->mctl[k]);
    return rc < 0 ? rc : 0;
}

/* Marks among control items [a, b) of the stretch, and the other settings among them, which take
   effect where they stand (the voice settings have been resolved already, word by word). */
static int ctl_items(clarus_core *e, const clarus_stretch *s, uint32_t a, uint32_t b)
{
    for (uint32_t k = a; k < b; k++) {
        const clarus_ctl *c = &s->ctl[k];
        int rc = clarus_ctl_is_mark(c->kind) ? place_ctl(e, c)
               : c->kind == CLARUS_C_WANT_PHONEMES ? clarus_eng_setting(e, c) : 0;
        if (rc != 0)
            return rc;
    }
    return 0;
}

/* Place the phoneme mark before segment i (with the closing pause emitting its second mark). */
static int phoneme_mark(clarus_core *e, const clarus_stretch *s, uint32_t i)
{
    if (!e->want_phonemes)
        return 0;
    const clarus_seg *g = &s->seg[i];
    uint8_t rec[CLARUS_ENG_REC];
    memset(rec, 0, sizeof rec);
    int heard;
    if (e->force != NULL && e->force->reply != NULL) {
        heard = e->force->reply(e->force->ctx, s, i, rec);
        if (heard < 0)
            return heard;
    } else {
        const clarus_inventory *inv = &e->L.inv;
        if (g->sound == CLARUS_SOUND_PAUSE)
            heard = g->final != 0;
        else if (inv->sound != NULL && g->sound < inv->nsound)
            heard = (inv->sound[g->sound].flags & CLARUS_SNF_REPLY) != 0;
        else
            heard = 1;
        if (heard) {
            if (g->sound == CLARUS_SOUND_PAUSE)
                rec[0] = 0xA4;
            else if (inv->sound != NULL && g->sound < inv->nsound)
                memcpy(rec, inv->sound[g->sound].name, 4);
            for (int b = 0; b < 4; b++)
                rec[10 + b] = (uint8_t)(e->language >> (8 * b));
            if (inv->sound != NULL && g->sound < inv->nsound)
                memcpy(rec + 14, inv->sound[g->sound].mouth, 8);
        }
    }
    int rc = clarus_eng_place(e, CLARUS_EV_PHONEME, heard == 0, 0, rec, sizeof rec);
    if (rc == 0 && g->final)
        rc = clarus_eng_place(e, CLARUS_EV_PHONEME, true, 0, rec, sizeof rec);
    return rc;
}

/* ---- the request (stage G) ---------------------------------------------------------------------- */

static int request(clarus_core *e, clarus_stretch *s, uint32_t i)
{
    clarus_seg *g = &s->seg[i];
    if (g->setup >= s->nsetup)
        return CLARUS_E_INTERNAL;
    const clarus_setup *su = &s->setup[g->setup];
    if (e->tap != NULL && e->tap->segment != NULL)
        e->tap->segment(e->tap->ctx, &e->L, s, i, false, 0, 0);
    if (i == 0)
        clarus_marks_stretch(e->marks);
    clarus_request rq = { .t0 = g->start, .t1 = g->start + g->dur, .final = g->final != 0,
                       .period_ms = e->period, .setup = su };
    e->flushed = false;
    s->segs_requested = i;
    int rc = clarus_framegen_request(e->gen, e->tracks, &rq);
    s->segs_requested = i + 1;
    e->spoke = true;
    if (rc == CLARUS_E_CANCELLED)
        return e->err != 0 ? e->err : CLARUS_E_CANCELLED;
    if (rc != 0)
        return rc;
    g->flush = e->flushed ? 1 : 0;
    e->last_su = *su;
    e->have_last_su = true;
    if (CLARUS_ENGINE_PLANT != 4)
        e->E = rq.t1;
    if (e->tap != NULL && e->tap->request != NULL)
        e->tap->request(e->tap->ctx, s, i, rq.t0, rq.t1, rq.final, e->flushed);
    return 0;
}

/* The mark rate for what is placed before segment i: its request's synthesiser rate. */
static int forced_setup(clarus_core *e, clarus_stretch *s, uint32_t i)
{
    clarus_seg *g = &s->seg[i];
    if (g->setup != CLARUS_NONE || e->force == NULL || e->force->setup == NULL)
        return 0;
    clarus_setup su;
    memset(&su, 0, sizeof su);
    int rc = e->force->setup(e->force->ctx, s, i, &su);
    if (rc < 0)
        return rc;
    if (rc == 0)
        return CLARUS_E_DATA;
    if (s->nsetup != 0 && clarus_setup_equal(&s->setup[s->nsetup - 1], &su))
        rc = (int)s->nsetup - 1;
    else if ((rc = clarus_stretch_add_setup(s, &su)) < 0)
        return rc;
    s->seg[i].setup = (uint16_t)rc;
    return 0;
}

static int mark_rate_for(clarus_core *e, clarus_stretch *s, uint32_t i)
{
    if (i >= s->nseg)
        return 0;
    int rc = forced_setup(e, s, i);
    if (rc == 0 && s->seg[i].setup < s->nsetup)
        e->mark_sr = s->setup[s->seg[i].setup].SR;
    return rc;
}

/* A pause segment: the marks before the item that made it, its time, its pitch targets, its
   points, its own mark, its request. */
static int do_pause(clarus_core *e, clarus_stretch *s, uint32_t i, uint32_t *ctl_next, uint32_t ctl_end)
{
    int rc = mark_rate_for(e, s, i);
    if (rc != 0)
        return rc;
    if (e->plan_forced || e->unit_forced) {
        if ((rc = forced_marks(e, s, i)) != 0)
            return rc;
    } else {
        const clarus_seg *g = &s->seg[i];
        if (g->brk < s->nbrk) {
            uint32_t c = s->brk[g->brk].ctl;
            if (c != CLARUS_NONE && c >= *ctl_next && c <= ctl_end) {
                if ((rc = ctl_items(e, s, *ctl_next, c)) != 0)
                    return rc;
                *ctl_next = c;
            }
        }
    }
    if ((rc = time_pause(e, s, i)) != 0 || (rc = pitch_points(e, s, i, true)) != 0 ||
        (rc = seg_points(e, s, i)) != 0 || (rc = phoneme_mark(e, s, i)) != 0)
        return rc;
    return request(e, s, i);
}

/* ---- voices and the carry ------------------------------------------------------------------------ */

static bool in_stream_voice(int kind)
{
    return kind == CLARUS_C_GENDER || kind == CLARUS_C_HEAD || kind == CLARUS_C_ROUGH || kind == CLARUS_C_BREATH;
}

/* The voice of every word, from the unit's voice settings applied in order; head-size breaks
   that repeat the head size in force voided. */
static int resolve_voices(clarus_core *e, clarus_stretch *s)
{
    if (e->plan_forced || e->unit_forced) {
        if (e->force == NULL || e->force->voice == NULL) {
            /* Spoken in the voice the engine is in: a stretch read from a file has the working
               numbers of its voices (what the stages read) and not the settings they came from,
               which the set-up is made from. */
            if (!e->use_vstate)
                return 0;
            if (s->nvoice == 0) {
                int rc = clarus_stretch_add_voice(s, &e->voice);
                if (rc < 0)
                    return rc;
                for (uint32_t w = 0; w < s->nword; w++)
                    s->word[w].voice = 0;
                for (uint32_t i = 0; i < s->nseg; i++)
                    s->seg[i].voice = 0;
            }
            for (uint32_t k = 0; k < s->nvoice; k++) {
                clarus_voice_state *v = &s->voice[k];
                memcpy(v->v, e->voice.v, sizeof v->v);
                memcpy(v->base, e->voice.base, sizeof v->base);
                v->preset = e->voice.preset;
                v->rate_hz = e->voice.rate_hz;
                v->fresh = e->voice.fresh;
            }
            return 0;
        }
        for (uint32_t w = 0; w < s->nword; w++) {
            clarus_voice_state v = e->voice;
            int rc = e->force->voice(e->force->ctx, s, w, &v);
            if (rc < 0)
                return rc;
            if (s->nvoice == 0 || memcmp(&s->voice[s->nvoice - 1], &v, sizeof v) != 0) {
                if ((rc = clarus_stretch_add_voice(s, &v)) < 0)
                    return rc;
            }
            s->word[w].voice = (uint16_t)(s->nvoice - 1);
        }
        for (uint32_t i = 0; i < s->nseg; i++)
            if (s->seg[i].word < s->nword)
                s->seg[i].voice = s->word[s->seg[i].word].voice;
        return 0;
    }
    s->nvoice = 0;
    int rc = clarus_stretch_add_voice(s, &e->voice);
    if (rc < 0)
        return rc;
    for (uint32_t w = 0; w < s->nword; w++) {
        const clarus_word *wd = &s->word[w];
        bool changed = false;
        for (uint32_t k = wd->ctl0; k < (uint32_t)wd->ctl0 + wd->nctl; k++) {
            const clarus_ctl *c = &s->ctl[k];
            if (!in_stream_voice(c->kind))
                continue;
            if ((rc = clarus_vstate_apply(&e->L, &e->voice, c)) < 0)
                return rc;
            if (rc > 0)
                changed = true;
            if (c->kind == CLARUS_C_HEAD && rc == 0)
                for (uint32_t b = 0; b < s->nbrk; b++)
                    if (s->brk[b].kind == CLARUS_BK_HEAD_SIZE && s->brk[b].ctl == k)
                        s->brk[b].voided = 1;
        }
        if (changed && (rc = clarus_stretch_add_voice(s, &e->voice)) < 0)
            return rc;
        s->word[w].voice = (uint16_t)(s->nvoice - 1);
    }
    for (uint32_t k = s->tail_ctl0; k < (uint32_t)s->tail_ctl0 + s->ntail_ctl; k++)
        if (in_stream_voice(s->ctl[k].kind) && (rc = clarus_vstate_apply(&e->L, &e->voice, &s->ctl[k])) < 0)
            return rc;
    return 0;
}

/* ---- the phoneme report ------------------------------------------------------------------------- */

static int report_stretch(clarus_core *e, clarus_stretch *s)
{
    int rc = 0;
    if (!e->plan_forced) {
        clarus_buf raw = CLARUS_BUF_INIT, out = CLARUS_BUF_INIT;
        rc = e->lang != NULL && e->lang->ops->report != NULL ? e->lang->ops->report(e->lst, s, &raw)
                                                            : clarus_report_write(&e->L, s, &raw);
        if (rc >= 0)
            rc = clarus_recode_out(&e->L, raw.p, raw.len, &out);
        if (rc >= 0 && out.len != 0) {
            clarus_core_event ev = { .kind = CLARUS_EV_REPORT, .data = out.p, .n = out.len };
            rc = clarus_eng_emit(e, &ev);
        }
        if (e->tap != NULL && e->tap->report != NULL && rc >= 0)
            e->tap->report(e->tap->ctx, raw.p, raw.len);
        clarus_buf_free(&raw);
        clarus_buf_free(&out);
        if (rc < 0)
            return rc;
        /* The marks it holds, in order: nothing is synthesised, so each is due at once. */
        for (uint32_t k = 0; rc == 0 && k < s->nctl; k++)
            rc = ctl_items(e, s, k, k + 1);
        return rc;
    }
    for (uint32_t i = 0; rc == 0 && i <= s->nseg; i++)
        rc = forced_marks(e, s, i);
    return rc;
}

/* ---- one stretch -------------------------------------------------------------------------------- */

int clarus_eng_speak(clarus_core *e, clarus_stretch *s)
{
    int rc;
    s->utt = e->commits + 1;
    s->index = e->stretch_no++;
    s->first_seg = e->seg_no;
    e->s = s;

    if ((rc = resolve_voices(e, s)) != 0)
        goto out;
    /* Who watches (engine/trace.h, clarus_tap.features), and which forced stages show it what they
       would have computed. */
    memset(&e->watch, 0, sizeof e->watch);
    if (e->tap != NULL && e->tap->features != NULL) {
        e->watch.ctx = e->tap->ctx;
        e->watch.vector = e->tap->features;
    }
    bool watched = e->watch.vector != NULL && e->have_L;
    e->dur_watched = watched && timing_forced(e);
    e->pitch_watched = watched && e->force != NULL && e->force->f0 != NULL;
    e->targets_watched = watched && e->force != NULL && e->force->targets != NULL;
    e->f0_taken = UINT32_MAX;
    /* Populate word carry states prior to stage execution when language data provides codes. */
    e->carried = false;
    bool carry = e->use_feat || (e->have_L && clarus_feat_ready() == 0);
    if (carry && e->have_L) {
        int in = e->carry;
        if (s->nword != 0 && e->carry_lang != e->language)
            in = CLARUS_CARRY_BEFORE;
        rc = clarus_feat_carry(&e->L, s, in);
        bool needed = e->use_feat || watched || !timing_forced(e);
        if (rc < 0 && needed)
            goto out;
        if (rc >= 0)
            e->carried = true;
        rc = 0;
    }
    if (e->tap != NULL && e->tap->unit != NULL)
        e->tap->unit(e->tap->ctx, &e->L, s);

    if (e->out_kind == CLARUS_OUT_PHONEMES) {
        rc = report_stretch(e, s);
        goto out;
    }

    e->period = e->force != NULL && e->force->period_ms > 0 ? e->force->period_ms
              : e->have_L && e->L.inv.facts != NULL && (e->L.inv.facts->flags & CLARUS_LF_LATER_LINEAGE) ? 1 : 5;
    clarus_tracks_reset(e->tracks);
    clarus_dur_begin(&e->dst);
    clarus_pitch_begin(&e->pst);
    e->clock = 0;
    e->nftime = 0;
    e->frame0 = e->frame_no;
    s->segs_requested = 0;
    s->nlog = 0;
    /* Any tap or forced stage can inspect the complete stretch, even
       without a point callback. Playback only needs the track state. */
    s->omit_point_log = e->tap == NULL && e->force == NULL;

    uint16_t cache[CLARUS_ENG_MARKS_MAX * 4];
    for (size_t k = 0; k < CLARUS_COUNT(cache); k++)
        cache[k] = CLARUS_NONE;
    if (s->nvoice > CLARUS_COUNT(cache)) {
        rc = CLARUS_E_LIMIT;
        goto out;
    }
    bool closed = false;
    if (e->plan_forced) {
        /* A stretch read from a file is complete; the schedule enters what it holds. Its lengths
           are kept aside, as the given ones; with the timing left free they are taken out, and the
           boundary pauses' lengths with them, which stage D then gives (model/dur.h). */
        s->words_realised = 0;
        e->plan_len = clarus_arena_alloc(e->arena, (s->nseg != 0 ? s->nseg : 1) * sizeof *e->plan_len, _Alignof(clarus_seg));
        if (e->plan_len == NULL) {
            rc = CLARUS_E_LIMIT;
            goto out;
        }
        if (s->nseg != 0)
            memcpy(e->plan_len, s->seg, s->nseg * sizeof *e->plan_len);
        bool free_timing = (e->force->free & CLARUS_FREE_TIMING) != 0;
        for (uint32_t i = 0; i < s->nseg; i++) {
            clarus_seg *g = &s->seg[i];
            g->timed = 0;
            if (free_timing)
                g->lead = g->fold = g->dur = g->tail = g->start = 0;
        }
        /* Held-back nominal boundary pause lengths for watched forced runs (supplied only when
           stage D would evaluate them: model/dur.h, clarus_dur_given.nominal). */
        e->plan_ms = NULL;
        if (e->dur_watched && !free_timing && s->nbrk != 0) {
            e->plan_ms = clarus_arena_alloc(e->arena, s->nbrk * sizeof *e->plan_ms, _Alignof(int32_t));
            if (e->plan_ms == NULL) {
                rc = CLARUS_E_LIMIT;
                goto out;
            }
            for (uint32_t b = 0; b < s->nbrk; b++)
                e->plan_ms[b] = s->brk[b].ms;
        }
        for (uint32_t b = 0; (free_timing || e->plan_ms != NULL) && b < s->nbrk; b++)
            if (s->brk[b].pause == CLARUS_PAUSE_BOUNDARY)     /* the length stage D gives (utt.h) */
                s->brk[b].ms = CLARUS_MS_MODEL;
        if ((rc = assign_setups(e, s, 0, s->nseg, cache)) != 0)
            goto out;
    } else {
        /* Free-run realisation populates segments from none (clarus_force.unit provides a stretch
           whose segments stay unpopulated unless clarus_force.realise supplies them). */
        if (e->force == NULL || e->force->realise == NULL) {
            if (s->nseg != 0)
                memset(s->seg, 0, s->nseg * sizeof *s->seg);
            for (uint32_t y = 0; y < s->nsyl; y++)
                s->syl[y].seg0 = s->syl[y].nseg = 0;
        }
        s->nseg = 0;
        s->words_realised = 0;
    }

#ifdef CLARUS_POLISH
    /* The default Polish voice needs phrase durations and the last voiced vowel
       before the first request. Forced stages keep their original clock. */
    if ((e->language & ~0xFF00u) == 0x00110000u && e->force == NULL &&
        e->cfg.pack_override == NULL && clarus_polish_voice(&e->L, s)) {
        if ((rc = realise_to(e, s, s->nword, &closed, cache)) != 0)
            goto out;
        if ((rc = clarus_polish_prepare(&e->L, s, &e->env, watch_of(e), &e->voice_frames,
                                         &e->nvoice_frames)) != 0)
            goto out;
    }
#endif

    uint32_t i = 0;                         /* the next segment to request */
    for (uint32_t k = 0; k <= s->nword; k++) {
        if (clarus_eng_cancelled(e)) {
            rc = CLARUS_E_CANCELLED;
            goto out;
        }
        uint32_t upto = k + 3 < s->nword ? k + 3 : s->nword;
        if ((rc = realise_to(e, s, upto, &closed, cache)) != 0)
            goto out;
        /* Words with no sound of their own (a sign said by the words beside it) give the words
           ahead nothing to show: while word k's last syllable ends with the last segment there is
           and words remain, realise on, a word at a time, until a sound follows it, as its timing
           needs (model/dur.c, clarus_dur_syllable). */
        while (k < s->nword && s->word[k].nsyl != 0 && s->words_realised < s->nword) {
            const clarus_syl *last = &s->syl[s->word[k].syl0 + s->word[k].nsyl - 1];

            if ((uint32_t)last->seg0 + last->nseg < s->nseg)
                break;
            if ((rc = realise_to(e, s, s->words_realised + 1, &closed, cache)) != 0)
                goto out;
        }

        /* Word k's run: its pauses, then the segments of the syllables that end in it. The run
           after the last word is everything left. */
        uint32_t end = s->nseg;
        uint32_t ctl_next = 0, ctl_end = 0;
        if (k < s->nword) {
            const clarus_word *wd = &s->word[k];
            ctl_next = wd->ctl0;
            ctl_end = (uint32_t)wd->ctl0 + wd->nctl;
            if (wd->nsyl != 0) {
                const clarus_syl *y = &s->syl[wd->syl0 + wd->nsyl - 1];
                end = (uint32_t)y->seg0 + y->nseg;
            } else {
                end = i;
                while (end < s->nseg && s->seg[end].kind != CLARUS_SEG_PHONE)
                    end++;
            }
        } else {
            ctl_next = s->tail_ctl0;
            ctl_end = (uint32_t)s->tail_ctl0 + s->ntail_ctl;
        }
        bool word_marks = false;
        for (; i < end; i++) {
            clarus_seg *g = &s->seg[i];
            if (g->kind != CLARUS_SEG_PHONE) {
                if ((rc = do_pause(e, s, i, &ctl_next, ctl_end)) != 0)
                    goto out;
                continue;
            }
            if ((rc = mark_rate_for(e, s, i)) != 0)
                goto out;
            if (e->plan_forced || e->unit_forced) {
                if ((rc = forced_marks(e, s, i)) != 0)
                    goto out;
            } else if (!word_marks && g->word == k && !g->link) {
                /* Emit control items/marks on the word's first native sound (excluding linked
                   segments carried over from a preceding word). */
                if ((rc = ctl_items(e, s, ctl_next, ctl_end)) != 0)
                    goto out;
                ctl_next = ctl_end;
                word_marks = true;
            }
            if (g->syl < s->nsyl && s->syl[g->syl].seg0 == i) {
                if ((rc = time_syllable(e, s, g->syl)) != 0 || (rc = pitch_points(e, s, g->syl, false)) != 0)
                    goto out;
            }
            if (CLARUS_ENGINE_PLANT == 3) {        /* the phoneme mark after its request */
                if ((rc = seg_points(e, s, i)) != 0 || (rc = request(e, s, i)) != 0 ||
                    (rc = phoneme_mark(e, s, i)) != 0)
                    goto out;
                continue;
            }
            if ((rc = seg_points(e, s, i)) != 0 || (rc = phoneme_mark(e, s, i)) != 0 ||
                (rc = request(e, s, i)) != 0)
                goto out;
        }
        if (k < s->nword && !word_marks && !(e->plan_forced || e->unit_forced)) {
            if ((rc = ctl_items(e, s, ctl_next, ctl_end)) != 0)    /* a word with no sound of its own */
                goto out;
        }
        if (k == s->nword && !(e->plan_forced || e->unit_forced)) {
            if ((rc = ctl_items(e, s, ctl_next, ctl_end)) != 0)    /* the marks after the last word */
                goto out;
        }
    }
    if (e->plan_forced || e->unit_forced) {
        if ((rc = mark_rate_for(e, s, s->nseg != 0 ? s->nseg - 1 : 0)) != 0)
            goto out;
        if ((rc = forced_marks(e, s, s->nseg)) != 0 || (rc = seg_points(e, s, s->nseg)) != 0)
            goto out;
    }
    if (clarus_framegen_is_open(e->gen) || (e->voice_frames && e->nftime != e->nvoice_frames)) {
        rc = CLARUS_E_INTERNAL;                /* the stretch did not finish on its clock */
        goto out;
    }

    /* The frames of each segment, by time, now that the stretch has finished. */
    if (e->tap != NULL && e->tap->segment != NULL) {
        size_t f = 0;
        for (uint32_t j = 0; j < s->nseg; j++) {
            const clarus_seg *g = &s->seg[j];
            while (f < e->nftime && e->ftime[f] < g->start)
                f++;
            size_t f1 = f;
            while (f1 < e->nftime && e->ftime[f1] < g->start + g->dur)
                f1++;
            e->tap->segment(e->tap->ctx, &e->L, s, j, true, e->frame0 + (uint32_t)f, (uint32_t)(f1 - f));
        }
    }
    if (s->nword != 0 && e->carried) {
        e->carry = s->carry_out;
        e->carry_lang = e->language;
    }
out:
    e->voice_frames = NULL;
    e->seg_no += s->nseg;
    e->s = NULL;
    if (rc != 0 && rc != CLARUS_E_CANCELLED && rc != CLARUS_E_NOMEM) {
        /* Unit abandoned due to stage/language error: close and drop open synthesiser state, then
           continue with subsequent units. */
        if (clarus_framegen_is_open(e->gen)) {
            clarus_framegen_abandon(e->gen);
            (void)clarus_synth_close(e->synth);
            if (e->tap != NULL && e->tap->synth != NULL)
                e->tap->synth(e->tap->ctx, CLARUS_OP_CLOSE, NULL, NULL, 0, 0);
        }
        e->err = 0;
    }
    return rc;
}
