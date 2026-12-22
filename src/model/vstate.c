/*
 * model/vstate.c -- voice parameter state, presets, and annotation unit conversions.
 * Contract: model/vstate.h. Tested against form conversion cases in tests/unit/t_vstate_forms.c.
 *
 * Layer 4. Pure functions of their arguments.
 */
#include <string.h>

#include "model/vstate.h"
#include "units/units.h"

static bool later_lineage(const clarus_langdata *L)
{
    return L->inv.facts != NULL && (L->inv.facts->flags & CLARUS_LF_LATER_LINEAGE) != 0;
}

/* Volume 0 is silence in US/UK English, German, and France French (not Canadian French). */
static bool silent_at_zero(const clarus_langdata *L)
{
    uint32_t id = L->inv.facts ? L->inv.facts->id : 0;
    uint32_t family = id >> 16, dialect = id & 0xffffu;

    return family == 1 || family == 4 || (family == 3 && dialect == 0);
}

int clarus_vstate_ready(const clarus_langdata *L)
{
    if (L == NULL)
        return CLARUS_E_ARG;
    return L->presets != NULL && L->inv.facts != NULL ? 0 : CLARUS_E_DATA;
}

/* ---- the working numbers --------------------------------------------------------------------- */

/* Later-lineage fresh instance pitch (tenths of Hz * CLARUS_VW_FRAC): a newly opened instance
   with default baseline 65 starts at 1189.15 tenths of a hertz until pitch baseline or an in-text preset is
   explicitly set (other settings leave it unchanged). Once baseline 65 is explicitly applied, it
   switches to the table entry (~1190.4891 tenths of a hertz). */
#define LATER_START_PITCH 11891500

/* Convert speed setting (in hundredths of a unit) to speed percentage P. */
static int32_t speed_percent(bool later, int32_t s_h)
{
    int32_t k;

    if (s_h < 0)
        s_h = 0;
    if (s_h > 25000)
        s_h = 25000;
    k = later ? 25 + s_h / 200 : 50 + (s_h - 5000) / 200;      /* C division truncates toward zero */
    if (k < 0)
        k = 0;
    if (k > 150)
        k = 150;
    if (later && k == 63)
        return 60;                                              /* later-lineage step table quirk */
    return clarus_units_pct_tab[k];
}

static void work_fill(const clarus_langdata *L, clarus_voice_state *s)
{
    bool later = later_lineage(L);
    int32_t vol = s->v[CLARUS_VP_VOLUME], level, mult;

    s->work[CLARUS_VW_GENDER] = s->v[CLARUS_VP_GENDER];
    s->work[CLARUS_VW_HEAD] = s->v[CLARUS_VP_HEAD];
    s->work[CLARUS_VW_RANGE] = s->v[CLARUS_VP_FLUCT];
    s->work[CLARUS_VW_BREATH] = s->v[CLARUS_VP_BREATH];
    s->work[CLARUS_VW_ROUGH] = (s->v[CLARUS_VP_ROUGH] * 2) / 5;                 /* floor(0.4 r) */
    /* Mandarin opens at baseline 69, including before the first pitch command. */
    s->work[CLARUS_VW_PITCH] = later && s->fresh && s->v[CLARUS_VP_PITCH] == 65 ? LATER_START_PITCH
                          : later ? clarus_vs_ref_pitch_later[s->v[CLARUS_VP_PITCH]]
                                  : clarus_vs_ref_pitch[s->v[CLARUS_VP_PITCH]];
    s->work[CLARUS_VW_SPEED] = speed_percent(later, s->v[CLARUS_VP_SPEED] * 100);

    /* Volume gain level and multiplier split at 80 */
    if (vol > 80) {
        level = 100;
        mult = later ? 10000 + 850 * (vol - 80) : 100 + (17 * (vol - 80)) / 2;
    } else if (vol >= 1 || !silent_at_zero(L)) {
        level = (5 * vol) / 4;
        mult = later ? 10000 : 100;
    } else {
        level = 100;
        mult = 0;
    }
    s->work[CLARUS_VW_GAIN] = level;
    s->work[CLARUS_VW_VOLUME] = mult;
    s->frac = later ? 1 : 0;
}

/* ---- a new instance, a change of language ---------------------------------------------------- */

int clarus_vstate_init(const clarus_langdata *L, int32_t rate_hz, clarus_voice_state *out)
{
    int rc = clarus_vstate_ready(L);

    if (rc != 0)
        return rc;
    if (out == NULL)
        return CLARUS_E_ARG;
    memset(out, 0, sizeof *out);
    for (int i = 0; i < 8; i++) {
        out->v[i] = L->presets->fresh.v[i];
        out->base[i] = L->presets->intext[0].v[i];
    }
    out->preset = 1;
    out->rate_hz = clarus_units_synth_rate(rate_hz);
    out->fresh = later_lineage(L) ? 1 : 0;
    work_fill(L, out);
    return 0;
}

int clarus_vstate_relang(const clarus_langdata *L, clarus_voice_state *v)
{
    int rc = clarus_vstate_ready(L), n;

    if (rc != 0)
        return rc;
    if (v == NULL)
        return CLARUS_E_ARG;
    n = v->preset >= 1 && v->preset <= 8 ? v->preset : 1;
    for (int i = 0; i < 8; i++)
        v->base[i] = L->presets->intext[n - 1].v[i];
    /* A language switch commits every active voice setting, clearing the fresh starting pitch. */
    v->fresh = 0;
    work_fill(L, v);
    return 0;
}

/* ---- the forms ------------------------------------------------------------------------------- */

static int32_t clampi(int64_t x, int32_t lo, int32_t hi)
{
    return x < lo ? lo : x > hi ? hi : (int32_t)x;
}

/* The baseline whose reference pitch, times `scale`, is nearest to x; the lower on a tie.
   x and the table are compared in the same scale. */
static int32_t nearest_baseline(int64_t x, int64_t scale)
{
    int32_t best = 0;
    int64_t bd = -1;

    for (int i = 0; i <= 100; i++) {
        int64_t d = (int64_t)clarus_vs_ref_pitch[i] * scale - x;

        if (d < 0)
            d = -d;
        if (bd < 0 || d < bd) {
            bd = d;
            best = i;
        }
    }
    return best;
}

/* Q(t): clamp tenths of a hertz to 420..4200, then return the nearest baseline. */
static int32_t Q(int64_t t)
{
    return nearest_baseline(clampi(t, 420, 4200), 1);
}

/* 16-bit two's complement. */
static int32_t wrap16(int64_t x)
{
    return (int16_t)(uint16_t)((uint64_t)x & 0xffffu);
}

/* Hertz to semitones: whole hertz in, hundredths of a semitone out. */
static int32_t hz_to_st(int64_t h)
{
    int32_t x = wrap16(100 * h), k = 0, j;

    for (int guard = 0; x > 26163 && guard < 64; guard++) {
        x /= 2;
        k++;
    }
    if (x < 13000) {                    /* folded up until it is at least 13,081 (not 13,000) */
        for (int guard = 0; x < 13081 && guard < 64; guard++) {
            x = wrap16((int64_t)x * 2);
            k--;
        }
    }
    for (j = 0; j < 120 && clarus_vs_note[j] < x; j++)
        ;
    return 4800 + 10 * j + 1200 * k;                    /* 100 s, s = 48 + j/10 */
}

/* Semitones to hertz: whole semitones in, hundredths of a hertz out. */
static int32_t st_to_hz(int64_t n)
{
    int64_t k, v;

    if (n >= 48 && n <= 60)
        return clarus_vs_note[(n - 48) * 10];
    if (n > 60) {
        k = clarus_sdiv64(n - 60, 12) + 1;
        v = clarus_vs_note[(n - 12 * k - 48) * 10];
        return k >= 16 ? 0 : wrap16(v << k);
    }
    k = clarus_sdiv64(48 - n, 12) + 1;
    v = clarus_vs_note[(n + 12 * k - 48) * 10];
    return k >= 62 ? 0 : (int32_t)(v >> k);
}

/* One application of a relative pitch form: the baseline b goes to Q of what the form makes of R. */
static int32_t pitch_step(int form, int64_t n, int32_t b)
{
    int64_t R = clarus_vs_ref_pitch[b];

    switch (form) {
    case CLARUS_F_PERCENT:
        return Q(R + clarus_sdiv64(n * R, 100));
    case CLARUS_F_HERTZ_REL:
        return Q(R + 10 * n);
    default: /* CLARUS_F_SEMITONE_REL */
        return Q(st_to_hz(hz_to_st(clarus_sdiv64(R, 10)) / 100 + n) / 10);
    }
}

enum { REL_LIMIT = 100000 };

/* Pitch baseline resolution for annotation forms. */
static int resolve_pitch(const clarus_voice_state *s, const clarus_ctl *c, int32_t *out)
{
    int64_t n = c->value;
    int64_t Rb = clarus_vs_ref_pitch[s->base[CLARUS_VP_PITCH]];

    switch (c->form) {
    case CLARUS_F_NAMED: {
        /* Named pitch multipliers relative to the preset baseline (0.624, 0.719, 1.0, 1.4, 1.6). */
        static const int32_t per_mille[5] = { 624, 719, 1000, 1400, 1600 };

        if (n < 0 || n > CLARUS_NM_XHI)
            return CLARUS_E_ARG;
        *out = n == CLARUS_NM_MED ? s->base[CLARUS_VP_PITCH] : nearest_baseline(Rb * per_mille[n], 1000);
        return 0;
    }
    case CLARUS_F_HERTZ:
        /* Clamp below 42 Hz up to 42 Hz, then pick nearest baseline to 10*N (lower on ties). */
        *out = Q(clampi(n, 42, 100000) * 10);
        return 0;
    case CLARUS_F_HERTZ_REL:
    case CLARUS_F_PERCENT:
    case CLARUS_F_SEMITONE_REL:
        /* Relative baseline forms apply the step twice starting from current baseline. */
        n = clampi(n, -REL_LIMIT, REL_LIMIT);
        *out = pitch_step(c->form, n, pitch_step(c->form, n, s->v[CLARUS_VP_PITCH]));
        return 0;
    case CLARUS_F_SEMITONE:
        *out = Q(st_to_hz(clampi(n, 0, REL_LIMIT)) / 10);
        return 0;
    default:
        return CLARUS_E_ARG;
    }
}

static int resolve_fluct(const clarus_voice_state *s, const clarus_ctl *c, int32_t *out)
{
    int64_t n = c->value, base = s->base[CLARUS_VP_FLUCT];
    int64_t R = clarus_vs_ref_pitch[s->v[CLARUS_VP_PITCH]];

    switch (c->form) {
    case CLARUS_F_NAMED: {
        static const int32_t fixed[5] = { 10, 20, 0, 60, 90 };

        if (n < 0 || n > CLARUS_NM_XHI)
            return CLARUS_E_ARG;
        *out = n == CLARUS_NM_MED ? s->base[CLARUS_VP_FLUCT] : fixed[n];
        return 0;
    }
    case CLARUS_F_PERCENT:
        *out = clampi(base + clampi(n, -100000, 100000), 0, 100);
        return 0;
    case CLARUS_F_HERTZ:
    case CLARUS_F_HERTZ_REL:
    case CLARUS_F_SEMITONE:
    case CLARUS_F_SEMITONE_REL: {
        /* Fluctuation step formula: f = tdiv(W * bp, R) where W = (tdiv(fp * R, bp) + step) & 0xffff;
           R uses current baseline, bp and fp use preset baseline and fluctuation. */
        int64_t bp = s->base[CLARUS_VP_PITCH], W, step;

        if (bp == 0)
            return CLARUS_E_DATA;
        if (c->form == CLARUS_F_HERTZ || c->form == CLARUS_F_HERTZ_REL)
            step = 10 * clampi(n, -REL_LIMIT, REL_LIMIT);
        else
            step = (n < 0 ? -1 : 1) * (st_to_hz(clampi(n < 0 ? -n : n, 0, REL_LIMIT)) / 10);
        W = clarus_sdiv64(base * R, bp) + step;
        W &= 0xffff;
        *out = clampi(clarus_sdiv64(W * bp, R), 0, 100);
        return 0;
    }
    default:
        return CLARUS_E_ARG;
    }
}

/* Words-per-minute scaling curve. */
static int64_t wpm_w(int64_t v)
{
    return clarus_sdiv64(14 * v * v + 1406 * v + 70250 + 999, 1000);
}

/* Speed from relative WPM delta: s = min(100, V(w(preset_speed) + N)), choosing the speed whose
   WPM value is closest to target (lower on ties), mapped across speed 71..250. */
static int32_t speed_from_wpm(int32_t preset_speed, int64_t n)
{
    int64_t t = wpm_w(preset_speed) + clampi(n, -REL_LIMIT, REL_LIMIT), bd = -1;
    int32_t v = 0;

    if (t < 71)
        return 71;
    if (t >= 1297)
        return 100;
    for (int32_t x = 0; x <= 250; x++) {
        int64_t d = wpm_w(x) - t;

        if (d < 0)
            d = -d;
        if (bd < 0 || d < bd) {
            bd = d;
            v = x;
        }
    }
    return v > 100 ? 100 : v;
}

/* Fills *speed (the setting) and *s_h (the setting in hundredths, from which P is formed). */
static int resolve_speed(const clarus_voice_state *s, const clarus_ctl *c, int32_t *speed, int32_t *s_h)
{
    int64_t n = c->value, s0 = s->base[CLARUS_VP_SPEED];

    switch (c->form) {
    case CLARUS_F_NAMED: {
        static const int32_t fixed[5] = { 0, 20, 0, 70, 100 };

        if (n < 0 || n > CLARUS_NM_XHI)
            return CLARUS_E_ARG;
        *speed = n == CLARUS_NM_MED ? s->base[CLARUS_VP_SPEED] : fixed[n];
        *s_h = *speed * 100;
        return 0;
    }
    case CLARUS_F_PERCENT:
        /* the preset's speed plus N per cent of it, the part cut toward zero to a whole number
           (found at every n from -60 to 60 on presets of speed 50 and 70, which is how 62.5 is
           62 and 48.5 is 49); at most 100 (+200 and +400 gave 100) */
        *speed = clampi(s0 + clarus_sdiv64(s0 * clampi(n, -100000, 100000), 100), 0, 100);
        *s_h = *speed * 100;
        return 0;
    case CLARUS_F_WPM:
    case CLARUS_F_WPM_REL:
        *speed = speed_from_wpm(s->base[CLARUS_VP_SPEED], n);
        *s_h = *speed * 100;
        return 0;
    default:
        return CLARUS_E_ARG;
    }
}

/* ---- apply ----------------------------------------------------------------------------------- */

/* The plain forms: a number in engine units or in real-world units. */
static int resolve_plain(int vparam, const clarus_ctl *c, int32_t *out)
{
    int64_t n = c->value;

    if (c->form == CLARUS_F_ABS) {
        *out = clampi(n, 0, vparam == CLARUS_VP_SPEED ? 250 : vparam == CLARUS_VP_GENDER ? 1 : 100);
        return 0;
    }
    if (c->form == CLARUS_F_REAL) {
        static const int32_t lo[CLARUS_VP_N] = { 0, 1, 40, 1, 1, 1, 70, 1 };
        static const int32_t hi[CLARUS_VP_N] = { 1, 100, 422, 100, 100, 100, 1297, 65535 };

        *out = clarus_units_to_engine(vparam, clampi(n, lo[vparam], hi[vparam]));
        return 0;
    }
    return CLARUS_E_ARG;
}

static int kind_to_vparam(int kind)
{
    switch (kind) {
    case CLARUS_C_GENDER: return CLARUS_VP_GENDER;
    case CLARUS_C_HEAD:   return CLARUS_VP_HEAD;
    case CLARUS_C_PITCH:  return CLARUS_VP_PITCH;
    case CLARUS_C_FLUCT:  return CLARUS_VP_FLUCT;
    case CLARUS_C_ROUGH:  return CLARUS_VP_ROUGH;
    case CLARUS_C_BREATH: return CLARUS_VP_BREATH;
    case CLARUS_C_SPEED:  return CLARUS_VP_SPEED;
    case CLARUS_C_VOLUME: return CLARUS_VP_VOLUME;
    default:           return -1;
    }
}

int clarus_vstate_apply(const clarus_langdata *L, clarus_voice_state *v, const clarus_ctl *c)
{
    clarus_voice_state old, nw;
    int rc = clarus_vstate_ready(L);

    if (rc != 0)
        return rc;
    if (v == NULL || c == NULL)
        return CLARUS_E_ARG;
    old = *v;
    nw = *v;
    /* Only a stated pitch, or a preset (which states all eight), ends the starting pitch. */
    if (c->kind == CLARUS_C_PITCH || c->kind == CLARUS_C_VOICE_PRESET)
        nw.fresh = 0;
    if (c->kind == CLARUS_C_VOICE_PRESET) {
        if (c->value < 1 || c->value > 8)
            return CLARUS_E_ARG;
        for (int i = 0; i < 8; i++)
            nw.v[i] = nw.base[i] = L->presets->intext[c->value - 1].v[i];
        nw.preset = c->value;
        work_fill(L, &nw);
    } else if (c->kind == CLARUS_C_RATE) {
        nw.rate_hz = clarus_units_synth_rate(c->value);
    } else {
        int vp = kind_to_vparam(c->kind);
        int32_t x = 0, s_h = -1;

        if (vp < 0)
            return CLARUS_E_ARG;
        if (c->form == CLARUS_F_ABS || c->form == CLARUS_F_REAL)
            rc = resolve_plain(vp, c, &x);
        else if (vp == CLARUS_VP_PITCH)
            rc = resolve_pitch(&old, c, &x);
        else if (vp == CLARUS_VP_FLUCT)
            rc = resolve_fluct(&old, c, &x);
        else if (vp == CLARUS_VP_SPEED)
            rc = resolve_speed(&old, c, &x, &s_h);
        else
            rc = CLARUS_E_ARG;
        if (rc != 0)
            return rc;
        nw.v[vp] = x;
        work_fill(L, &nw);
        if (vp == CLARUS_VP_SPEED) {
            if (c->form == CLARUS_F_ABS || c->form == CLARUS_F_REAL)
                s_h = x * 100;
            nw.work[CLARUS_VW_SPEED] = s_h < 0 ? old.work[CLARUS_VW_SPEED] : speed_percent(later_lineage(L), s_h);
        } else {
            nw.work[CLARUS_VW_SPEED] = old.work[CLARUS_VW_SPEED];     /* a speed kept to the hundredth */
        }
    }
    *v = nw;
    return memcmp(old.v, nw.v, sizeof old.v) != 0 || memcmp(old.work, nw.work, sizeof old.work) != 0 ||
           old.rate_hz != nw.rate_hz;
}
