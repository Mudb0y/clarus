/*
 * synth/synth.c -- fixed-point cascade/parallel formant synthesiser (contract in synth/synth.h).
 *
 * Precomputed coefficient tables are generated at build time by tools/gen/gen_synth.c. Pure
 * integer arithmetic; no allocations after create; no global mutable state.
 *
 * [guard] marks defensive checks for invalid call sequences, null arguments, or out-of-domain
 * inputs that unit tests exercise directly.
 *
 * CLARUS_SYNTH_PLANT: compile-time fault-injection switch (-DCLARUS_SYNTH_PLANT=N) used to verify
 * that sample-exact regression tests detect specific arithmetic regressions; 0 in normal builds.
 */
#include <stdlib.h>
#include <string.h>

#include "synth/synth.h"
#include "synth/synth_int.h"

#ifndef CLARUS_SYNTH_PLANT
#define CLARUS_SYNTH_PLANT 0
#endif
#define PLANT(n) (CLARUS_SYNTH_PLANT == (n))

/* ---- small arithmetic (0.4) ------------------------------------------------------------------ */

/* floor(x / 2^n) for any sign of x. */
static inline int32_t asr(int32_t x, int n)
{
    return x >= 0 ? x >> n : ~((~x) >> n);
}

static inline int32_t int16(int32_t x)
{
    return (int32_t)clarus_wrap16(x);
}

/* The lowest bit, or the lowest two bits, cleared: rounding toward minus infinity. */
static inline int32_t even(int32_t x)
{
    return (int32_t)((uint32_t)x & ~UINT32_C(1));
}

static inline int32_t mult4(int32_t x)
{
    return (int32_t)((uint32_t)x & ~UINT32_C(3));
}

static inline int32_t clampi(int32_t v, int32_t lo, int32_t hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

/* ---- the three primitives (0.5) -------------------------------------------------------------- */

int32_t clarus_synth_q(int32_t c, int32_t x)
{
    uint32_t mag = x < 0 ? UINT32_C(0) - (uint32_t)x : (uint32_t)x;
    int p;

    if (mag < (UINT32_C(1) << 16))
        p = 0;
    else if (mag < (UINT32_C(1) << 20))
        p = 4;
    else if (mag < (UINT32_C(1) << 24))
        p = 8;
    else if (mag < (UINT32_C(1) << 28))
        p = 12;
    else
        p = 15;
    if (PLANT(13))                                      /* the second argument is not shortened */
        return (int32_t)(((int64_t)c * (int64_t)x) >> 15);
    return asr(clarus_mul32w(c, asr(x, p)), 15 - p);
}

#define q15 clarus_synth_q         /* the name the formulae below are easier to read with */

int32_t clarus_synth_qdiv(int32_t n, int32_t d)
{
    uint64_t N = n < 0 ? (uint64_t)(-(int64_t)n) : (uint64_t)n;
    uint64_t D = d < 0 ? (uint64_t)(-(int64_t)d) : (uint64_t)d;
    bool negative = d == 0 ? n < 0 : (n < 0) != (d < 0);
    int32_t mag;

    if (D == 0 || N >= D) {
        mag = 32767;
    } else {
        mag = (int32_t)clarus_udiv64(65536 * N + D, 2 * D);
        /* Guard against Q15 overflow when a numerator >= 2^16 remains below D: saturate to 32767. */
        if (N >= 65536 && mag > 32767)
            mag = 32767;                                /* [guard] */
    }
    return int16(negative ? -mag : mag);
}

int32_t clarus_synth_lin(int32_t d)
{
    int64_t t;

    if (d <= 0)
        return 0;
    t = clarus_sdiv64((int64_t)299 * d, 90);
    /* A frication gain adds two levels, AF and the bypass's or the formant's own: 124 to 132 dB
       for a male voice's th, f and k bursts. A cap of 400 (120 dB) cut those by up to 12 dB, and
       the th lost its rise before the next sound. 540 (162 dB) keeps every gain within 16 bits. */
    if (t > 540)
        t = 540;
    return (int32_t)(((int64_t)clarus_synth_pow2_20[clarus_smod64(t, 20)] << (clarus_sdiv64(t, 20) + 1)) >> 15);
}

/* ---- 4.2: the resonator's coefficients ------------------------------------------------------- */

clarus_synth_abc clarus_synth_res(int32_t r, int32_t c)
{
    clarus_synth_abc k;

    k.C = asr(-(r * r), 15);
    k.B = asr(r * c, 15);
    if (!PLANT(6)) {
        k.C = mult4(k.C);
        k.B = even(k.B);
    }
    k.A = 8192 - k.B / 2 - k.C / 4;
    return k;
}

/* ---- 3.3: period arithmetic ------------------------------------------------------------------ */

clarus_synth_period clarus_synth_period_at(int32_t SR, int32_t f0, int32_t oq, int32_t phase)
{
    clarus_synth_period p;
    int64_t T = clarus_sdiv64((int64_t)10000 * SR, f0);
    int64_t P = clarus_sdiv64(T - phase + 999, 1000);
    int64_t Lo = clarus_sdiv64((int64_t)100 * SR * oq + (int64_t)(499 - phase) * f0, (int64_t)1000 * f0);

    p.T = (int32_t)T;
    p.P = (int32_t)P;
    p.Lo = (int32_t)Lo;
    p.Lc = (int32_t)(P - Lo);
    p.phase = (int32_t)(phase + 1000 * P - T);
    return p;
}

int clarus_synth_rate_index(int32_t SR)
{
    return SR == 8000 ? 0 : SR == 11025 ? 1 : -1;
}

/* ---- state (6.2) ----------------------------------------------------------------------------- */

/* One second-order section (4.1). m1 and m2 are the two previous outputs of a resonator, or the
   two previous inputs of an antiresonator, the newer first. */
typedef struct sect {
    int32_t alive;                  /* 0: the section is off                                    */
    int32_t ramp;                   /* ramp triples still to be used, 3..0                      */
    int32_t m1, m2;
    int32_t pf, pbw;                /* frequency and bandwidth of the previous frame            */
    int32_t oB, oC;                 /* B and C of the previous frame                            */
    int32_t f, bw;                  /* working values of this frame (4.4 step 1)                */
    int32_t r, c;                   /* looked up for them                                       */
    int32_t k[3];                   /* steady coefficients as the section runs them: A, B, C of
                                       a resonator; a, b, c of an antiresonator                 */
    int32_t rk[3][3];               /* the three ramp sets, in the same form                    */
    int32_t B, C;                   /* the resonator-form B and C of this frame (for oB, oC)    */
} sect;

enum { TAG_CLOSED = 0, TAG_OPEN = 1 };

struct clarus_synth {
    bool          configured, open;
    clarus_synth_cfg cfg;
    int           rate;             /* table index of cfg.SR                                    */
    int32_t       volume;

    uint32_t      noise_h, noise_f; /* 3.9: aspiration and frication generators                 */

    /* the voicing source (3.1) */
    int32_t       f0, oq, di;
    int32_t       phase;
    int32_t       amp_base, amp_alt, amp;
    bool          dip_on, dip_alt;
    int32_t       dip_shift;
    int32_t       pend_lead, pend_open, pend_closed, pend_len, pend_amp;
    bool          tilt_on;
    sect          tilt;

    /* the vocal tract (4.1) */
    sect          np, nz, tp, tz;
    sect          cas[8], par[8];
    int32_t       akf[8];           /* A1F..A8F of this frame                                   */
    int32_t       g_H, g_AB;        /* 5.2, 5.3                                                 */

    int32_t       KC, KP;           /* 2.4                                                      */
    int64_t       total;            /* samples delivered since open, before the frame in hand   */

    /* one block of work */
    int32_t       S[CLARUS_SYNTH_BLOCK];
    int32_t       e[CLARUS_SYNTH_BLOCK];
    uint8_t       tag[CLARUS_SYNTH_BLOCK];
};

/* The frame in hand, brought into the domain. */
typedef struct frame_in {
    int32_t p[CLARUS_FRAME_N];
    int32_t AV, AH, AF;
    bool    updated;                /* the source update of 3.4 has been made in this frame      */
} frame_in;

/* ---- life cycle (1.1, 6.3) ------------------------------------------------------------------- */

int clarus_synth_create(clarus_synth **out)
{
    clarus_synth *s;

    if (out == NULL)
        return CLARUS_E_ARG;                               /* [guard] */
    s = calloc(1, sizeof *s);
    *out = s;
    return s == NULL ? CLARUS_E_NOMEM : 0;
}

void clarus_synth_destroy(clarus_synth *s)
{
    free(s);
}

/* Clamping bound on synthesis settings and frame levels. */
enum { LEVEL_MAX = 100000 };

static bool level_ok(int32_t v)
{
    return v >= -LEVEL_MAX && v <= LEVEL_MAX;
}

int clarus_synth_cfg_check(const clarus_synth_cfg *cfg)
{
    /* The frame player makes these checks itself, to say which setting it refuses, so no frame
       file brings a refusal here. */
    if (cfg == NULL || clarus_synth_rate_index(cfg->SR) < 0)
        return CLARUS_E_ARG;                               /* [guard] */
    if (cfg->NF < 1 || cfg->NF > 8)
        return CLARUS_E_ARG;                               /* [guard] */
    if (cfg->RS < -32768 || cfg->RS > 32767)
        return CLARUS_E_ARG;                               /* [guard] */
    if (cfg->time_scale < 0 || cfg->time_scale > 100000)
        return CLARUS_E_ARG;                               /* [guard] */
    if (!level_ok(cfg->GV) || !level_ok(cfg->GH) || !level_ok(cfg->GF) || !level_ok(cfg->G0))
        return CLARUS_E_ARG;                               /* [guard] */
    return 0;
}

int clarus_synth_configure(clarus_synth *s, const clarus_synth_cfg *cfg)
{
    if (s == NULL || clarus_synth_cfg_check(cfg) != 0)
        return CLARUS_E_ARG;                               /* [guard] */
    s->cfg = *cfg;
    s->rate = clarus_synth_rate_index(cfg->SR);
    s->noise_h = s->noise_f = (uint32_t)cfg->RS;        /* RS as a sign-extended 16-bit number */
    s->phase = 0;
    s->configured = true;
    s->open = false;
    return 0;
}

void clarus_synth_set_volume(clarus_synth *s, int32_t percent)
{
    if (s != NULL)
        s->volume = percent;
}

static void sect_open(sect *x)
{
    x->alive = 0;
    x->ramp = 0;
    x->m1 = x->m2 = 0;
    x->pf = 0;
}

int clarus_synth_open(clarus_synth *s)
{
    if (s == NULL || !s->configured || s->open)
        return CLARUS_E_STATE;                             /* [guard] */
    sect_open(&s->tilt);
    sect_open(&s->np);
    sect_open(&s->nz);
    sect_open(&s->tp);
    sect_open(&s->tz);
    for (int k = 0; k < 8; k++) {
        sect_open(&s->cas[k]);
        sect_open(&s->par[k]);
    }
    s->tilt_on = false;
    s->KC = s->KP = 0;
    s->pend_lead = s->pend_open = s->pend_closed = 0;
    s->total = 0;
    s->dip_on = s->dip_alt = false;
    s->open = true;
    return 0;
}

bool clarus_synth_is_open(const clarus_synth *s)
{
    return s != NULL && s->open;
}

int clarus_synth_close(clarus_synth *s)
{
    if (s == NULL || !s->open)
        return CLARUS_E_STATE;
    s->open = false;
    return 0;
}

/* ---- parameter domain checks (synth/synth.h) ------------------------------------------------- */

/* Flutter accumulation is bounded so 2615 * total stays within 31 bits: up to 821,217 samples
   per frame run. */
enum { FL_LAST_TOTAL = 821217 };

int clarus_synth_frame_check(const clarus_synth_cfg *cfg, const int32_t par[CLARUS_FRAME_N],
                          int64_t delivered, int *pos)
{
    int bad = -1;

    if (cfg == NULL || par == NULL)
        return CLARUS_E_ARG;                               /* [guard] */
    for (int p = 0; p < CLARUS_FRAME_N && bad < 0; p++) {
        int32_t v = par[p];
        bool ok = true;

        switch (p) {
        case CLARUS_P_UI:
            ok = v >= 0 && (int64_t)v * (int64_t)cfg->time_scale * (int64_t)cfg->SR <= INT32_MAX;
            break;
        case CLARUS_P_F0:
            ok = v == 0 || (v >= 20 && v <= 10000);
            break;
        case CLARUS_P_OQ:
        case CLARUS_P_DI:
            ok = v >= 0 && v <= 100;
            break;
        case CLARUS_P_TL:
            ok = v >= 0;
            break;
        case CLARUS_P_FL:
            ok = v >= 0 && v <= 32767 && (v == 0 || delivered <= FL_LAST_TOTAL);
            break;
        case CLARUS_P_AV: case CLARUS_P_AH: case CLARUS_P_AF: case CLARUS_P_AB:
        case CLARUS_P_A1F: case CLARUS_P_A2F: case CLARUS_P_A3F: case CLARUS_P_A4F:
        case CLARUS_P_A5F: case CLARUS_P_A6F: case CLARUS_P_A7F: case CLARUS_P_A8F:
            ok = level_ok(v);
            break;
        default:
            break;
        }
        if (!ok)
            bad = p;
    }
    if (bad < 0)
        return 0;
    if (pos != NULL)
        *pos = bad;
    return CLARUS_E_ARG;
}

/* Brings a frame into the domain by the fixed rules of synth/synth.h. */
static void into_domain(const clarus_synth *s, const int32_t par[CLARUS_FRAME_N], frame_in *fr)
{
    static const uint8_t levels[] = {
        CLARUS_P_AV, CLARUS_P_AH, CLARUS_P_AF, CLARUS_P_AB, CLARUS_P_A1F, CLARUS_P_A2F, CLARUS_P_A3F, CLARUS_P_A4F,
        CLARUS_P_A5F, CLARUS_P_A6F, CLARUS_P_A7F, CLARUS_P_A8F
    };
    int32_t *p = fr->p;

    memcpy(p, par, sizeof fr->p);
    if (p[CLARUS_P_UI] < 0)
        p[CLARUS_P_UI] = 0;                                /* [guard] */
    if (p[CLARUS_P_F0] < 0)
        p[CLARUS_P_F0] = 0;                                /* [guard] */
    else if (p[CLARUS_P_F0] != 0)
        p[CLARUS_P_F0] = clampi(p[CLARUS_P_F0], 20, 10000);
    p[CLARUS_P_OQ] = clampi(p[CLARUS_P_OQ], 0, 100);
    p[CLARUS_P_DI] = clampi(p[CLARUS_P_DI], 0, 100);
    if (p[CLARUS_P_TL] < 0)
        p[CLARUS_P_TL] = 0;                                /* [guard] */
    p[CLARUS_P_FL] = s->total > FL_LAST_TOTAL ? 0 : clampi(p[CLARUS_P_FL], 0, 32767);
    for (size_t i = 0; i < CLARUS_COUNT(levels); i++)
        p[levels[i]] = clampi(p[levels[i]], -LEVEL_MAX, LEVEL_MAX);
    fr->AV = p[CLARUS_P_AV];
    fr->AH = p[CLARUS_P_AH];
    fr->AF = p[CLARUS_P_AF];
    fr->updated = false;
}

/* ---- 4.4: setting up the filters for a frame ------------------------------------------------- */

static void sect_lookup(const clarus_synth *s, sect *x)
{
    x->f = clampi(x->f, 10, 5000);
    x->bw = clampi(x->bw, 10, 4000);
    x->r = clarus_synth_decay(s->rate, x->bw);
    x->c = clarus_synth_cos(s->rate, x->f);
}

/* Step 2: a pole and its zero. */
static void pair_setup(const clarus_synth *s, sect *pole, sect *zero)
{
    if (pole->f == zero->f && pole->bw == zero->bw) {
        pole->alive = zero->alive = 0;
    } else {
        pole->alive = zero->alive = s->KC;
        sect_lookup(s, pole);
        sect_lookup(s, zero);
    }
}

/* Step 5: the coefficients of a section that is alive, and its ramp. */
static void sect_coefficients(sect *x)
{
    clarus_synth_abc n = clarus_synth_res(x->r, x->c);

    x->k[0] = n.A;
    x->k[1] = x->B = n.B;
    x->k[2] = x->C = n.C;
    if (!PLANT(3) && x->pf != 0 && (x->f != x->pf || x->bw != x->pbw)) {
        int32_t dB = int16(asr(n.B - x->oB, 2));
        int32_t dC = int16(asr(n.C - x->oC, 2));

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

/* Convert resonator-form coefficients to antiresonator coefficients in place. When A is 0
   substitute 1 instead of dividing by zero. */
static void zero_form(int32_t k[3])
{
    int32_t A = k[0] != 0 ? k[0] : 1;
    int32_t b = int16(-8 * k[1] / A);
    int32_t c = int16(-4 * k[2] / A);

    k[0] = int16(16 - b - c);
    k[1] = b;
    k[2] = c;
}

static void filters_setup(clarus_synth *s, const frame_in *fr)
{
    static const uint8_t fpos[8] = { CLARUS_P_F1, CLARUS_P_F2, CLARUS_P_F3, CLARUS_P_F4, CLARUS_P_F5, CLARUS_P_F6, CLARUS_P_F7, CLARUS_P_F8 };
    static const uint8_t bpos[8] = { CLARUS_P_B1, CLARUS_P_B2, CLARUS_P_B3, CLARUS_P_B4, CLARUS_P_B5, CLARUS_P_B6, CLARUS_P_B7, CLARUS_P_B8 };
    const int32_t *p = fr->p;
    const int NF = s->cfg.NF;
    int32_t base;

    /* 1. working values, as they stand */
    s->np.f = p[CLARUS_P_FNP];  s->np.bw = p[CLARUS_P_BNP];
    s->nz.f = p[CLARUS_P_FNZ];  s->nz.bw = p[CLARUS_P_BNZ];
    s->tp.f = p[CLARUS_P_FTP];  s->tp.bw = p[CLARUS_P_BTP];
    s->tz.f = p[CLARUS_P_FTZ];  s->tz.bw = p[CLARUS_P_BTZ];
    for (int k = 0; k < 8; k++) {
        s->cas[k].f = s->par[k].f = p[fpos[k]];
        s->cas[k].bw = p[bpos[k]];
        s->par[k].bw = p[CLARUS_P_B1F + k];
        s->akf[k] = p[CLARUS_P_A1F + k];
    }

    /* 2. the nasal and the tracheal pair, only while the cascade is awake */
    if (s->KC > 0) {
        pair_setup(s, &s->np, &s->nz);
        pair_setup(s, &s->tp, &s->tz);
    }

    /* 3. cascade formants */
    for (int k = 0; k < NF; k++) {
        s->cas[k].alive = s->KC;
        sect_lookup(s, &s->cas[k]);
    }

    /* 4. parallel formants */
    for (int k = 0; k < NF; k++) {
        sect *x = &s->par[k];
        if (s->KP > 0) {
            if (s->akf[k] != 0)
                x->alive = s->KP;
            x->c = s->cas[k].c;
            x->bw = clampi(x->bw, 10, 4000);
            x->r = clarus_synth_decay(s->rate, x->bw);
        } else {
            x->alive = 0;
        }
    }

    /* 5. coefficients and ramps */
    if (s->np.alive != 0) sect_coefficients(&s->np);
    if (s->nz.alive != 0) sect_coefficients(&s->nz);
    if (s->tp.alive != 0) sect_coefficients(&s->tp);
    if (s->tz.alive != 0) sect_coefficients(&s->tz);
    for (int k = 0; k < NF; k++)
        if (s->cas[k].alive != 0)
            sect_coefficients(&s->cas[k]);

    /* 6. frication gains (5.3) */
    base = fr->AF + s->cfg.G0 + s->cfg.GF;
    if (p[CLARUS_P_AB] != 0)
        s->g_AB = int16(q15(-4, clarus_synth_lin(base + p[CLARUS_P_AB])));
    for (int k = 0; k < NF; k++) {
        sect *x = &s->par[k];
        if (x->alive == 0)
            continue;
        if (s->akf[k] != 0) {
            clarus_synth_abc n = clarus_synth_res(x->r, x->c);
            int32_t sign = (k % 2 == 0 || PLANT(5)) ? 4 : -4;       /* P1, P3, ... add; P2, P4, ... subtract */
            int32_t g = int16(q15(sign, clarus_synth_lin(base + s->akf[k])));

            x->k[0] = int16(q15(n.A, g));
            x->k[1] = n.B;
            x->k[2] = n.C;
        } else {
            /* ringing down: no input, and B and C without the clearing of low bits */
            x->k[0] = 0;
            x->k[1] = int16(asr(x->r * x->c, 15));
            x->k[2] = int16(asr(-(x->r * x->r), 15));
            if (PLANT(7)) {
                x->k[1] = even(x->k[1]);
                x->k[2] = mult4(x->k[2]);
            }
        }
    }

    /* 7. the two zeros in antiresonator form */
    if (s->KC > 0) {
        sect *z[2] = { &s->nz, &s->tz };
        for (int i = 0; i < 2; i++) {
            if (z[i]->alive == 0)
                continue;
            zero_form(z[i]->k);
            for (int j = 0; j < 3 && z[i]->ramp != 0; j++)
                zero_form(z[i]->rk[j]);
        }
    }
}

/* ---- 4.7: end-of-frame bookkeeping ----------------------------------------------------------- */

static void sect_frame_end(sect *x)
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

static void frame_end(clarus_synth *s)
{
    if (PLANT(8) && s->KC <= 0)                 /* the nasal memory does not survive dormancy */
        s->np.m1 = s->np.m2 = s->nz.m1 = s->nz.m2 = 0;
    sect_frame_end(&s->np);
    sect_frame_end(&s->nz);
    sect_frame_end(&s->tp);
    sect_frame_end(&s->tz);
    for (int k = 0; k < 8; k++) {
        sect_frame_end(&s->cas[k]);
        if (s->par[k].alive == 0)
            s->par[k].m1 = s->par[k].m2 = 0;
    }
}

/* ---- 4.2, 4.3: running a section over a block ------------------------------------------------ */

static inline int32_t res_step(const int32_t k[3], int32_t y1, int32_t y2, int32_t x)
{
    if (PLANT(14))                              /* one product, rounded once */
        return (int32_t)(((int64_t)k[2] * y2 + 2 * (int64_t)k[1] * y1 + 4 * (int64_t)k[0] * x) >> 15);
    return clarus_add32w(clarus_add32w(q15(k[2], y2), clarus_mul32w(2, q15(k[1], y1))),
                      clarus_mul32w(4, q15(k[0], x)));
}

static void resonate(sect *x, int32_t *S, int n)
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
    if (PLANT(15))                              /* summed before the shift */
        return asr(clarus_add32w(clarus_add32w(clarus_mul32w(k[0], x), clarus_mul32w(k[1], x1)), clarus_mul32w(k[2], x2)), 4);
    return clarus_add32w(clarus_add32w(asr(clarus_mul32w(k[0], x), 4), asr(clarus_mul32w(k[1], x1), 4)),
                      asr(clarus_mul32w(k[2], x2), 4));
}

static void antiresonate(sect *z, int32_t *S, int n)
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

/* ---- 3.8: the tilt filter -------------------------------------------------------------------- */

/*
 * One run of the tilt filter over S[start .. start+count), in place. Before a run that starts
 * inside the block the two samples in front of it are overwritten with the filter's memory
 * (seeding); a run over nothing copies the newer memory value over the older (empty stretch).
 */
static void tilt_run(clarus_synth *s, int start, int count)
{
    sect *t = &s->tilt;
    int32_t y1 = t->m1, y2 = t->m2;

    if (!PLANT(2)) {
        if (start >= 1)
            s->S[start - 1] = y1;
        if (start >= 2)
            s->S[start - 2] = y2;
    }
    if (count == 0) {
        if (!PLANT(1))
            t->m2 = y1;
        return;
    }
    for (int i = start; i < start + count; i++) {
        int32_t y = res_step(t->k, y1, y2, s->S[i]);
        y2 = y1;
        y1 = y;
        s->S[i] = y;
    }
    t->m1 = y1;
    t->m2 = y2;
}

/* ---- 3.5: the glottal pulse ------------------------------------------------------------------ */

/* Samples first .. first+count of the open phase of a pulse of length L and amplitude a. */
static void pulse(const clarus_synth *s, int32_t *dst, int32_t first, int32_t count, int32_t L, int32_t a)
{
    int32_t slope;

    if (a == 0) {
        memset(dst, 0, (size_t)count * sizeof *dst);
        return;
    }
    slope = clarus_synth_qdiv(clarus_mul32w(3, a), 4 * s->cfg.SR);
    for (int32_t i = 0; i < count; i++) {
        int32_t tau = clarus_synth_qdiv(first + i, L);
        dst[i] = q15(slope, clarus_mul32w(16, q15(tau, 21845 - tau)));
    }
}

/* ---- 3.7: flutter ---------------------------------------------------------------------------- */

static int32_t table_sine(int32_t phi)
{
    int k = phi <= 8192 ? 0 : phi <= 16384 ? 1 : phi <= 24576 ? 2 : 3;
    int32_t u = phi - 8192 * k;
    int32_t j = 50 * u / 32768;
    int32_t w = (k == 0 || k == 2) ? clarus_synth_flutter_sine[j] : clarus_synth_flutter_sine[50 - j];

    return k < 2 ? w : -w;
}

static void flutter(clarus_synth *s, int32_t FL)
{
    const int32_t SR = s->cfg.SR;
    int32_t sum = 0, f0;

    for (int m = 0; m < 3; m++) {
        /* total is at most 821,217 here (into_domain), so the product fits in 31 bits */
        int64_t turn = clarus_smod64((int64_t)clarus_synth_flutter_rate[m] * s->total, SR);
        sum += table_sine(clarus_synth_qdiv((int32_t)turn, SR));
    }
    f0 = s->f0 + q15(FL, q15(sum, s->f0));
    s->f0 = f0 < 1 ? 1 : f0;
}

/* ---- 3.4: the source update ------------------------------------------------------------------ */

static void source_update(clarus_synth *s, const frame_in *fr)
{
    const int32_t *p = fr->p;
    int32_t tl;

    /* 1. flutter */
    if (p[CLARUS_P_FL] != 0 && !PLANT(11))
        flutter(s, p[CLARUS_P_FL]);

    /* 2. the pulse amplitude (5.1) */
    if (s->oq > 0) {
        int32_t v = fr->AV + s->cfg.GV + s->cfg.G0;
        s->amp_base = v > 0 ? asr(clarus_mul32w(clarus_synth_lin(v), 591), 5) : 0;
    }

    /* 3. the diplophonia switch */
    if (!s->dip_on && s->di > 0 && !PLANT(10)) {
        s->dip_on = true;
        s->dip_alt = false;
    } else if (s->dip_on && s->di == 0) {
        s->dip_on = false;
        s->dip_alt = false;
    }

    /* 4. */
    if (s->dip_on) {
        s->dip_shift = (int32_t)clarus_sdiv64((int64_t)s->di * s->cfg.SR * (100 - s->oq), (int64_t)1000 * s->f0);
        s->amp_alt = s->di < 100 ? clarus_mul32w(s->amp_base, 100 - s->di) / 100 : 0;
    } else {
        s->amp = s->amp_base;
    }

    /* 5. tilt: switched here and nowhere else; its memory is kept either way */
    tl = p[CLARUS_P_TL] > CLARUS_SYNTH_TILT_MAX ? CLARUS_SYNTH_TILT_MAX : p[CLARUS_P_TL];
    if (tl != 0) {
        s->tilt_on = true;
        s->tilt.k[0] = clarus_synth_tilt[s->rate][tl][0];
        s->tilt.k[1] = clarus_synth_tilt[s->rate][tl][1];
        s->tilt.k[2] = clarus_synth_tilt[s->rate][tl][2];
    } else {
        s->tilt_on = false;
        if (PLANT(9))
            s->tilt.m1 = s->tilt.m2 = 0;
    }
}

/* ---- 3.2: the voicing source for one block --------------------------------------------------- */

static void source_block(clarus_synth *s, frame_in *fr, int n)
{
    int w = 0, k;

    /* (a) what is left of a period that began earlier */
    k = s->pend_lead < n - w ? s->pend_lead : n - w;
    if (k > 0) {
        memset(s->S + w, 0, (size_t)k * sizeof s->S[0]);
        memset(s->tag + w, TAG_CLOSED, (size_t)k);
        s->pend_lead -= k;
        w += k;
    }
    k = s->pend_open < n - w ? s->pend_open : n - w;
    if (k > 0) {
        pulse(s, s->S + w, s->pend_len - s->pend_open, k, s->pend_len, s->pend_amp);
        memset(s->tag + w, TAG_OPEN, (size_t)k);
        s->pend_open -= k;
        w += k;
    }
    k = s->pend_closed < n - w ? s->pend_closed : n - w;
    if (k > 0) {
        memset(s->S + w, 0, (size_t)k * sizeof s->S[0]);
        memset(s->tag + w, TAG_CLOSED, (size_t)k);
        s->pend_closed -= k;
        w += k;
    }

    /* (b) */
    if (w > 0 && s->tilt_on)
        tilt_run(s, 0, w);

    /* (c) a period boundary lies at w */
    if (w < n) {
        if (s->f0 != 0 && fr->AV != 0) {
            int at = w;

            if (!fr->updated) {
                source_update(s, fr);
                fr->updated = true;
            }
            /* The loop ends: the working pitch is 20 to 10,000 from the frame, moved by flutter by
               no more than six tenths of a hertz down and four up, so a period is at least 7,996
               thousandths of a sample; the phase error stays in 0..999, so P is at least 7
               (tests/unit/t_synth_prims.c walks the grid). */
            while (at < n) {
                clarus_synth_period per = clarus_synth_period_at(s->cfg.SR, s->f0, s->oq, s->phase);
                int32_t lead = 0, open = per.Lo, closed, amp;

                /* 3.6 */
                if (s->dip_on) {
                    if (s->dip_alt) {
                        s->amp = s->amp_alt;
                        lead = s->dip_shift;
                    } else {
                        s->amp = s->amp_base;
                    }
                    s->dip_alt = !s->dip_alt;
                }
                amp = s->amp;
                /* Clamp transition piece bounds defensively against negative/overflow durations. */
                if (open > per.P) open = per.P;
                if (open < 0) open = 0;
                if (lead > per.P - open) lead = per.P - open;
                closed = per.P - open - lead;

                k = lead < n - at ? lead : n - at;
                memset(s->S + at, 0, (size_t)k * sizeof s->S[0]);
                memset(s->tag + at, TAG_CLOSED, (size_t)k);
                s->pend_lead = lead - k;
                at += k;

                k = open < n - at ? open : n - at;
                pulse(s, s->S + at, 0, k, open, amp);
                memset(s->tag + at, TAG_OPEN, (size_t)k);
                s->pend_open = open - k;
                s->pend_len = open;
                s->pend_amp = amp;
                at += k;

                k = closed < n - at ? closed : n - at;
                memset(s->S + at, 0, (size_t)k * sizeof s->S[0]);
                memset(s->tag + at, TAG_CLOSED, (size_t)k);
                s->pend_closed = closed - k;
                at += k;

                s->phase = per.phase;
            }
        } else {
            memset(s->S + w, 0, (size_t)(n - w) * sizeof s->S[0]);
            memset(s->tag + w, fr->AH != 0 ? TAG_OPEN : TAG_CLOSED, (size_t)(n - w));
            s->phase = 0;
        }
    }

    /* (d) also over nothing */
    if (s->tilt_on)
        tilt_run(s, w, n - w);
}

/* ---- 3.9, 3.10: noise ------------------------------------------------------------------------ */

/* n draws into v[], each multiplied by 16; halved first where the source is closed, if the frame
   has voicing. */
static void noise_block(uint32_t *state, const frame_in *fr, const uint8_t *tag, int32_t *v, int n)
{
    uint32_t st = *state;

    for (int i = 0; i < n; i++) {
        int32_t x = clarus_synth_noise(&st);

        if (fr->AV != 0 && tag[i] == TAG_CLOSED && !PLANT(4))
            x = asr(x, 1);
        v[i] = 16 * x;
    }
    *state = st;
}

/* ---- 4.5, 4.6: the two branches -------------------------------------------------------------- */

static void cascade_block(clarus_synth *s, const frame_in *fr, int n, int32_t block_ms)
{
    int32_t *S = s->S;

    if (fr->AH != 0) {
        noise_block(&s->noise_h, fr, s->tag, s->e, n);
        for (int i = 0; i < n; i++)
            S[i] = clarus_add32w(S[i], q15(s->g_H, s->e[i]));
    }
    if (s->np.alive != 0) resonate(&s->np, S, n);
    if (s->nz.alive != 0) antiresonate(&s->nz, S, n);
    if (s->tp.alive != 0) resonate(&s->tp, S, n);
    if (s->tz.alive != 0) antiresonate(&s->tz, S, n);
    for (int k = s->cfg.NF - 1; k >= 0; k--)
        if (s->cas[k].alive != 0)
            resonate(&s->cas[k], S, n);
    if (fr->AV == 0 && fr->AH == 0) {
        s->KC -= PLANT(12) ? 5 : block_ms;
        if (s->KC < 0)
            s->KC = 0;
    }
}

static void parallel_block(clarus_synth *s, const frame_in *fr, int n, int32_t block_ms)
{
    int32_t *S = s->S, *e = s->e;

    if (fr->AF != 0) {
        noise_block(&s->noise_f, fr, s->tag, e, n);
        if (fr->p[CLARUS_P_AB] != 0)
            for (int i = 0; i < n; i++)
                S[i] = clarus_add32w(S[i], q15(s->g_AB, e[i]));
    }
    for (int k = 0; k < s->cfg.NF; k++) {
        sect *x = &s->par[k];
        int32_t y1, y2;
        bool driven = fr->AF != 0 && s->akf[k] != 0;

        if (x->alive == 0)
            continue;
        y1 = x->m1;
        y2 = x->m2;
        for (int i = 0; i < n; i++) {
            int32_t y = res_step(x->k, y1, y2, driven ? e[i] : 0);
            y2 = y1;
            y1 = y;
            S[i] = clarus_add32w(S[i], y);
        }
        x->m1 = y1;
        x->m2 = y2;
        if (s->akf[k] == 0) {
            x->alive -= block_ms;
            if (x->alive < 0)
                x->alive = 0;
        }
    }
    if (fr->AF == 0) {
        s->KP -= block_ms;
        if (s->KP < 0)
            s->KP = 0;
    }
}

/* ---- 2.3: one frame -------------------------------------------------------------------------- */

int clarus_synth_frame(clarus_synth *s, const int32_t par[CLARUS_FRAME_N], int32_t *out, size_t cap)
{
    frame_in fr;
    int64_t product;
    int32_t N, left;

    if (s == NULL || par == NULL)
        return CLARUS_E_ARG;                               /* [guard] */
    if (!s->open)
        return CLARUS_E_STATE;                             /* [guard] */
    product = (int64_t)(par[CLARUS_P_UI] < 0 ? 0 : par[CLARUS_P_UI]) * (int64_t)s->cfg.time_scale * (int64_t)s->cfg.SR;
    if (product > INT32_MAX)
        return CLARUS_E_ARG;                               /* [guard] */
    N = (int32_t)clarus_sdiv64(product, 100000);
    if (cap < (size_t)N || (N > 0 && out == NULL))
        return CLARUS_E_LIMIT;                             /* [guard] */

    /* 1, 2: the frame's own values; the timers */
    into_domain(s, par, &fr);
    if (fr.AV != 0 || fr.AH != 0)
        s->KC = 20;
    if (fr.AF != 0)
        s->KP = 20;

    /* 3 */
    filters_setup(s, &fr);

    /* 4 */
    s->f0 = fr.p[CLARUS_P_F0];
    s->oq = fr.p[CLARUS_P_OQ];
    s->di = fr.p[CLARUS_P_DI];
    s->g_H = fr.AH != 0 ? int16(q15(12800, clarus_synth_lin(s->cfg.G0 + s->cfg.GH + fr.AH))) : 0;

    /* 5: blocks of at most 200 */
    for (left = N; left > 0; ) {
        int n = left < CLARUS_SYNTH_BLOCK ? (int)left : CLARUS_SYNTH_BLOCK;
        int32_t block_ms = 1000 * n / s->cfg.SR;

        if (s->KC <= 0 && s->KP <= 0 && s->pend_lead + s->pend_open + s->pend_closed == 0) {
            memset(out, 0, (size_t)n * sizeof *out);            /* inactive: nothing else happens */
        } else {
            source_block(s, &fr, n);
            if (s->cfg.OS == 0 && s->KC > 0)
                cascade_block(s, &fr, n, block_ms);
            if (s->cfg.OS == 0 && s->KP > 0)
                parallel_block(s, &fr, n, block_ms);
            /* 5.4 */
            for (int i = 0; i < n; i++) {
                int32_t o = asr(s->S[i], 4);
                if (s->volume != 100) {
                    o = clarus_mul32w(o, s->volume);
                    o = PLANT(16) ? (int32_t)(o / 100 - (o % 100 < 0)) : o / 100;
                }
                out[i] = o;
            }
        }
        out += n;
        left -= n;
    }

    /* 6 */
    s->total += N;
    frame_end(s);
    return (int)N;
}
