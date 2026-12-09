/*
 * resample/wide.c -- companion 22,050 Hz wideband synthesiser (contract in resample/wide.h).
 *
 * Mirrors synth/synth.c at 22,050 Hz with synchronized 11,025 Hz frame/period/flutter timing,
 * eight cascade and parallel formants (doubled B6..B8, F6..F8 up to 10 kHz), 4th-order 8 kHz
 * low-pass filtered noise, +6 dB cascade boost, single-rounding resonators, 22,050 Hz tilt
 * design, and four extra output fractional bits (1/16 output counts).
 *
 * Layer 1 (base, seam, synth public headers only; no mutable globals, no libm dependency).
 */
#include <stdlib.h>
#include <string.h>

#include "resample/wide.h"

#define WIDE_PI 3.14159265358979323846

enum {
    WIDE_SR         = 22050,
    WIDE_BASE_SR    = 11025,
    WIDE_DECAY_MIN  = 10,
    WIDE_DECAY_MAX  = 8000,
    WIDE_DECAY_N    = WIDE_DECAY_MAX - WIDE_DECAY_MIN + 1,
    WIDE_COS_MIN    = 10,
    WIDE_COS_MAX    = 10000,
    WIDE_COS_N      = WIDE_COS_MAX - WIDE_COS_MIN + 1,
    WIDE_TILT_MAX   = 35,
    WIDE_LEVEL_MAX  = 100000,
    WIDE_FL_LAST    = 821217,
    WIDE_TAG_CLOSED = 0,
    WIDE_TAG_OPEN   = 1
};

/* ---- pure double math & table synthesis (no libm) --------------------------------------------- */

static double wdfloor(double x)
{
    int64_t i = (int64_t)x;
    double d = (double)i;
    return d > x ? d - 1.0 : d;
}

static int32_t wdnearest(double x) { return (int32_t)wdfloor(x + 0.5); }

static double wdsin(double x)
{
    double y = x - 2.0 * WIDE_PI * wdfloor(x / (2.0 * WIDE_PI) + 0.5);
    if (y > 0.5 * WIDE_PI)
        y = WIDE_PI - y;
    else if (y < -0.5 * WIDE_PI)
        y = -WIDE_PI - y;
    double y2 = y * y, term = y, sum = y;
    for (int k = 1; k <= 12; k++) {
        term = term * (-y2) / (double)((2 * k) * (2 * k + 1));
        sum = sum + term;
    }
    return sum;
}

static double wdcos(double x) { return wdsin(0.5 * WIDE_PI - x); }

static double wdexp(double x)
{
    double s = x * 0.125, term = 1.0, sum = 1.0;
    for (int k = 1; k <= 24; k++) {
        term = term * s / (double)k;
        sum = sum + term;
    }
    sum = sum * sum;
    sum = sum * sum;
    sum = sum * sum;
    return sum;
}

static double wdsqrt(double s)
{
    if (s <= 0.0)
        return 0.0;
    double g = s > 1.0 ? s : 1.0;
    for (int k = 0; k < 64; k++)
        g = 0.5 * (g + s / g);
    return g;
}

static double wdln(double x)
{
    int k = 0;
    while (x > 1.41421356237309504880) { x *= 0.5; k++; }
    while (x < 0.70710678118654752440) { x *= 2.0; k--; }
    double u = (x - 1.0) / (x + 1.0), u2 = u * u, p = u, sum = u;
    for (int i = 1; i <= 20; i++) {
        p *= u2;
        sum += p / (double)(2 * i + 1);
    }
    return 2.0 * sum + (double)k * 0.69314718055994530942;
}

static double wdlog10(double x) { return wdln(x) / 2.30258509299404568402; }

static double wdtan(double x) { return wdsin(x) / wdcos(x); }

/* ---- integer arithmetic primitives ----------------------------------------------------------- */

static inline int32_t asr(int32_t x, int n)
{
    return x >= 0 ? x >> n : ~((~x) >> n);
}

static inline int32_t int16(int32_t x) { return (int32_t)clarus_wrap16(x); }
static inline int32_t even(int32_t x)  { return (int32_t)((uint32_t)x & ~UINT32_C(1)); }
static inline int32_t mult4(int32_t x) { return (int32_t)((uint32_t)x & ~UINT32_C(3)); }
static inline int32_t clampi(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }

static int32_t q15(int32_t c, int32_t x)
{
    uint32_t mag = x < 0 ? UINT32_C(0) - (uint32_t)x : (uint32_t)x;
    int p = mag < (UINT32_C(1) << 16) ? 0
          : mag < (UINT32_C(1) << 20) ? 4
          : mag < (UINT32_C(1) << 24) ? 8
          : mag < (UINT32_C(1) << 28) ? 12 : 15;
    return asr(clarus_mul32w(c, asr(x, p)), 15 - p);
}

static int32_t qdiv(int32_t n, int32_t d)
{
    uint64_t N = n < 0 ? (uint64_t)(-(int64_t)n) : (uint64_t)n;
    uint64_t D = d < 0 ? (uint64_t)(-(int64_t)d) : (uint64_t)d;
    bool neg = d == 0 ? n < 0 : (n < 0) != (d < 0);
    int32_t mag;
    if (D == 0 || N >= D) {
        mag = 32767;
    } else {
        mag = (int32_t)((65536 * N + D) / (2 * D));
        if (N >= 65536 && mag > 32767)
            mag = 32767;
    }
    return int16(neg ? -mag : mag);
}

/* ---- sections & noise filters ---------------------------------------------------------------- */

typedef struct wide_sect {
    int32_t alive, ramp, m1, m2;
    int32_t pf, pbw, oB, oC;
    int32_t f, bw, r, c;
    int32_t k[3], rk[3][3], B, C;
} wide_sect;

typedef struct wide_biquad {
    int32_t b0, b1, b2, a1, a2;
    int32_t x1, x2, y1, y2;
} wide_biquad;

struct clarus_wide {
    bool              configured, open;
    clarus_synth_cfg  cfg;
    int32_t           volume;

    /* tables for 22,050 Hz, built once at create */
    int16_t           pow2_20[20];
    int16_t           decay[WIDE_DECAY_N];
    int16_t           cos_t[WIDE_COS_N];
    int16_t           tilt_k[WIDE_TILT_MAX + 1][3];
    int16_t           flutter_sine[51];
    int16_t           flutter_rate[3];

    /* 4th-order 8 kHz low-pass for aspiration and frication noise */
    wide_biquad       lp_h[2], lp_f[2];

    uint32_t          noise_h, noise_f;
    int32_t           f0, oq, di, phase;
    int32_t           amp_base, amp_alt, amp;
    bool              dip_on, dip_alt;
    int32_t           dip_shift;
    int32_t           pend_lead, pend_open, pend_closed, pend_len, pend_amp;
    bool              tilt_on;
    wide_sect         tilt;

    wide_sect         np, nz, tp, tz;
    wide_sect         cas[8], par[8];
    int32_t           akf[8];
    int32_t           g_H, g_AB;

    int32_t           KC, KP;
    int64_t           total;            /* 11,025 Hz sample count for matching flutter phase       */

    int32_t           S[2 * CLARUS_SYNTH_BLOCK];
    int32_t           e[2 * CLARUS_SYNTH_BLOCK];
    uint8_t           tag[2 * CLARUS_SYNTH_BLOCK];
};

static double tilt_D(double p1, double p2, double f)
{
    double phi = 2.0 * WIDE_PI * f / (double)WIDE_SR;
    double re = 1.0 - p1 * wdcos(phi) - p2 * wdcos(2.0 * phi);
    double im = p1 * wdsin(phi) + p2 * wdsin(2.0 * phi);
    return wdsqrt(re * re + im * im);
}

static void tilt_design_22k(double w, int16_t abc[3])
{
    double r = wdexp(-WIDE_PI * w / (double)WIDE_SR);
    double theta = 2.0 * WIDE_PI * (3.0 * w / 8.0) / (double)WIDE_SR;
    double p1 = 2.0 * r * wdcos(theta);
    double p2 = -r * r;
    double d300 = tilt_D(p1, p2, 300.0);
    int32_t a = (int32_t)wdfloor(d300 * 32768.0);
    int bs = p1 >= 1.0 ? 1 : 0;
    int32_t b = (int32_t)wdfloor(p1 * 32768.0 / (bs ? 2.0 : 1.0));
    int32_t c = (int32_t)wdfloor(p2 * 32768.0);

    abc[0] = (int16_t)(a >> 2);
    abc[1] = (int16_t)(2 * ((b << bs) >> 2));
    abc[2] = (int16_t)(4 * asr(c, 2));
}

static double tilt_T_22k(double w)
{
    double r = wdexp(-WIDE_PI * w / (double)WIDE_SR);
    double theta = 2.0 * WIDE_PI * (3.0 * w / 8.0) / (double)WIDE_SR;
    double p1 = 2.0 * r * wdcos(theta);
    double p2 = -r * r;
    return 20.0 * wdlog10(tilt_D(p1, p2, 300.0) / tilt_D(p1, p2, 3000.0));
}

static void build_tables(clarus_wide *w)
{
    static const double fl_hz[3] = { 12.7, 7.1, 4.7 };

    for (int i = 0; i < 20; i++)
        w->pow2_20[i] = (int16_t)wdnearest(16384.0 * wdexp((double)i / 20.0 * 0.69314718055994530942));
    for (int bw = WIDE_DECAY_MIN; bw <= WIDE_DECAY_MAX; bw++)
        w->decay[bw - WIDE_DECAY_MIN] = (int16_t)wdnearest(32768.0 * wdexp(-WIDE_PI * (double)bw / (double)WIDE_SR));
    for (int f = WIDE_COS_MIN; f <= WIDE_COS_MAX; f++)
        w->cos_t[f - WIDE_COS_MIN] = (int16_t)wdnearest(32768.0 * wdcos(2.0 * WIDE_PI * (double)f / (double)WIDE_SR));
    for (int i = 0; i < 50; i++)
        w->flutter_sine[i] = (int16_t)wdfloor(6.5536 * wdsin(WIDE_PI * (double)i / 100.0));
    w->flutter_sine[50] = 0;
    for (int i = 0; i < 3; i++)
        w->flutter_rate[i] = (int16_t)wdnearest(2.0 * WIDE_PI * fl_hz[i] * 32768.0 / 1000.0);

    for (int tl = 1; tl <= WIDE_TILT_MAX; tl++) {
        double lo = 300.0, hi = 14000.0, best = 3000.0;
        for (int step = 0; step < 40; step++) {
            double mid = 0.5 * (lo + hi);
            double e = tilt_T_22k(mid) + (double)tl;
            best = mid;
            if (e > -0.01 && e < 0.01)
                break;
            if (e > 0.0)
                hi = mid;
            else
                lo = mid;
        }
        tilt_design_22k(best, w->tilt_k[tl]);
    }

    /* Two cascaded 2nd-order Butterworth sections at fc = 8,000 Hz, fs = 22,050 Hz, unity DC gain. */
    double K = wdtan(WIDE_PI * 8000.0 / (double)WIDE_SR);
    double K2 = K * K;
    static const double alpha[2] = { 0.7653668647301796, 1.8477590650225735 };
    for (int s = 0; s < 2; s++) {
        double norm = 1.0 / (1.0 + alpha[s] * K + K2);
        int32_t b0 = wdnearest(K2 * norm * 32768.0);
        int32_t a1 = wdnearest(2.0 * (K2 - 1.0) * norm * 32768.0);
        int32_t a2 = wdnearest((1.0 - alpha[s] * K + K2) * norm * 32768.0);
        int32_t b1 = 2 * b0;
        int32_t b2 = (32768 + a1 + a2) - b0 - b1;      /* adjust b2 by <= 1 LSB for exact unity DC gain */

        w->lp_h[s] = (wide_biquad){ .b0 = b0, .b1 = b1, .b2 = b2, .a1 = a1, .a2 = a2 };
        w->lp_f[s] = (wide_biquad){ .b0 = b0, .b1 = b1, .b2 = b2, .a1 = a1, .a2 = a2 };
    }
}

/* ---- life cycle ------------------------------------------------------------------------------ */

int clarus_wide_create(clarus_wide **out)
{
    clarus_wide *w;

    if (out == NULL)
        return CLARUS_E_ARG;
    w = calloc(1, sizeof *w);
    if (w == NULL)
        return CLARUS_E_NOMEM;
    build_tables(w);
    *out = w;
    return 0;
}

void clarus_wide_destroy(clarus_wide *w)
{
    free(w);
}

int clarus_wide_configure(clarus_wide *w, const clarus_synth_cfg *cfg)
{
    if (w == NULL || cfg == NULL || cfg->SR != WIDE_BASE_SR || clarus_synth_cfg_check(cfg) != 0)
        return CLARUS_E_ARG;
    w->cfg = *cfg;
    w->noise_h = w->noise_f = (uint32_t)cfg->RS;
    w->phase = 0;
    w->configured = true;
    w->open = false;
    return 0;
}

void clarus_wide_set_volume(clarus_wide *w, int32_t percent)
{
    if (w != NULL)
        w->volume = percent;
}

static void sect_open(wide_sect *x)
{
    x->alive = 0;
    x->ramp = 0;
    x->m1 = x->m2 = 0;
    x->pf = 0;
}

static void biquad_reset(wide_biquad *b)
{
    b->x1 = b->x2 = b->y1 = b->y2 = 0;
}

int clarus_wide_open(clarus_wide *w)
{
    if (w == NULL || !w->configured || w->open)
        return CLARUS_E_STATE;
    sect_open(&w->tilt);
    sect_open(&w->np);
    sect_open(&w->nz);
    sect_open(&w->tp);
    sect_open(&w->tz);
    for (int k = 0; k < 8; k++) {
        sect_open(&w->cas[k]);
        sect_open(&w->par[k]);
    }
    biquad_reset(&w->lp_h[0]);
    biquad_reset(&w->lp_h[1]);
    biquad_reset(&w->lp_f[0]);
    biquad_reset(&w->lp_f[1]);
    w->tilt_on = false;
    w->KC = w->KP = 0;
    w->pend_lead = w->pend_open = w->pend_closed = 0;
    w->total = 0;
    w->dip_on = w->dip_alt = false;
    w->open = true;
    return 0;
}

int clarus_wide_close(clarus_wide *w)
{
    if (w == NULL || !w->open)
        return CLARUS_E_STATE;
    w->open = false;
    return 0;
}

/* ---- frame helpers --------------------------------------------------------------------------- */

typedef struct wide_frame_in {
    int32_t p[CLARUS_FRAME_N];
    int32_t AV, AH, AF;
    bool    updated;
} wide_frame_in;

static bool level_ok(int32_t v) { return v >= -WIDE_LEVEL_MAX && v <= WIDE_LEVEL_MAX; }

static int32_t lin_db(const clarus_wide *w, int32_t d)
{
    int64_t t;
    if (d <= 0)
        return 0;
    t = (int64_t)299 * d / 90;
    if (t > 400)
        t = 400;
    return (int32_t)(((int64_t)w->pow2_20[t % 20] << (t / 20 + 1)) >> 15);
}

static void res_abc(int32_t r, int32_t c, int32_t out[3], bool round_low)
{
    int32_t C = asr(-(r * r), 15);
    int32_t B = asr(r * c, 15);
    if (round_low) {
        C = mult4(C);
        B = even(B);
    }
    out[0] = 8192 - B / 2 - C / 4;
    out[1] = B;
    out[2] = C;
}

static void into_domain(const clarus_wide *w, const int32_t par[CLARUS_FRAME_N], wide_frame_in *fr)
{
    static const uint8_t levels[] = {
        CLARUS_P_AV, CLARUS_P_AH, CLARUS_P_AF, CLARUS_P_AB, CLARUS_P_A1F, CLARUS_P_A2F, CLARUS_P_A3F, CLARUS_P_A4F,
        CLARUS_P_A5F, CLARUS_P_A6F, CLARUS_P_A7F, CLARUS_P_A8F
    };
    int32_t *p = fr->p;

    memcpy(p, par, sizeof fr->p);
    if (p[CLARUS_P_UI] < 0) p[CLARUS_P_UI] = 0;
    if (p[CLARUS_P_F0] < 0) p[CLARUS_P_F0] = 0;
    else if (p[CLARUS_P_F0] != 0) p[CLARUS_P_F0] = clampi(p[CLARUS_P_F0], 20, 10000);
    p[CLARUS_P_OQ] = clampi(p[CLARUS_P_OQ], 0, 100);
    p[CLARUS_P_DI] = clampi(p[CLARUS_P_DI], 0, 100);
    if (p[CLARUS_P_TL] < 0) p[CLARUS_P_TL] = 0;
    p[CLARUS_P_FL] = w->total > WIDE_FL_LAST ? 0 : clampi(p[CLARUS_P_FL], 0, 32767);
    for (size_t i = 0; i < CLARUS_COUNT(levels); i++)
        if (!level_ok(p[levels[i]]))
            p[levels[i]] = clampi(p[levels[i]], -WIDE_LEVEL_MAX, WIDE_LEVEL_MAX);
    fr->AV = p[CLARUS_P_AV];
    fr->AH = p[CLARUS_P_AH];
    fr->AF = p[CLARUS_P_AF];
    fr->updated = false;
}

static void sect_lookup(const clarus_wide *w, wide_sect *x)
{
    x->f = clampi(x->f, WIDE_COS_MIN, WIDE_COS_MAX);
    x->bw = clampi(x->bw, WIDE_DECAY_MIN, WIDE_DECAY_MAX);
    x->r = w->decay[x->bw - WIDE_DECAY_MIN];
    x->c = w->cos_t[x->f - WIDE_COS_MIN];
}

static void pair_setup(const clarus_wide *w, wide_sect *pole, wide_sect *zero)
{
    if (pole->f == zero->f && pole->bw == zero->bw) {
        pole->alive = zero->alive = 0;
    } else {
        pole->alive = zero->alive = w->KC;
        sect_lookup(w, pole);
        sect_lookup(w, zero);
    }
}

static void sect_coefficients(wide_sect *x)
{
    int32_t abc[3];

    res_abc(x->r, x->c, abc, true);
    x->k[0] = abc[0];
    x->k[1] = x->B = abc[1];
    x->k[2] = x->C = abc[2];
    if (x->pf != 0 && (x->f != x->pf || x->bw != x->pbw)) {
        int32_t dB = int16(asr(abc[1] - x->oB, 2));
        int32_t dC = int16(asr(abc[2] - x->oC, 2));

        x->ramp = 3;
        for (int j = 1; j <= 3; j++) {
            int32_t Bj = even(int16(x->oB + j * dB));
            int32_t Cj = mult4(int16(x->oC + j * dC));
            x->rk[j - 1][0] = int16(8192 - Bj / 2 - Cj / 4);
            x->rk[j - 1][1] = Bj;
            x->rk[j - 1][2] = Cj;
        }
    } else {
        x->ramp = 0;
    }
}

static void zero_form(int32_t k[3])
{
    int32_t A = k[0] != 0 ? k[0] : 1;
    int32_t b = int16(-8 * k[1] / A);
    int32_t c = int16(-4 * k[2] / A);

    k[0] = int16(16 - b - c);
    k[1] = b;
    k[2] = c;
}

static void filters_setup(clarus_wide *w, const wide_frame_in *fr)
{
    static const uint8_t fpos[8] = {
        CLARUS_P_F1, CLARUS_P_F2, CLARUS_P_F3, CLARUS_P_F4,
        CLARUS_P_F5, CLARUS_P_F6, CLARUS_P_F7, CLARUS_P_F8
    };
    static const uint8_t bpos[8] = {
        CLARUS_P_B1, CLARUS_P_B2, CLARUS_P_B3, CLARUS_P_B4,
        CLARUS_P_B5, CLARUS_P_B6, CLARUS_P_B7, CLARUS_P_B8
    };
    const int32_t *p = fr->p;
    int32_t base;

    w->np.f = p[CLARUS_P_FNP];  w->np.bw = p[CLARUS_P_BNP];
    w->nz.f = p[CLARUS_P_FNZ];  w->nz.bw = p[CLARUS_P_BNZ];
    w->tp.f = p[CLARUS_P_FTP];  w->tp.bw = p[CLARUS_P_BTP];
    w->tz.f = p[CLARUS_P_FTZ];  w->tz.bw = p[CLARUS_P_BTZ];
    for (int k = 0; k < 8; k++) {
        w->cas[k].f = w->par[k].f = p[fpos[k]];
        w->cas[k].bw = k >= 5 ? 2 * p[bpos[k]] : p[bpos[k]];   /* B6..B8 doubled */
        w->par[k].bw = p[CLARUS_P_B1F + k];
        w->akf[k] = p[CLARUS_P_A1F + k];
    }

    if (w->KC > 0) {
        pair_setup(w, &w->np, &w->nz);
        pair_setup(w, &w->tp, &w->tz);
    }

    for (int k = 0; k < 8; k++) {
        w->cas[k].alive = w->KC;
        sect_lookup(w, &w->cas[k]);
    }

    for (int k = 0; k < 8; k++) {
        wide_sect *x = &w->par[k];
        if (w->KP > 0) {
            if (w->akf[k] != 0)
                x->alive = w->KP;
            x->c = w->cas[k].c;
            x->bw = clampi(x->bw, WIDE_DECAY_MIN, WIDE_DECAY_MAX);
            x->r = w->decay[x->bw - WIDE_DECAY_MIN];
        } else {
            x->alive = 0;
        }
    }

    if (w->np.alive != 0) sect_coefficients(&w->np);
    if (w->nz.alive != 0) sect_coefficients(&w->nz);
    if (w->tp.alive != 0) sect_coefficients(&w->tp);
    if (w->tz.alive != 0) sect_coefficients(&w->tz);
    for (int k = 0; k < 8; k++)
        if (w->cas[k].alive != 0)
            sect_coefficients(&w->cas[k]);

    base = fr->AF + w->cfg.G0 + w->cfg.GF;
    if (p[CLARUS_P_AB] != 0)
        w->g_AB = int16(q15(-4, lin_db(w, base + p[CLARUS_P_AB])));
    for (int k = 0; k < 8; k++) {
        wide_sect *x = &w->par[k];
        if (x->alive == 0)
            continue;
        if (w->akf[k] != 0) {
            int32_t abc[3];
            int32_t sign = (k % 2 == 0) ? 4 : -4;
            int32_t g = int16(q15(sign, lin_db(w, base + w->akf[k])));
            res_abc(x->r, x->c, abc, true);
            x->k[0] = int16(q15(abc[0], g));
            x->k[1] = abc[1];
            x->k[2] = abc[2];
        } else {
            x->k[0] = 0;
            x->k[1] = int16(asr(x->r * x->c, 15));
            x->k[2] = int16(asr(-(x->r * x->r), 15));
        }
    }

    if (w->KC > 0) {
        wide_sect *z[2] = { &w->nz, &w->tz };
        for (int i = 0; i < 2; i++) {
            if (z[i]->alive == 0)
                continue;
            zero_form(z[i]->k);
            for (int j = 0; j < 3 && z[i]->ramp != 0; j++)
                zero_form(z[i]->rk[j]);
        }
    }
}

static void sect_frame_end(wide_sect *x)
{
    if (x->alive != 0) {
        x->pf = x->f;
        x->pbw = x->bw;
        x->oB = x->B;
        x->oC = x->C;
    } else {
        x->pf = x->pbw = 0;
        x->m1 = x->m2 = 0;
        x->oB = x->oC = 0;
    }
}

static void frame_end(clarus_wide *w)
{
    sect_frame_end(&w->np);
    sect_frame_end(&w->nz);
    sect_frame_end(&w->tp);
    sect_frame_end(&w->tz);
    for (int k = 0; k < 8; k++) {
        sect_frame_end(&w->cas[k]);
        if (w->par[k].alive == 0)
            w->par[k].m1 = w->par[k].m2 = 0;
    }
}

/* Accumulate all three resonator terms before rounding once to nearest. */
static inline int32_t res_step(const int32_t k[3], int32_t y1, int32_t y2, int32_t x)
{
    int64_t acc = (int64_t)k[2] * y2 + 2 * (int64_t)k[1] * y1 + 4 * (int64_t)k[0] * x;
    return (int32_t)((acc + 16384) >> 15);
}

static void resonate(wide_sect *x, int32_t *S, int n)
{
    int32_t y1 = x->m1, y2 = x->m2;
    int i = 0;

    for (; x->ramp > 0 && i < n; i++, x->ramp--) {
        int32_t y = res_step(x->rk[3 - x->ramp], y1, y2, S[i]);
        y2 = y1;
        y1 = y;
        S[i] = y;
    }
    for (; i < n; i++) {
        int32_t y = res_step(x->k, y1, y2, S[i]);
        y2 = y1;
        y1 = y;
        S[i] = y;
    }
    x->m1 = y1;
    x->m2 = y2;
}

static inline int32_t zero_step(const int32_t k[3], int32_t x1, int32_t x2, int32_t x)
{
    return clarus_add32w(clarus_add32w(asr(clarus_mul32w(k[0], x), 4), asr(clarus_mul32w(k[1], x1), 4)),
                         asr(clarus_mul32w(k[2], x2), 4));
}

static void antiresonate(wide_sect *z, int32_t *S, int n)
{
    int32_t x1 = z->m1, x2 = z->m2;
    int i = 0;

    for (; z->ramp > 0 && i < n; i++, z->ramp--) {
        int32_t x = S[i];
        S[i] = zero_step(z->rk[3 - z->ramp], x1, x2, x);
        x2 = x1;
        x1 = x;
    }
    for (; i < n; i++) {
        int32_t x = S[i];
        S[i] = zero_step(z->k, x1, x2, x);
        x2 = x1;
        x1 = x;
    }
    z->m1 = x1;
    z->m2 = x2;
}

static void tilt_run(clarus_wide *w, int start, int count)
{
    wide_sect *t = &w->tilt;
    int32_t y1 = t->m1, y2 = t->m2;

    if (start >= 1) w->S[start - 1] = y1;
    if (start >= 2) w->S[start - 2] = y2;
    if (count == 0) {
        t->m2 = y1;
        return;
    }
    for (int i = start; i < start + count; i++) {
        int32_t y = res_step(t->k, y1, y2, w->S[i]);
        y2 = y1;
        y1 = y;
        w->S[i] = y;
    }
    t->m1 = y1;
    t->m2 = y2;
}

static void pulse(int32_t *dst, int32_t first, int32_t count, int32_t L, int32_t a)
{
    int32_t slope;

    if (a == 0) {
        memset(dst, 0, (size_t)count * sizeof *dst);
        return;
    }
    slope = qdiv(clarus_mul32w(3, a), 4 * WIDE_SR);
    for (int32_t i = 0; i < count; i++) {
        int32_t tau = qdiv(first + i, L);
        dst[i] = q15(slope, clarus_mul32w(16, q15(tau, 21845 - tau)));
    }
}

static void period_at_11k(int32_t f0, int32_t oq, int32_t phase, int32_t *P, int32_t *Lo, int32_t *next_phase)
{
    int64_t T = (int64_t)10000 * WIDE_BASE_SR / f0;
    int64_t p = (T - phase + 999) / 1000;
    int64_t lo = ((int64_t)100 * WIDE_BASE_SR * oq + (int64_t)(499 - phase) * f0) / ((int64_t)1000 * f0);

    *P = (int32_t)p;
    *Lo = (int32_t)lo;
    *next_phase = (int32_t)(phase + 1000 * p - T);
}

static int32_t table_sine(const clarus_wide *w, int32_t phi)
{
    int k = phi <= 8192 ? 0 : phi <= 16384 ? 1 : phi <= 24576 ? 2 : 3;
    int32_t u = phi - 8192 * k;
    int32_t j = 50 * u / 32768;
    int32_t val = (k == 0 || k == 2) ? w->flutter_sine[j] : w->flutter_sine[50 - j];
    return k < 2 ? val : -val;
}

static void flutter(clarus_wide *w, int32_t FL)
{
    int32_t sum = 0, f0;

    for (int m = 0; m < 3; m++) {
        int64_t turn = ((int64_t)w->flutter_rate[m] * w->total) % WIDE_BASE_SR;
        sum += table_sine(w, qdiv((int32_t)turn, WIDE_BASE_SR));
    }
    f0 = w->f0 + q15(FL, q15(sum, w->f0));
    w->f0 = f0 < 1 ? 1 : f0;
}

static void source_update(clarus_wide *w, const wide_frame_in *fr)
{
    const int32_t *p = fr->p;
    int32_t tl;

    if (p[CLARUS_P_FL] != 0)
        flutter(w, p[CLARUS_P_FL]);
    if (w->oq > 0) {
        int32_t v = fr->AV + w->cfg.GV + w->cfg.G0;
        w->amp_base = v > 0 ? asr(clarus_mul32w(lin_db(w, v), 591), 5) : 0;
    }
    if (!w->dip_on && w->di > 0) {
        w->dip_on = true;
        w->dip_alt = false;
    } else if (w->dip_on && w->di == 0) {
        w->dip_on = false;
        w->dip_alt = false;
    }
    if (w->dip_on) {
        w->dip_shift = (int32_t)((int64_t)w->di * WIDE_BASE_SR * (100 - w->oq) / ((int64_t)1000 * w->f0));
        w->amp_alt = w->di < 100 ? clarus_mul32w(w->amp_base, 100 - w->di) / 100 : 0;
    } else {
        w->amp = w->amp_base;
    }
    tl = p[CLARUS_P_TL] > WIDE_TILT_MAX ? WIDE_TILT_MAX : p[CLARUS_P_TL];
    if (tl != 0) {
        w->tilt_on = true;
        w->tilt.k[0] = w->tilt_k[tl][0];
        w->tilt.k[1] = w->tilt_k[tl][1];
        w->tilt.k[2] = w->tilt_k[tl][2];
    } else {
        w->tilt_on = false;
    }
}

static void source_block(clarus_wide *w, wide_frame_in *fr, int n22)
{
    int pos = 0, k;

    k = w->pend_lead < n22 - pos ? w->pend_lead : n22 - pos;
    if (k > 0) {
        memset(w->S + pos, 0, (size_t)k * sizeof w->S[0]);
        memset(w->tag + pos, WIDE_TAG_CLOSED, (size_t)k);
        w->pend_lead -= k;
        pos += k;
    }
    k = w->pend_open < n22 - pos ? w->pend_open : n22 - pos;
    if (k > 0) {
        pulse(w->S + pos, w->pend_len - w->pend_open, k, w->pend_len, w->pend_amp);
        memset(w->tag + pos, WIDE_TAG_OPEN, (size_t)k);
        w->pend_open -= k;
        pos += k;
    }
    k = w->pend_closed < n22 - pos ? w->pend_closed : n22 - pos;
    if (k > 0) {
        memset(w->S + pos, 0, (size_t)k * sizeof w->S[0]);
        memset(w->tag + pos, WIDE_TAG_CLOSED, (size_t)k);
        w->pend_closed -= k;
        pos += k;
    }

    if (pos > 0 && w->tilt_on)
        tilt_run(w, 0, pos);

    if (pos < n22) {
        if (w->f0 != 0 && fr->AV != 0) {
            int at = pos;
            if (!fr->updated) {
                source_update(w, fr);
                fr->updated = true;
            }
            while (at < n22) {
                int32_t P11, Lo11, next_phase, lead11 = 0, closed11, amp;
                period_at_11k(w->f0, w->oq, w->phase, &P11, &Lo11, &next_phase);
                if (w->dip_on) {
                    if (w->dip_alt) {
                        w->amp = w->amp_alt;
                        lead11 = w->dip_shift;
                    } else {
                        w->amp = w->amp_base;
                    }
                    w->dip_alt = !w->dip_alt;
                }
                amp = w->amp;
                if (Lo11 > P11) Lo11 = P11;
                if (Lo11 < 0) Lo11 = 0;
                if (lead11 > P11 - Lo11) lead11 = P11 - Lo11;
                closed11 = P11 - Lo11 - lead11;

                /* Doubling each 11,025 Hz interval preserves exact boundary lock with primary. */
                int32_t lead = 2 * lead11, open = 2 * Lo11, closed = 2 * closed11;

                k = lead < n22 - at ? lead : n22 - at;
                memset(w->S + at, 0, (size_t)k * sizeof w->S[0]);
                memset(w->tag + at, WIDE_TAG_CLOSED, (size_t)k);
                w->pend_lead = lead - k;
                at += k;

                k = open < n22 - at ? open : n22 - at;
                pulse(w->S + at, 0, k, open, amp);
                memset(w->tag + at, WIDE_TAG_OPEN, (size_t)k);
                w->pend_open = open - k;
                w->pend_len = open;
                w->pend_amp = amp;
                at += k;

                k = closed < n22 - at ? closed : n22 - at;
                memset(w->S + at, 0, (size_t)k * sizeof w->S[0]);
                memset(w->tag + at, WIDE_TAG_CLOSED, (size_t)k);
                w->pend_closed = closed - k;
                at += k;

                w->phase = next_phase;
            }
        } else {
            memset(w->S + pos, 0, (size_t)(n22 - pos) * sizeof w->S[0]);
            memset(w->tag + pos, fr->AH != 0 ? WIDE_TAG_OPEN : WIDE_TAG_CLOSED, (size_t)(n22 - pos));
            w->phase = 0;
        }
    }

    if (w->tilt_on)
        tilt_run(w, pos, n22 - pos);
}

static int32_t biquad_step(wide_biquad *b, int32_t x)
{
    int64_t acc = (int64_t)b->b0 * x + (int64_t)b->b1 * b->x1 + (int64_t)b->b2 * b->x2
                - (int64_t)b->a1 * b->y1 - (int64_t)b->a2 * b->y2;
    int32_t y = (int32_t)((acc + 16384) >> 15);
    b->x2 = b->x1;
    b->x1 = x;
    b->y2 = b->y1;
    b->y1 = y;
    return y;
}

static void noise_block(uint32_t *state, wide_biquad lp[2], const wide_frame_in *fr,
                        const uint8_t *tag, int32_t *v, int n22)
{
    uint32_t st = *state;

    for (int i = 0; i < n22; i++) {
        st = UINT32_C(1664525) * st + UINT32_C(1013904223);
        int32_t x = (int32_t)clarus_wrap16((int32_t)st);
        if (fr->AV != 0 && tag[i] == WIDE_TAG_CLOSED)
            x = asr(x, 1);
        int32_t s = biquad_step(&lp[0], 16 * x);
        v[i] = biquad_step(&lp[1], s);
    }
    *state = st;
}

static void cascade_block(clarus_wide *w, const wide_frame_in *fr, int n22, int32_t block_ms)
{
    int32_t *S = w->S;

    if (fr->AH != 0) {
        noise_block(&w->noise_h, w->lp_h, fr, w->tag, w->e, n22);
        for (int i = 0; i < n22; i++)
            S[i] = clarus_add32w(S[i], q15(w->g_H, w->e[i]));
    }
    if (w->np.alive != 0) resonate(&w->np, S, n22);
    if (w->nz.alive != 0) antiresonate(&w->nz, S, n22);
    if (w->tp.alive != 0) resonate(&w->tp, S, n22);
    if (w->tz.alive != 0) antiresonate(&w->tz, S, n22);
    for (int k = 7; k >= 0; k--)
        if (w->cas[k].alive != 0)
            resonate(&w->cas[k], S, n22);
    /* Boost cascade output (voicing + aspiration) by 6 dB before mixing frication. */
    for (int i = 0; i < n22; i++)
        S[i] = clarus_mul32w(S[i], 2);
    if (fr->AV == 0 && fr->AH == 0) {
        w->KC -= block_ms;
        if (w->KC < 0)
            w->KC = 0;
    }
}

static void parallel_block(clarus_wide *w, const wide_frame_in *fr, int n22, int32_t block_ms)
{
    int32_t *S = w->S, *e = w->e;

    if (fr->AF != 0) {
        noise_block(&w->noise_f, w->lp_f, fr, w->tag, e, n22);
        if (fr->p[CLARUS_P_AB] != 0)
            for (int i = 0; i < n22; i++)
                S[i] = clarus_add32w(S[i], q15(w->g_AB, e[i]));
    }
    for (int k = 0; k < 8; k++) {
        wide_sect *x = &w->par[k];
        int32_t y1, y2;
        bool driven = fr->AF != 0 && w->akf[k] != 0;

        if (x->alive == 0)
            continue;
        y1 = x->m1;
        y2 = x->m2;
        for (int i = 0; i < n22; i++) {
            int32_t y = res_step(x->k, y1, y2, driven ? e[i] : 0);
            y2 = y1;
            y1 = y;
            S[i] = clarus_add32w(S[i], y);
        }
        x->m1 = y1;
        x->m2 = y2;
        if (w->akf[k] == 0) {
            x->alive -= block_ms;
            if (x->alive < 0)
                x->alive = 0;
        }
    }
    if (fr->AF == 0) {
        w->KP -= block_ms;
        if (w->KP < 0)
            w->KP = 0;
    }
}

int clarus_wide_frame(clarus_wide *w, const int32_t par[CLARUS_FRAME_N], int32_t *out, size_t cap)
{
    wide_frame_in fr;
    int64_t product;
    int32_t N11, N22, left11;

    if (w == NULL || par == NULL)
        return CLARUS_E_ARG;
    if (!w->open)
        return CLARUS_E_STATE;
    product = (int64_t)(par[CLARUS_P_UI] < 0 ? 0 : par[CLARUS_P_UI]) * (int64_t)w->cfg.time_scale * WIDE_BASE_SR;
    if (product > INT32_MAX)
        return CLARUS_E_ARG;
    N11 = (int32_t)(product / 100000);
    N22 = 2 * N11;
    if (cap < (size_t)N22 || (N22 > 0 && out == NULL))
        return CLARUS_E_LIMIT;

    into_domain(w, par, &fr);
    if (fr.AV != 0 || fr.AH != 0)
        w->KC = 20;
    if (fr.AF != 0)
        w->KP = 20;

    filters_setup(w, &fr);
    w->f0 = fr.p[CLARUS_P_F0];
    w->oq = fr.p[CLARUS_P_OQ];
    w->di = fr.p[CLARUS_P_DI];
    w->g_H = fr.AH != 0 ? int16(q15(12800, lin_db(w, w->cfg.G0 + w->cfg.GH + fr.AH))) : 0;

    for (left11 = N11; left11 > 0; ) {
        int n11 = left11 < CLARUS_SYNTH_BLOCK ? (int)left11 : CLARUS_SYNTH_BLOCK;
        int n22 = 2 * n11;
        int32_t block_ms = 1000 * n11 / WIDE_BASE_SR;

        if (w->KC <= 0 && w->KP <= 0 && w->pend_lead + w->pend_open + w->pend_closed == 0) {
            memset(out, 0, (size_t)n22 * sizeof *out);
        } else {
            source_block(w, &fr, n22);
            if (w->cfg.OS == 0 && w->KC > 0)
                cascade_block(w, &fr, n22, block_ms);
            if (w->cfg.OS == 0 && w->KP > 0)
                parallel_block(w, &fr, n22, block_ms);
            for (int i = 0; i < n22; i++) {
                /* Retain 4 extra fractional bits (skip synth's >> 4) so output is 1/16 counts. */
                int32_t o = w->S[i];
                if (w->volume != 100)
                    o = (int32_t)(((int64_t)o * w->volume) / 100);
                out[i] = o;
            }
        }
        out += n22;
        left11 -= n11;
    }

    w->total += N11;
    frame_end(w);
    return N22;
}
