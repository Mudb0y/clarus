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
 * No libm calls; all weights use fixed-order IEEE-754 double arithmetic matching resample.h.
 * Layer 1.
 */
#include <stdlib.h>
#include <string.h>

#include "resample/resample.h"

enum {
    WBITS       = 24,
    CHUNK       = 1024,
    WIDE_JOIN   = 384,                  /* 2 * CLARUS_RESAMPLE_TAPS at 22,050 Hz                  */
    WIDE_HIST   = WIDE_JOIN - 1,
    /* round(10^(14/20) / 16 * 2^24): +14 dB on 1/16-count companion units, in Q24 */
    TOP_Q24_16  = 5255329
};

/* ---- weights, in strictly ordered double arithmetic and no libm ------------------------------ */

#define PI 3.14159265358979323846

static double dfloor(double x)
{
    int64_t i = (int64_t)x;
    double d = (double)i;
    return d > x ? d - 1.0 : d;
}

static double sinpi(double y)
{
    double r = y - 2.0 * dfloor(y * 0.5 + 0.5);
    if (r > 0.5)
        r = 1.0 - r;
    else if (r < -0.5)
        r = -1.0 - r;
    double z = PI * r, z2 = z * z, term = z, sum = z;
    for (int k = 1; k <= 12; k++) {
        term = term * (-z2) / (double)((2 * k) * (2 * k + 1));
        sum = sum + term;
    }
    return sum;
}

static double dsqrt(double s)
{
    if (s <= 0.0)
        return 0.0;
    double g = 1.0;
    for (int k = 0; k < 64; k++)
        g = 0.5 * (g + s / g);
    return g;
}

static double bessel_i0(double t)
{
    double q = 0.25 * t * t, term = 1.0, sum = 1.0;
    for (int m = 1; m <= 40; m++) {
        term = term * q / (double)(m * m);
        sum = sum + term;
    }
    return sum;
}

static int64_t dround(double x) { return (int64_t)dfloor(x + 0.5); }

/*
 * Computes `taps` weights (half = taps / 2) for phase f = num / den (0 <= num < den) and
 * normalised cutoff `cutoff` (cycles per input sample, e.g. 0.98 for upsampling or
 * 0.98 * out_rate / in_rate for downsampling), scaled to sum to 2^WBITS.
 */
static void make_row_cfg(int32_t *w, int32_t num, int32_t den, int taps, int half, double cutoff)
{
    double raw[WIDE_JOIN], sum = 0.0, f = (double)num / (double)den;
    double i0b = bessel_i0(8.0);
    for (int i = 0; i < taps; i++) {
        double x = (double)(i - (half - 1)) - f;
        double u = x / (double)half;
        double arg = 1.0 - u * u;
        double win = bessel_i0(8.0 * (arg > 0.0 ? dsqrt(arg) : 0.0)) / i0b;
        double s = x == 0.0 ? cutoff : sinpi(cutoff * x) / (PI * x);
        raw[i] = s * win;
        sum = sum + raw[i];
    }
    int64_t total = 0;
    int centre = 0;
    for (int i = 0; i < taps; i++) {
        w[i] = (int32_t)dround(raw[i] / sum * (double)(1 << WBITS));
        total += w[i];
        if (raw[i] > raw[centre])
            centre = i;
    }
    w[centre] += (int32_t)((1 << WBITS) - total);
}

static void make_row(int32_t *w, int32_t num, int32_t den)
{
    make_row_cfg(w, num, den, CLARUS_RESAMPLE_TAPS, CLARUS_RESAMPLE_DELAY, 0.98);
}

/* ---- generic polyphase stage (11025->R, 22050->R>22050, or 22050->R<22050) --------------------- */

typedef struct res_stage {
    int32_t   in_rate, rate, taps, half, hist_len;
    int32_t   den, nphase;
    double    cutoff;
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
    s->cutoff = out_rate >= in_rate ? 0.98 : 0.98 * (double)out_rate / (double)in_rate;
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
        if (s->rows[i] == NULL)
            return CLARUS_E_NOMEM;
        make_row_cfg(s->rows[i], i, s->nphase, s->taps, s->half, s->cutoff);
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
                                                   : (int32_t)(p * CLARUS_RESAMPLE_PHASES / s->den);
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
        int64_t fl = tn / s->rate;
        if (fl >= end)
            break;
        const int32_t *w = stage_row(s, tn % s->rate * s->den / s->rate);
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

    make_row(r->w2[0], 0, 2);
    make_row(r->w2[1], 1, 2);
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
        make_row(w, p, np);
        for (int i = 0; i < CLARUS_RESAMPLE_TAPS; i++)
            for (int b = 0; b < 4; b++)
                h = (h ^ (((uint32_t)w[i] >> (8 * b)) & 0xffu)) * 16777619u;
    }
    return h;
}
