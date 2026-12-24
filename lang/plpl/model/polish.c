/* Polish voice 1. Predict both languages on the same realised segments.
   Only frames are borrowed. Words, marks, pauses and synthesis stay on the
   Polish engine's clock. */
/* <stdatomic.h> before polish_int.h's K: in the kernel it is linux/atomic.h, whose arm64 half
   (asm/atomic_ll_sc.h) defines a K of its own and then undefines it. */
#include <stdatomic.h>

#include "polish_int.h"

#include "model/dur.h"
#include "model/pitch.h"
#include "model/voice.h"
#include "model/targets.h"
#include "seam/framegen.h"

extern const unsigned char clarus_pack_enus_acoustic[];
extern const size_t clarus_pack_enus_acoustic_size;

bool clarus_polish_voice(const clarus_langdata *pl, const clarus_stretch *s)
{
    if (!s->nword || !pl->presets)
        return false;
    /* The spectral and pitch targets were fitted for the first preset.
       Speed and volume remain adjustable. A setup change inside a stretch
       would restart the 5 ms grid, so leave those on the ordinary path. */
    const clarus_voice_state *first = &s->voice[s->word[0].voice];
    for (uint32_t i = 0; i < s->nword; i++) {
        const clarus_voice_state *v = &s->voice[s->word[i].voice];
        if (v->preset != 1 || v->v[CLARUS_VP_VOLUME] != first->v[CLARUS_VP_VOLUME] ||
            v->rate_hz != first->rate_hz)
            return false;
        for (int j = CLARUS_VP_GENDER; j < CLARUS_VP_SPEED; j++)
            if (v->v[j] != pl->presets->reported[0].v[j])
                return false;
    }
    return true;
}

/* As in engine/engine.c, cache only the immutable embedded pack. */
static atomic_int english_state;
static clarus_langdata english_data;

void clarus_polish_release(void)
{
    atomic_store_explicit(&english_state, 0, memory_order_release);
}

static int english(clarus_langdata *us)
{
    if (atomic_load_explicit(&english_state, memory_order_acquire) == 2) {
        *us = english_data;
        return 0;
    }
    int rc = clarus_langdata_open(us, clarus_pack_enus_acoustic, clarus_pack_enus_acoustic_size,
                                  clarus_feat_schema_at, NULL);
    if (rc == 0) {
        us->acoustic_donor = true;
        clarus_dur_bind(us);
        clarus_targets_bind(us);
        clarus_voice_bind(us);
    }
    int expected = 0;
    if (rc == 0 && atomic_compare_exchange_strong_explicit(&english_state, &expected, 1, memory_order_acq_rel,
                                                           memory_order_acquire)) {
        english_data = *us;
        atomic_store_explicit(&english_state, 2, memory_order_release);
    }
    return rc;
}

static char substitute(char c, bool timing)
{
    switch (c) {
    case 'L': return 'S';
    case 'R': return 'Z';
    case 'A': return 'f';
    case 'N': return 'n';
    case 'e': return 'I';
    case 'a': return timing ? 'A' : 'a';
    case 'r': return timing ? 'r' : 'F';
    case 'o': return 'E';
    case 'x': return 'c';
    default: return c;
    }
}

static int map_segments(const clarus_langdata *pl, const clarus_langdata *us,
                        const clarus_stretch *s, clarus_stretch *proxy, bool timing)
{
    proxy->nseg = s->nseg;
    proxy->seg = clarus_arena_alloc(s->arena, sizeof(clarus_seg) * s->nseg, _Alignof(clarus_seg));
    if (proxy->seg == NULL)
        return CLARUS_E_LIMIT;
    for (uint32_t i = 0; i < s->nseg; i++) {
        clarus_seg *g = &proxy->seg[i];
        *g = s->seg[i];
        if (g->kind != CLARUS_SEG_PHONE)
            continue;
        char c = substitute(symbol(pl, g), timing);
        int id = clarus_langdata_sound(us, (const uint8_t *)&c, 1);
        if (id < 0)
            return CLARUS_E_DATA;
        g->sound = (uint16_t)id;
        g->of = CLARUS_NONE;
    }
    return 0;
}

static int english_plan(const clarus_langdata *pl, const clarus_langdata *us,
                        clarus_stretch *s, clarus_stretch *proxy)
{
    *proxy = *s;
    proxy->word = clarus_arena_alloc(s->arena, s->nword * sizeof(clarus_word), _Alignof(clarus_word));
    proxy->phrase = clarus_arena_alloc(s->arena, s->nphrase * sizeof(clarus_phrase), _Alignof(clarus_phrase));
    proxy->brk = clarus_arena_alloc(s->arena, s->nbrk * sizeof(clarus_break), _Alignof(clarus_break));
    if (!proxy->word || !proxy->phrase || !proxy->brk)
        return CLARUS_E_LIMIT;
    memcpy(proxy->brk, s->brk, s->nbrk * sizeof(clarus_break));
    for (uint32_t i = 0; i < s->nphrase; i++) {
        clarus_phrase *p = &proxy->phrase[i];
        *p = s->phrase[i];
        p->nuclear = p->tone = p->type == 3 || p->type == 4;
    }
    for (uint32_t i = 0; i < s->nword; i++) {
        static const int accent[] = { 0, 3, 5, 6, 7 };
        clarus_word *w = &proxy->word[i];
        *w = s->word[i];
        if (w->accent >= 0 && w->accent <= 4)
            w->accent = (int16_t)accent[w->accent];
        w->type = proxy->phrase[w->phrase].nuclear && w->accent == 5;
    }
    int rc = clarus_feat_carry(us, proxy, s->carry_in);
    return rc < 0 ? rc : map_segments(pl, us, s, proxy, true);
}

/* Stage F gives at most eight points per track per segment. Where both
   languages have a voiced target at the same time, allow up to 3 dB of
   the US accent. Never move a voicing onset or a silent closure. */
typedef struct levels {
    int count;
    struct { clarus_ms t; int32_t value; } point[8];
} levels;

static void match_levels(levels *row, clarus_point *p, int n, bool collect_us)
{
    if (collect_us)
        row->count = 0;
    for (int i = 0; i < n; i++) {
        if (p[i].track != CLARUS_T_AV || p[i].v <= 0)
            continue;
        if (collect_us && row->count < 8) {
            row->point[row->count].t = p[i].t;
            row->point[row->count++].value = p[i].v;
        } else {
            for (int j = row->count - 1; j >= 0; j--) {
                if (p[i].t == row->point[j].t) {
                {
                    int32_t d = row->point[j].value - p[i].v;
                    p[i].v += d < -3 ? -3 : d > 3 ? 3 : d;
                }
                    break;
                }
            }
        }
    }
}

typedef struct capture {
    clarus_voice_frame *out;
    int count, capacity;
    int error;
    fx *pitch;
    levels *anchors;
    bool donor;
} capture;

static int collect(void *ctx, const clarus_fg_event *ev)
{
    capture *c = ctx;
    if (ev->what != CLARUS_FG_FRAME)
        return 0;
    if (c->count >= c->capacity || ev->t != c->count * 5) {
        c->error = CLARUS_E_INTERNAL;
        return 1;
    }
    int i = c->count++;
    if (c->out)
        memcpy(c->out[i], ev->frame, sizeof(clarus_voice_frame));
    else if (c->pitch[i] && ev->frame[CLARUS_P_F0])
        c->pitch[i] = mix(c->pitch[i], I(ev->frame[CLARUS_P_F0]), K(85, 100));
    return 0;
}

static int append(clarus_tracks *tracks, const clarus_point *p, int n)
{
    if (n < 0)
        return n;
    for (int i = 0; i < n; i++) {
        int rc = clarus_track_append(tracks, p[i].track, p[i].t, p[i].v);
        if (rc != 0 && rc != CLARUS_E_STATE)
            return rc;
    }
    return 0;
}

/* Reveal the same timing horizon as the ordinary syllable driver, including
   the lead into the following syllable. No PCM or mark events are generated. */
static int render(const clarus_langdata *lang, clarus_stretch *s, const clarus_lang_env *env, capture *dest)
{
    clarus_pitch_state pitch;
    clarus_pitch_begin(&pitch);
    /* The points of one segment: kilobytes, so from the stretch's arena and not the stack (a
       kernel frame stays under 1024 bytes, CLAUDE.md). */
    clarus_point *points = clarus_arena_alloc(s->arena, CLARUS_TARGETS_MAX * sizeof *points, _Alignof(clarus_point));
    if (points == NULL)
        return CLARUS_E_LIMIT;
    clarus_tracks *tracks = NULL;
    clarus_framegen *gen = NULL;
    int rc = clarus_tracks_create(&tracks);
    if (rc != 0)
        return rc;
    rc = clarus_framegen_create(&gen, collect, dest);
    for (uint32_t i = 0; i < s->nseg; i++)
        s->seg[i].timed = 0;
    for (uint32_t i = 0; rc == 0 && i < s->nseg; i++) {
        if (env->cancelled(env->ctx)) {
            rc = CLARUS_E_CANCELLED;
            break;
        }
        clarus_seg *g = &s->seg[i];
        bool pause = g->kind != CLARUS_SEG_PHONE;
        if (pause || s->syl[g->syl].seg0 == i) {
            uint32_t end = i + (pause ? 1 : s->syl[g->syl].nseg);
            for (uint32_t j = i; j < end; j++)
                s->seg[j].timed = CLARUS_SEG_LEAD_SET | CLARUS_SEG_LEAD_FINAL | CLARUS_SEG_DUR_SET;
            if (end < s->nseg)
                s->seg[end].timed = CLARUS_SEG_LEAD_SET | CLARUS_SEG_LEAD_FINAL;
            int n = pause ? clarus_pitch_pause(lang, s, i, &pitch, points, CLARUS_PITCH_MAX, NULL)
                          : clarus_pitch_syllable(lang, s, g->syl, &pitch, points, CLARUS_PITCH_MAX, NULL);
            if ((rc = append(tracks, points, n)) != 0)
                break;
        }
        int n = clarus_targets_segment(lang, s, i, points, CLARUS_TARGETS_MAX, NULL);
        if (dest->anchors)
            match_levels(&dest->anchors[i], points, n, dest->donor);
        if ((rc = append(tracks, points, n)) != 0)
            break;
        clarus_request rq = { .t0 = g->start, .t1 = g->start + g->dur, .final = g->final,
                              .period_ms = 5, .setup = &s->setup[g->setup] };
        rc = clarus_framegen_request(gen, tracks, &rq);
    }
    clarus_framegen_destroy(gen);
    clarus_tracks_destroy(tracks);
    if (dest->error)
        return dest->error;
    return !rc && dest->count != dest->capacity ? CLARUS_E_INTERNAL : rc;
}

/* Only deaccent minor function words. Primary accents and explicit emphasis
   always win. Match whole words in the Polish reader's sound alphabet. */
static bool light(const pl_sound *p, uint32_t n)
{
    static const char forms[][7] = {
        "gc", "mu", "mi", "mNE", "SE", "tE", "tEn", "ta", "tc", "tem", "ya", "cn",
        "muy", "yEst", "yEstEm", "i", "a", "RE", "alE", "yESli", "kyEde", "skcrc", "telkc"
    };
    if (n >= sizeof forms[0])
        return false;
    for (size_t i = 0; i < CLARUS_COUNT(forms); i++) {
        uint32_t j = 0;
        while (j < n && forms[i][j] == p[j].symbol)
            j++;
        if (j == n && !forms[i][j])
            return true;
    }
    return false;
}

static bool weak_words(pl_voice *v, clarus_stretch *proxy)
{
    bool found = false;
    for (uint32_t i = 0; i < proxy->nseg;) {
        uint32_t w = proxy->seg[i].word, end = i + 1;
        while (end < proxy->nseg && proxy->seg[end].word == w)
            end++;
        if (w != CLARUS_NONE && proxy->word[w].accent == 3 && light(&v->sound[i], end - i)) {
            proxy->word[w].accent = -1;
            for (uint32_t j = i; j < end; j++)
                v->sound[j].weak = true;
            found = true;
        }
        i = end;
    }
    return found;
}

int clarus_polish_prepare(const clarus_langdata *pl, clarus_stretch *s, const clarus_lang_env *env,
                          const clarus_feat_watch *watch, clarus_voice_frame **frames, size_t *count)
{
    clarus_langdata us;
    clarus_stretch proxy;
    int rc = english(&us);
    if (rc || (rc = english_plan(pl, &us, s, &proxy)) != 0 ||
        (rc = clarus_pl_timing(pl, &us, s, &proxy, env, watch)) != 0 ||
        (rc = map_segments(pl, &us, s, &proxy, false)) != 0)
        return rc;
    proxy.brk = s->brk;
    pl_voice v = { .s = s, .env = env };
    v.sound = clarus_arena_alloc(s->arena, s->nseg * sizeof(pl_sound), _Alignof(pl_sound));
    if (!v.sound)
        return CLARUS_E_LIMIT;
    for (uint32_t i = 0; i < s->nseg; i++) {
        const clarus_seg *g = &s->seg[i];
        int end = (g->start + g->dur + 4) / 5;
        v.sound[i] = (pl_sound){ v.count, end, symbol(pl, g), false };
        v.count = end;
    }
    size_t n = (size_t)v.count;
    if (n > SIZE_MAX / sizeof(clarus_voice_frame))
        return CLARUS_E_LIMIT;
    v.frames = clarus_arena_alloc(s->arena, n * sizeof(clarus_voice_frame), _Alignof(clarus_voice_frame));
    clarus_voice_frame *local = clarus_arena_alloc(s->arena, n * sizeof *local, _Alignof(clarus_voice_frame));
    v.pitch = clarus_arena_alloc(s->arena, n * sizeof(fx), _Alignof(fx));
    v.level = clarus_arena_alloc(s->arena, n * sizeof(fx), _Alignof(fx));
    levels *anchors = clarus_arena_alloc(s->arena, s->nseg * sizeof(levels), _Alignof(levels));
    if (!v.frames || !local || !v.pitch || !v.level || !anchors)
        return CLARUS_E_LIMIT;
    capture donor = { .out = v.frames, .capacity = v.count, .anchors = anchors, .donor = true };
    capture native = { .out = local, .capacity = v.count, .anchors = anchors };
    if ((rc = render(&us, &proxy, env, &donor)) != 0 || (rc = render(pl, s, env, &native)) != 0)
        return rc;
    for (int t = 0; t < v.count; t++) {
        v.pitch[t] = I(v.frames[t][CLARUS_P_F0]);
        v.level[t] = I(v.frames[t][CLARUS_P_AV]);
    }
    if (weak_words(&v, &proxy) &&
        (rc = render(&us, &proxy, env, &(capture){ .capacity = v.count, .pitch = v.pitch })) != 0)
        return rc;

    clarus_pl_articulate(&v, local);
    if ((rc = clarus_pl_prosody(&v)) != 0)
        return rc;
    clarus_pl_glides(&v, local);
    for (int t = 0; t < v.count; t++) {
        v.frames[t][CLARUS_P_F0] = nearest(v.pitch[t]);
        v.frames[t][CLARUS_P_AV] = nearest(v.level[t]);
    }
    *frames = v.frames;
    *count = n;
    return 0;
}
