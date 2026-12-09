/*
 * resample/resample.c -- output sample-rate converter (contract in resample/resample.h).
 *
 * Output sample j of a converter to rate R falls at input time tau_j = j * 11025 / R, in input
 * samples. It is a weighted sum of the CLARUS_RESAMPLE_TAPS input samples ending at floor(tau_j): the
 * kernel is centred CLARUS_RESAMPLE_DELAY samples before tau_j, so tap i of the window (i = 0 the
 * oldest) lies at distance x = i - 95 - f from the centre, f being the fractional part of tau_j.
 * The weight is the sinc of the cut-off (98 per cent of the input's Nyquist frequency) times a
 * Kaiser window of beta 8 over |x| <= 96, normalised to sum to exactly 2^24 (the central tap
 * takes the rounding residue). Output j is written once tau_j < n, which gives exactly
 * ceil(n * R / 11025) samples after n inputs. Input before the first sample is zero.
 *
 * The window half-width is 96 samples, so the oldest tap sits at x = -95 - f and the newest at
 * 96 - f, and the Kaiser argument is x / 96.
 */
#include <stdlib.h>
#include <string.h>

#include "resample/resample.h"

enum {
    WBITS = 24,                         /* weights are integers scaled by 2^WBITS                  */
    CHUNK = 1024,                       /* inputs taken at a time                                  */
    HIST  = CLARUS_RESAMPLE_TAPS - 1       /* inputs kept from one push to the next                   */
};

/* ---- weights, in strictly ordered double arithmetic and no libm ------------------------------ */

#define PI 3.14159265358979323846

/* floor of a double of moderate size, by integer conversion (exact for |x| < 2^62). */
static double dfloor(double x)
{
    int64_t i = (int64_t)x;
    double d = (double)i;
    return d > x ? d - 1.0 : d;
}

/* sin(pi * y) for any y of moderate size: reduced to r in [-1/2, 1/2], then a Taylor series of a
   fixed number of terms in z = pi * r (|z| <= pi / 2; the twelfth term is below 1e-17). */
static double sinpi(double y)
{
    double r = y - 2.0 * dfloor(y * 0.5 + 0.5);        /* -1 .. 1  */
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

/* Square root by a fixed number of Newton steps (s in [0, 1]). */
static double dsqrt(double s)
{
    if (s <= 0.0)
        return 0.0;
    double g = 1.0;
    for (int k = 0; k < 64; k++)
        g = 0.5 * (g + s / g);
    return g;
}

/* Modified Bessel function I0 by its series, a fixed 40 terms (t <= 8: the last is below 1e-30). */
static double bessel_i0(double t)
{
    double q = 0.25 * t * t, term = 1.0, sum = 1.0;
    for (int m = 1; m <= 40; m++) {
        term = term * q / (double)(m * m);
        sum = sum + term;
    }
    return sum;
}

/* Round to nearest, half up. */
static int64_t dround(double x) { return (int64_t)dfloor(x + 0.5); }

/* The CLARUS_RESAMPLE_TAPS weights of phase f = num / den (0 <= num < den). */
static void make_row(int32_t *w, int32_t num, int32_t den)
{
    double raw[CLARUS_RESAMPLE_TAPS], sum = 0.0, f = (double)num / (double)den;
    double i0b = bessel_i0(8.0);
    for (int i = 0; i < CLARUS_RESAMPLE_TAPS; i++) {
        double x = (double)(i - 95) - f;
        double u = x / 96.0;
        double win = bessel_i0(8.0 * dsqrt(1.0 - u * u)) / i0b;
        double s;
        if (x == 0.0)
            s = 0.98;
        else
            s = sinpi(0.98 * x) / (PI * x);
        raw[i] = s * win;
        sum = sum + raw[i];
    }
    int64_t total = 0;
    int centre = 0;
    for (int i = 0; i < CLARUS_RESAMPLE_TAPS; i++) {
        w[i] = (int32_t)dround(raw[i] / sum * (double)(1 << WBITS));
        total += w[i];
        if (raw[i] > raw[centre])
            centre = i;
    }
    w[centre] += (int32_t)((1 << WBITS) - total);
}

/* ---- the converter ---------------------------------------------------------------------------- */

struct clarus_resample {
    int32_t   rate;
    int32_t   den;          /* R / gcd(R, 11025): the exact phase count if <= CLARUS_RESAMPLE_PHASES  */
    int32_t   nphase;       /* rows possible: min(den, CLARUS_RESAMPLE_PHASES)                        */
    int32_t **rows;         /* nphase pointers, a row computed on first use                        */
    int64_t   n;            /* inputs pushed since create, reset or flush                          */
    int64_t   m;            /* outputs written, == count(n)                                        */
    int32_t   hist[HIST];   /* the last HIST inputs before n (zeros before the start)              */
};

static int32_t gcd32(int32_t a, int32_t b)
{
    while (b) { int32_t t = a % b; a = b; b = t; }
    return a;
}

int clarus_resample_create(clarus_resample **out, int32_t out_rate, bool wideband)
{
    if (out == NULL || out_rate <= CLARUS_RESAMPLE_IN_RATE || out_rate > 48000)
        return CLARUS_E_ARG;
    if (wideband)
        return CLARUS_E_NOSYS;     /* [LAST: wideband] the companion and the mixer are not built */
    clarus_resample *r = calloc(1, sizeof *r);
    if (r == NULL)
        return CLARUS_E_NOMEM;
    r->rate = out_rate;
    r->den = out_rate / gcd32(out_rate, CLARUS_RESAMPLE_IN_RATE);
    r->nphase = r->den < CLARUS_RESAMPLE_PHASES ? r->den : CLARUS_RESAMPLE_PHASES;
    r->rows = calloc((size_t)r->nphase, sizeof *r->rows);
    if (r->rows == NULL) {
        free(r);
        return CLARUS_E_NOMEM;
    }
    *out = r;
    return 0;
}

void clarus_resample_destroy(clarus_resample *r)
{
    if (r == NULL)
        return;
    for (int32_t i = 0; i < r->nphase; i++)
        free(r->rows[i]);
    free(r->rows);
    free(r);
}

void clarus_resample_reset(clarus_resample *r)
{
    r->n = r->m = 0;
    memset(r->hist, 0, sizeof r->hist);
}

size_t clarus_resample_bound(const clarus_resample *r, size_t n)
{
    return (size_t)clarus_resample_count((int64_t)n, r->rate) + 1;
}

size_t clarus_resample_flush_bound(const clarus_resample *r)
{
    return (size_t)clarus_resample_count(CLARUS_RESAMPLE_TAPS, r->rate) + 1;
}

/* The row of the phase `p` (0 <= p < den) of an output position, computed on first use. A rate
   with more phases than rows rounds the phase down to one of nphase equal steps. */
static const int32_t *row_for(clarus_resample *r, int64_t p)
{
    int32_t idx = r->den <= CLARUS_RESAMPLE_PHASES ? (int32_t)p
                                                : (int32_t)(p * CLARUS_RESAMPLE_PHASES / r->den);
    if (r->rows[idx] == NULL) {
        int32_t *w = malloc(sizeof(int32_t) * CLARUS_RESAMPLE_TAPS);
        if (w == NULL)
            return NULL;
        make_row(w, idx, r->nphase);
        r->rows[idx] = w;
    }
    return r->rows[idx];
}

static int16_t clip16(int64_t acc)
{
    int64_t v = (acc + ((int64_t)1 << (WBITS - 1))) >> WBITS;
    return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
}

/* One chunk: n <= CHUNK inputs; writes outputs, returns their number or a negative error. */
static int chunk(clarus_resample *r, const int32_t *in, size_t n, int16_t *out)
{
    int32_t buf[HIST + CHUNK];
    memcpy(buf, r->hist, sizeof r->hist);
    memcpy(buf + HIST, in, n * sizeof *in);
    /* buf[k] is input number base + k, base = N - HIST */
    int64_t N = r->n, end = N + (int64_t)n, j = r->m, got = 0;
    for (;; j++, got++) {
        int64_t tn = j * CLARUS_RESAMPLE_IN_RATE;          /* tau_j = tn / R */
        int64_t fl = tn / r->rate;
        if (fl >= end)
            break;
        const int32_t *w = row_for(r, tn % r->rate * r->den / r->rate);
        if (w == NULL)
            return CLARUS_E_NOMEM;
        const int32_t *src = buf + (fl - (CLARUS_RESAMPLE_TAPS - 1) - (N - HIST));
        int64_t acc = 0;
        for (int i = 0; i < CLARUS_RESAMPLE_TAPS; i++)
            acc += (int64_t)w[i] * src[i];
        out[got] = clip16(acc);
    }
    memcpy(r->hist, buf + n, sizeof r->hist);
    r->n = end;
    r->m = j;
    return (int)got;
}

int clarus_resample_push(clarus_resample *r, const int32_t *in, size_t n, const int32_t *wide,
                      int16_t *out, size_t cap)
{
    if (r == NULL || (in == NULL && n > 0) || wide != NULL)
        return CLARUS_E_ARG;
    if (cap < clarus_resample_bound(r, n))
        return CLARUS_E_LIMIT;
    size_t done = 0;
    int total = 0;
    while (done < n) {
        size_t k = n - done < CHUNK ? n - done : CHUNK;
        int w = chunk(r, in + done, k, out + total);
        if (w < 0)
            return w;
        total += w;
        done += k;
    }
    return total;
}

int clarus_resample_flush(clarus_resample *r, int16_t *out, size_t cap)
{
    static const int32_t zeros[CLARUS_RESAMPLE_TAPS];
    if (cap < clarus_resample_flush_bound(r))
        return CLARUS_E_LIMIT;
    int w = chunk(r, zeros, CLARUS_RESAMPLE_TAPS, out);
    if (w < 0)
        return w;
    clarus_resample_reset(r);
    return w;
}

int64_t clarus_resample_map(const clarus_resample *r, int64_t pos)
{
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
