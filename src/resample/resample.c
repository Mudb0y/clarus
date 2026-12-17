/*
 * resample/resample.c -- output sample-rate converter and wideband mixer (contract in resample/resample.h).
 *
 * Narrowband (> 11,025 Hz): converts 11,025 Hz input to out_rate using a 192-tap Kaiser-windowed
 * sinc kernel (beta = 8, cutoff 98% of Nyquist).
 *
 * Wideband (eciWideband && out_rate > 11,025 Hz): mixes the raised 11,025 Hz primary stream and
 * the high-frequency component (> ~5.4 kHz, +14 dB) of the 22,050 Hz companion stream into a
 * 22,050 Hz stream using the 192-tap converter kernel at both delay (192 samples) and half-band
 * low-pass filter, then runs a second converter pass from 22,050 Hz to out_rate when out_rate != 22050.
 *
 * The weights are computed in fixed point (base/fixed.h): no floating point anywhere.
 * Layer 1.
 */
#include <stdlib.h>
#include <string.h>

#include "base/fixed.h"
#include "base/scratch.h"
#include "resample/resample.h"

enum {
    WBITS       = 24,
    CHUNK       = 1024,
    WIDE_JOIN   = 384,                  /* 2 * CLARUS_RESAMPLE_TAPS at 22,050 Hz                  */
    WIDE_HIST   = WIDE_JOIN - 1,
    /* round(10^(14/20) / 16 * 2^24): +14 dB on 1/16-count companion units, in Q24 */
    TOP_Q24_16  = 5255329
};

/* ---- weights, in fixed point ----------------------------------------------------------------- */

/* The Kaiser window's I0, in Q54: I0(t) = sum over m of (t^2 / 4)^m / (m!)^2, for t^2 / 4 = qn / qd,
   which the callers know exactly. Q54 holds I0(8) = 427.56..., the largest the window needs. */
static clarus_u128 bessel_i0_q54(uint64_t qn, uint64_t qd)
{
    clarus_u128 term = clarus_u128_of((uint64_t)1 << 54), sum = term;

    for (uint64_t m = 1; term.lo || term.hi; m++) {
        term = clarus_u128_divmod(clarus_u128_mul(term, qn), clarus_u128_of(qd * m * m), NULL);
        sum = clarus_u128_add(sum, term);
    }
    return sum;
}

/* 1 / pi, Q62 */
#define INV_PI_Q62 UINT64_C(1467945251641000613)

/*
 * Computes `taps` weights (half = taps / 2) for phase f = num / den (0 <= num < den) and normalised
 * cutoff cn / cd (cycles per input sample: 49/50 for upsampling, 49 out / (50 in) for downsampling),
 * scaled to sum to 2^WBITS.
 *
 * Tap i sits at x = (i - (half - 1)) - f = X / den. Its weight is the sinc sin(pi c x) / (pi x)
 * times the Kaiser window (beta = 8) I0(8 sqrt(1 - u^2)) / I0(8), u = x / half. The window needs
 * only (8 sqrt(1 - u^2))^2 / 4 = 16 (A^2 - X^2) / A^2 with A = den half, which is exact. Everything
 * is in fixed point (base/fixed.h); the weights are then rounded to the nearest 2^-WBITS of the
 * sum, halves up. raw is room for `taps` unrounded weights.
 */
static void make_row_with(int32_t *w, int32_t num, int32_t den, int taps, int half, int64_t cn,
                          int64_t cd, int64_t *raw)
{
    clarus_u128 sum = clarus_u128_of(0);
    clarus_u128 i0b = bessel_i0_q54(16, 1);
    uint64_t A = (uint64_t)den * (uint64_t)half;

    for (int i = 0; i < taps; i++) {
        int64_t X = (int64_t)(i - (half - 1)) * den - num;
        uint64_t aX = X < 0 ? (uint64_t)-X : (uint64_t)X;
        int64_t s, win;

        /* the sinc, Q62 */
        if (X == 0) {
            s = (int64_t)clarus_u128_divmod(clarus_u128_shl(clarus_u128_of((uint64_t)cn), 62),
                                            clarus_u128_of((uint64_t)cd), NULL).lo;
        } else {
            int64_t sn = clarus_fx_sinpi(cn * X, cd * den);
            uint64_t mag = sn < 0 ? (uint64_t)-sn : (uint64_t)sn;
            /* sin / pi, then times den / X */
            uint64_t over_pi = clarus_u128_shr(clarus_u128_add(clarus_u128_mul64(mag, INV_PI_Q62),
                                                               clarus_u128_of((uint64_t)1 << 61)), 62).lo;
            uint64_t v = clarus_u128_divmod(clarus_u128_mul64(over_pi, (uint64_t)den),
                                            clarus_u128_of(aX), NULL).lo;
            s = ((sn < 0) != (X < 0)) ? -(int64_t)v : (int64_t)v;
        }

        /* the window, Q62 */
        if (aX >= A) {
            win = (int64_t)clarus_u128_divmod(clarus_u128_shl(clarus_u128_of((uint64_t)1 << 54), 62),
                                              i0b, NULL).lo;
        } else {
            clarus_u128 i0 = bessel_i0_q54(16 * (A * A - aX * aX), A * A);
            win = (int64_t)clarus_u128_divmod(clarus_u128_shl(i0, 62), i0b, NULL).lo;
        }

        /* s win, Q62, rounded to nearest */
        {
            uint64_t ms = s < 0 ? (uint64_t)-s : (uint64_t)s;
            uint64_t p = clarus_u128_shr(clarus_u128_add(clarus_u128_mul64(ms, (uint64_t)win),
                                                         clarus_u128_of((uint64_t)1 << 61)), 62).lo;
            raw[i] = s < 0 ? -(int64_t)p : (int64_t)p;
        }
        sum = clarus_u128_add(sum, clarus_s128_of(raw[i]));
    }
    int64_t total = 0;
    int centre = 0;
    for (int i = 0; i < taps; i++) {
        /* round(raw 2^WBITS / sum), the sum positive */
        w[i] = (int32_t)clarus_s128_div_round(clarus_u128_shl(clarus_s128_of(raw[i]), WBITS), sum);
        total += w[i];
        if (raw[i] > raw[centre])
            centre = i;
    }
    w[centre] += (int32_t)((1 << WBITS) - total);
}

/* make_row_with's unrounded weights, on the scratch stack (base/scratch.h). */
struct row_tmp {
    int64_t raw[WIDE_JOIN];
};

/* make_row_with, its room taken from the scratch stack: 0, or CLARUS_E_NOMEM. */
static int make_row_cfg(int32_t *w, int32_t num, int32_t den, int taps, int half, int64_t cn,
                        int64_t cd)
{
    size_t mark = clarus_scratch_mark();
    struct row_tmp *t = CLARUS_SCRATCH_NEW(struct row_tmp, 1);

    if (t != NULL)
        make_row_with(w, num, den, taps, half, cn, cd, t->raw);
    clarus_scratch_release(mark);
    return t != NULL ? 0 : CLARUS_E_NOMEM;
}

static int make_row(int32_t *w, int32_t num, int32_t den)
{
    return make_row_cfg(w, num, den, CLARUS_RESAMPLE_TAPS, CLARUS_RESAMPLE_DELAY, 49, 50);
}

/* ---- generic polyphase stage (11025->R, 22050->R>22050, or 22050->R<22050) --------------------- */

typedef struct res_stage {
    int32_t   in_rate, rate, taps, half, hist_len;
    int32_t   den, nphase;
    int64_t   cutoff_num, cutoff_den;   /* the normalised cutoff, a fraction                  */
    int32_t **rows;
    int64_t   n, m;
    int32_t  *hist;
    int32_t  *work;                     /* hist_len + CHUNK samples (heap, keeps stack small) */
} res_stage;

static int32_t gcd32(int32_t a, int32_t b)
{
    while (b) { int32_t t = a % b; a = b; b = t; }
    return a;
}

static int stage_init(res_stage *s, int32_t in_rate, int32_t out_rate, int taps)
{
    s->in_rate = in_rate;
    s->rate = out_rate;
    s->taps = taps;
    s->half = taps / 2;
    s->hist_len = taps - 1;
    /* 0.98, or 0.98 out / in when converting down */
    s->cutoff_num = out_rate >= in_rate ? 49 : 49 * (int64_t)out_rate;
    s->cutoff_den = out_rate >= in_rate ? 50 : 50 * (int64_t)in_rate;
    s->den = out_rate / gcd32(out_rate, in_rate);
    s->nphase = s->den < CLARUS_RESAMPLE_PHASES ? s->den : CLARUS_RESAMPLE_PHASES;
    s->rows = calloc((size_t)s->nphase, sizeof *s->rows);
    s->hist = calloc((size_t)s->hist_len, sizeof *s->hist);
    s->work = malloc((size_t)(s->hist_len + CHUNK) * sizeof *s->work);
    if (s->rows == NULL || s->hist == NULL || s->work == NULL)
        return CLARUS_E_NOMEM;
    /* Every phase is reached within a second of output, so every row is made now, while the rate
       is being set, rather than inside the first utterance that reaches it. */
    for (int32_t i = 0; i < s->nphase; i++) {
        s->rows[i] = malloc((size_t)s->taps * sizeof *s->rows[i]);
        if (s->rows[i] == NULL ||
            make_row_cfg(s->rows[i], i, s->nphase, s->taps, s->half, s->cutoff_num, s->cutoff_den) != 0)
            return CLARUS_E_NOMEM;
    }
    return 0;
}

static void stage_fini(res_stage *s)
{
    if (s->rows != NULL)
        for (int32_t i = 0; i < s->nphase; i++)
            free(s->rows[i]);
    free(s->rows);
    free(s->hist);
    free(s->work);
    memset(s, 0, sizeof *s);
}

static void stage_reset(res_stage *s)
{
    s->n = s->m = 0;
    if (s->hist != NULL)
        memset(s->hist, 0, (size_t)s->hist_len * sizeof *s->hist);
}

static const int32_t *stage_row(const res_stage *s, int64_t p)
{
    int32_t idx = s->den <= CLARUS_RESAMPLE_PHASES ? (int32_t)p
                                                   : (int32_t)clarus_sdiv64(p * CLARUS_RESAMPLE_PHASES, s->den);
    return s->rows[idx];
}

static int16_t clip16(int64_t acc)
{
    int64_t v = (acc + ((int64_t)1 << (WBITS - 1))) >> WBITS;
    return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
}

static int32_t clamp32_q24(int64_t acc)
{
    int64_t v = (acc + ((int64_t)1 << (WBITS - 1))) >> WBITS;
    return v > INT32_MAX ? INT32_MAX : v < INT32_MIN ? INT32_MIN : (int32_t)v;
}

static int stage_chunk(res_stage *s, const int32_t *in, size_t n, int16_t *out)
{
    int32_t *buf = s->work;
    memcpy(buf, s->hist, (size_t)s->hist_len * sizeof *s->hist);
    memcpy(buf + s->hist_len, in, n * sizeof *in);
    int64_t N = s->n, end = N + (int64_t)n, j = s->m, got = 0;
    for (;; j++, got++) {
        int64_t tn = j * s->in_rate;
        int64_t fl = clarus_sdiv64(tn, s->rate);
        if (fl >= end)
            break;
        /* tn - fl rate is tn % rate, the remainder of the division just made */
        const int32_t *w = stage_row(s, clarus_sdiv64((tn - fl * s->rate) * s->den, s->rate));
        const int32_t *src = buf + (fl - s->hist_len - (N - s->hist_len));
        int64_t acc = 0;
        for (int i = 0; i < s->taps; i++)
            acc += (int64_t)w[i] * src[i];
        out[got] = clip16(acc);
    }
    memcpy(s->hist, buf + n, (size_t)s->hist_len * sizeof *s->hist);
    s->n = end;
    s->m = j;
    return (int)got;
}

static int stage_push(res_stage *s, const int32_t *in, size_t n, int16_t *out)
{
    size_t done = 0;
    int total = 0;
    while (done < n) {
        size_t k = n - done < CHUNK ? n - done : CHUNK;
        int w = stage_chunk(s, in + done, k, out + total);
        if (w < 0)
            return w;
        total += w;
        done += k;
    }
    return total;
}

/* ---- converter state ------------------------------------------------------------------------- */

struct clarus_resample {
    int32_t   rate;
    bool      wideband;
    res_stage st;                       /* narrowband (11025->R) or wideband stage 2 (22050->R!=22050) */
    int32_t   tail2;                    /* stage-2 flush tail at 22,050 Hz when wideband                */

    /* Wideband stage-1 mixer state (used when wideband == true) */
    int32_t   w2[2][CLARUS_RESAMPLE_TAPS];
    int32_t   lp22[WIDE_JOIN];
    int32_t  *hist11, *hist22;
    int32_t  *work11, *work22, *mix;
};

int clarus_resample_create(clarus_resample **out, int32_t out_rate, bool wideband)
{
    if (out == NULL || out_rate <= CLARUS_RESAMPLE_IN_RATE || out_rate > 48000)
        return CLARUS_E_ARG;
    clarus_resample *r = calloc(1, sizeof *r);
    if (r == NULL)
        return CLARUS_E_NOMEM;
    r->rate = out_rate;
    r->wideband = wideband;

    if (!wideband) {
        if (stage_init(&r->st, CLARUS_RESAMPLE_IN_RATE, out_rate, CLARUS_RESAMPLE_TAPS) != 0) {
            clarus_resample_destroy(r);
            return CLARUS_E_NOMEM;
        }
        *out = r;
        return 0;
    }

    if (make_row(r->w2[0], 0, 2) != 0 || make_row(r->w2[1], 1, 2) != 0) {
        clarus_resample_destroy(r);
        return CLARUS_E_NOMEM;
    }
    for (int i = 0; i < CLARUS_RESAMPLE_TAPS; i++) {
        r->lp22[2 * i] = r->w2[1][i];
        r->lp22[2 * i + 1] = r->w2[0][i];
    }
    r->hist11 = calloc(CLARUS_RESAMPLE_TAPS - 1, sizeof *r->hist11);
    r->hist22 = calloc(WIDE_HIST, sizeof *r->hist22);
    r->work11 = malloc((CLARUS_RESAMPLE_TAPS - 1 + CHUNK) * sizeof *r->work11);
    r->work22 = malloc((WIDE_HIST + 2 * CHUNK) * sizeof *r->work22);
    r->mix = malloc((2 * CHUNK) * sizeof *r->mix);
    if (r->hist11 == NULL || r->hist22 == NULL || r->work11 == NULL || r->work22 == NULL || r->mix == NULL) {
        clarus_resample_destroy(r);
        return CLARUS_E_NOMEM;
    }
    if (out_rate == CLARUS_RESAMPLE_WIDE_RATE) {
        r->tail2 = 0;
    } else if (out_rate > CLARUS_RESAMPLE_WIDE_RATE) {
        r->tail2 = CLARUS_RESAMPLE_TAPS;
        if (stage_init(&r->st, CLARUS_RESAMPLE_WIDE_RATE, out_rate, r->tail2) != 0) {
            clarus_resample_destroy(r);
            return CLARUS_E_NOMEM;
        }
    } else {
        int32_t half2 = (int32_t)((96 * CLARUS_RESAMPLE_WIDE_RATE + out_rate - 1) / out_rate);
        r->tail2 = 2 * half2;
        if (stage_init(&r->st, CLARUS_RESAMPLE_WIDE_RATE, out_rate, r->tail2) != 0) {
            clarus_resample_destroy(r);
            return CLARUS_E_NOMEM;
        }
    }
    *out = r;
    return 0;
}

void clarus_resample_destroy(clarus_resample *r)
{
    if (r == NULL)
        return;
    stage_fini(&r->st);
    free(r->hist11);
    free(r->hist22);
    free(r->work11);
    free(r->work22);
    free(r->mix);
    free(r);
}

void clarus_resample_reset(clarus_resample *r)
{
    stage_reset(&r->st);
    if (r->hist11 != NULL)
        memset(r->hist11, 0, (CLARUS_RESAMPLE_TAPS - 1) * sizeof *r->hist11);
    if (r->hist22 != NULL)
        memset(r->hist22, 0, WIDE_HIST * sizeof *r->hist22);
}

size_t clarus_resample_bound(const clarus_resample *r, size_t n)
{
    if (r->wideband)
        return (size_t)clarus_resample_count_wide(2 * (int64_t)n, r->rate) + 1;
    return (size_t)clarus_resample_count((int64_t)n, r->rate) + 1;
}

size_t clarus_resample_flush_bound(const clarus_resample *r)
{
    if (r->wideband)
        return (size_t)clarus_resample_count_wide((int64_t)WIDE_JOIN + r->tail2, r->rate) + 1;
    return (size_t)clarus_resample_count(CLARUS_RESAMPLE_TAPS, r->rate) + 1;
}

/* Mix one chunk of k <= CHUNK 11,025 Hz inputs and 2*k companion samples into 2*k 22,050 Hz outputs. */
static int wide_chunk(clarus_resample *r, const int32_t *in, const int32_t *wide, size_t k, int16_t *out)
{
    enum { H1 = CLARUS_RESAMPLE_TAPS - 1 };
    int32_t *b1 = r->work11, *b2 = r->work22;

    memcpy(b1, r->hist11, H1 * sizeof *b1);
    memcpy(b1 + H1, in, k * sizeof *in);
    memcpy(b2, r->hist22, WIDE_HIST * sizeof *b2);
    memcpy(b2 + WIDE_HIST, wide, 2 * k * sizeof *wide);

    for (size_t i = 0; i < k; i++) {
        const int32_t *s1 = b1 + i;
        for (int p = 0; p < 2; p++) {
            const int32_t *s2 = b2 + 2 * i + p;
            int64_t acc11 = 0, lp = 0;
            for (int t = 0; t < CLARUS_RESAMPLE_TAPS; t++)
                acc11 += (int64_t)r->w2[p][t] * s1[t];
            for (int u = 0; u < WIDE_JOIN; u++)
                lp += (int64_t)r->lp22[u] * s2[u];
            int64_t low_q4 = (lp + ((int64_t)1 << 24)) >> 25;
            int64_t high_q4 = (int64_t)s2[H1] - low_q4;
            int64_t mix_q24 = acc11 + (int64_t)TOP_Q24_16 * high_q4;

            if (r->rate == CLARUS_RESAMPLE_WIDE_RATE)
                out[2 * i + (size_t)p] = clip16(mix_q24);
            else
                r->mix[2 * i + (size_t)p] = clamp32_q24(mix_q24);
        }
    }
    memcpy(r->hist11, b1 + k, H1 * sizeof *r->hist11);
    memcpy(r->hist22, b2 + 2 * k, WIDE_HIST * sizeof *r->hist22);

    if (r->rate == CLARUS_RESAMPLE_WIDE_RATE)
        return (int)(2 * k);
    return stage_push(&r->st, r->mix, 2 * k, out);
}

int clarus_resample_push(clarus_resample *r, const int32_t *in, size_t n, const int32_t *wide,
                         int16_t *out, size_t cap)
{
    if (r == NULL || (in == NULL && n > 0))
        return CLARUS_E_ARG;
    if (!r->wideband && wide != NULL)
        return CLARUS_E_ARG;
    if (r->wideband && wide == NULL && n > 0)
        return CLARUS_E_ARG;
    if (cap < clarus_resample_bound(r, n))
        return CLARUS_E_LIMIT;

    if (!r->wideband)
        return stage_push(&r->st, in, n, out);

    size_t done = 0;
    int total = 0;
    while (done < n) {
        size_t k = n - done < CHUNK ? n - done : CHUNK;
        int w = wide_chunk(r, in + done, wide + 2 * done, k, out + total);
        if (w < 0)
            return w;
        total += w;
        done += k;
    }
    return total;
}

int clarus_resample_flush(clarus_resample *r, int16_t *out, size_t cap)
{
    static const int32_t zeros[WIDE_JOIN];

    if (r == NULL)
        return CLARUS_E_ARG;
    if (cap < clarus_resample_flush_bound(r))
        return CLARUS_E_LIMIT;

    int total = 0;
    if (!r->wideband) {
        total = stage_push(&r->st, zeros, CLARUS_RESAMPLE_TAPS, out);
    } else {
        int w1 = wide_chunk(r, zeros, zeros, CLARUS_RESAMPLE_TAPS, out);
        if (w1 < 0)
            return w1;
        total = w1;
        if (r->rate != CLARUS_RESAMPLE_WIDE_RATE) {
            int w2 = stage_push(&r->st, zeros, (size_t)r->tail2, out + total);
            if (w2 < 0)
                return w2;
            total += w2;
        }
    }
    if (total < 0)
        return total;
    clarus_resample_reset(r);
    return total;
}

int64_t clarus_resample_map(const clarus_resample *r, int64_t pos)
{
    if (r->wideband)
        return clarus_resample_count_wide(pos, r->rate);
    return clarus_resample_count(pos, r->rate);
}

uint32_t clarus_resample_weights_hash(int32_t out_rate)
{
    uint32_t h = 2166136261u;
    int32_t den = out_rate / gcd32(out_rate, CLARUS_RESAMPLE_IN_RATE);
    int32_t np = den < CLARUS_RESAMPLE_PHASES ? den : CLARUS_RESAMPLE_PHASES;
    int32_t w[CLARUS_RESAMPLE_TAPS];
    for (int32_t p = 0; p < np; p++) {
        if (make_row(w, p, np) != 0)
            return 0;                   /* no room on the scratch stack: there is no error value */
        for (int i = 0; i < CLARUS_RESAMPLE_TAPS; i++)
            for (int b = 0; b < 4; b++)
                h = (h ^ (((uint32_t)w[i] >> (8 * b)) & 0xffu)) * 16777619u;
    }
    return h;
}
