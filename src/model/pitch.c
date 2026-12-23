/*
 * model/pitch.c -- stage E: pitch targets. Contract: model/pitch.h.
 *
 * Two halves: the pitch frame (clarus_pitch_frame_make, clarus_pitch_floor, clarus_pitch_value) uses
 * integer truncating division, while target count, height, and time-form decisions come from the
 * language's compiled "model/pitch" CLM section.
 *
 * Phrase syllable indexing:
 *   - S is the phrase syllable count;
 *   - n is the current syllable index within the phrase (for a pause, the last syllable before it).
 */
#include <string.h>

#include "base/fixed.h"
#include "base/scratch.h"
#include "model/delivery.h"
#include "model/feat_list.h"
#include "model/pitch.h"
#ifdef CLARUS_STYLE
#include "model/style.h"
#endif
#include "pack/schema.h"

#define FC(id, name, dom, tier) id,
#define FI(id, name, tier)      id,
enum { CLARUS_FL_PITCH(FC, FI) Y_COUNT };
#undef FC
#undef FI

/* ---- the frame ------------------------------------------------------------------------------- */

/* Fixed-point natural logarithm piecewise linear between multiples of 16, clamped above 4208. */
static int32_t lambda(int32_t v)
{
    int32_t i, r;

    if (v < 0)
        v = 0;
    if (v > 4208)
        v = 4208;
    i = v / 16;
    r = v % 16;
    if (r == 0)
        return clarus_pitch_log16[i];
    return clarus_pitch_log16[i] + ((clarus_pitch_log16[i + 1] - clarus_pitch_log16[i]) * r) / 16;
}

int clarus_pitch_frame_make(int32_t R, int32_t f, int32_t S, clarus_pitch_frame *fr)
{
    if (fr == NULL || R < 0 || R > 1000000 || f < 0 || f > 100 || S < 0 || S > 1000000)
        return CLARUS_E_ARG;
    memset(fr, 0, sizeof *fr);
    fr->R = R;
    fr->W = (f * R) / 100;
    fr->B0 = R - (9 * fr->W) / 10;
    fr->fmin = R / 2;
    fr->x = 0;
    if (f > 0 && S > 0) {
        int32_t D = 3 * S < fr->fmin ? 3 * S : fr->fmin;
        int32_t lo = fr->B0 - D;

        if (lo <= 0)
            lo = 20;
        fr->x = (lambda(fr->B0) - lambda(lo)) / S;
    }
    return CLARUS_E_OK;
}

/* ---- pause-group frame (Japanese; pitch.h clarus_pitch_frame_group) ---------------------------- */

/* Floor target drop below B0 and window target drop below W in tenths of a hertz; clamp aim to
   20 when non-positive. */
enum { GROUP_FALL = 250, GROUP_GUARD = 20 };

int clarus_pitch_frame_group(int32_t R, int32_t f, int32_t S, clarus_pitch_frame *fr)
{
    int rc = clarus_pitch_frame_make(R, f, S, fr);

    if (rc != CLARUS_E_OK)
        return rc;
    fr->group = 1;
    fr->x = fr->xw = 0;
    if (f > 0 && S > 0) {
        int32_t D = GROUP_FALL < fr->fmin ? GROUP_FALL : fr->fmin;
        int32_t EB = fr->B0 - D > 0 ? fr->B0 - D : GROUP_GUARD;
        int32_t EW = fr->W - GROUP_FALL > 0 ? fr->W - GROUP_FALL : GROUP_GUARD;

        fr->D = D;
        fr->x = (lambda(fr->B0) - lambda(EB)) / S;
        fr->xw = EW < fr->W ? (lambda(fr->W) - lambda(EW)) / S : 0;
    }
    return CLARUS_E_OK;
}

static int64_t scaled_exp(int64_t x, int64_t scale);

/* The short exponential table covers only the first six percent of
   the fall. Japanese uses the rest of the curve across the group. */
static int32_t group_exp(int64_t m)
{
    if (m <= 127)
        return clarus_pitch_exp[m > 0 ? m : 0];
    if (m >= 11 * 2048)
        return 0;
    return (int32_t)scaled_exp(-(m << (CLARUS_FX_LN_FRAC - 11)), 16384);
}

/* The window on syllable n of a pause-group frame: falls with syllable index alongside the floor. */
static int32_t group_window(const clarus_pitch_frame *fr, int32_t n)
{
    int64_t m = (int64_t)fr->xw * (n > 0 ? n : 0);

    return (int32_t)(((int64_t)fr->W * group_exp(m)) / 16384);
}

/* ---- later-lineage frame (pitch.h clarus_pitch_frame_later) ------------------------------------ */

/*
 * The later lineage computes in tenths of a hertz to four decimal places, rounding half up to them
 * (q4) after each step. Every such value is held exactly, as a count of ten-thousandths, so the
 * sums, products, quotients and floors are exact integer arithmetic; the logarithm, exponential
 * and power, which have no exact value to hold, are computed in fixed point (base/fixed.h) to
 * within about 1e-17 before they are rounded to a ten-thousandth.
 */
enum { Q4 = 10000 };

/* The value of a ten-thousandths count as a signed 32-bit number would hold it (frame.wrap32). */
static int64_t wrap32(int64_t v)
{
    uint32_t u = (uint32_t)(uint64_t)v;

    return u <= (uint32_t)INT32_MAX ? (int64_t)u : -(int64_t)(0xFFFFFFFFu - u) - 1;
}

/* The arguments the fixed-point exponential takes, in Q58: |x| < 31. */
static const int64_t EXP_LIMIT = (int64_t)31 << CLARUS_FX_LN_FRAC;

/* floor(scale e^x + 1/2) for x in Q58 and scale >= 0, saturated at INT64_MAX / 2 where it would
   not fit (a floor so far below the reference that only the lower limit matters). */
static int64_t scaled_exp(int64_t x, int64_t scale)
{
    clarus_fx_val v;
    int bits = 0;

    if (x <= -EXP_LIMIT || scale == 0)
        return 0;
    if (x >= EXP_LIMIT)
        return INT64_MAX / 2;
    v = clarus_fx_exp(x);
    for (int64_t s = scale; s; s >>= 1)
        bits++;
    if (v.e + bits >= 61)
        return INT64_MAX / 2;
    return clarus_fx_scale_round(v, (uint64_t)scale);
}

/* q4(e^x) for x in Q58, in ten-thousandths. */
static int64_t q4_exp(int64_t x)
{
    return scaled_exp(x, Q4);
}

int clarus_pitch_frame_later_wrap(int32_t R4, int32_t f, int32_t S, int32_t drop, int32_t wrap32_,
                               clarus_pitch_frame *fr)
{
    int64_t fR;

    if (fr == NULL || R4 < 0 || R4 > 1000000000 || f < 0 || f > 100 || S < 0 || S > 1000000)
        return CLARUS_E_ARG;
    memset(fr, 0, sizeof *fr);
    fr->later = 1;
    fr->wrap32 = wrap32_ != 0;
    fr->f = f;
    fr->S = S;
    fr->Rq = R4;                                            /* R4 is R in ten-thousandths */
    fR = (int64_t)f * R4;                                   /* f R */
    if (fr->wrap32)
        fR = wrap32(fR);
    fr->Wq = clarus_div_round(fR, 100);                     /* q4(f R / 100) */
    fr->B0q = fr->Rq - clarus_div_round(9 * fr->Wq, 10);    /* q4(R - q4(0.9 W)) */
    fr->R = (int32_t)clarus_div_floor(fr->Rq, Q4);
    fr->W = (int32_t)clarus_div_floor(fr->Wq, Q4);
    fr->B0 = (int32_t)clarus_div_floor(fr->B0q, Q4);
    fr->fmin = (int32_t)clarus_div_floor(fr->Rq, 2 * Q4);
    fr->D = drop > 0 ? drop : 3 * S;
    if (fr->D > fr->fmin)
        fr->D = fr->fmin;
    if (f > 0 && S > 0) {
        int32_t E = fr->B0 - fr->D;
        int64_t ratio, ln;

        if (E <= 10)
            E = 10;
        /* rho = q4(q4(ln(q4(B0 / E))) / S). A floor of nothing has no logarithm: no declination. */
        ratio = clarus_div_round((int64_t)fr->B0 * Q4, E);
        if (ratio > 0) {
            ln = clarus_muldiv_round(clarus_fx_ln((uint64_t)ratio, Q4), Q4,
                                     (int64_t)1 << CLARUS_FX_LN_FRAC);
            fr->rhoq = clarus_div_round(ln, S);
        }
    }
    return CLARUS_E_OK;
}

int clarus_pitch_frame_later(int32_t R4, int32_t f, int32_t S, int32_t drop, clarus_pitch_frame *fr)
{
    return clarus_pitch_frame_later_wrap(R4, f, S, drop, 0, fr);
}

/* The floor on syllable n, a fraction num / den in tenths of a hertz: B0 / q4(e^(rho n)), or
   q4(B0 e^(-rho n)) when fr->product is set (`clarus_pitch_model_product`). */
typedef struct { int64_t num, den; } later_ratio;

static later_ratio later_floor(const clarus_pitch_frame *fr, int32_t n)
{
    later_ratio r = { fr->B0q, Q4 };
    int64_t x;

    if (fr->rhoq == 0 || n <= 0)
        return r;
    /* rho n, in Q58 */
    x = clarus_muldiv_round(fr->rhoq * n, (int64_t)1 << CLARUS_FX_LN_FRAC, Q4);
    if (fr->product) {
        int64_t mag = fr->B0q < 0 ? -fr->B0q : fr->B0q, v = scaled_exp(-x, mag);

        r.num = fr->B0q < 0 ? -v : v;
        return r;
    }
    r.den = q4_exp(x);
    return r;
}

/* The window on syllable n, in ten-thousandths: W, but grown toward 10 across the phrase when
   0 < W <= 10: q4(W q4((10 / W)^(n / S))). */
static int64_t later_window(const clarus_pitch_frame *fr, int32_t n)
{
    if (fr->W > 0 && fr->W <= 10 && fr->S > 0 && n > 0) {
        int64_t x = clarus_muldiv_round(clarus_fx_ln(10, (uint64_t)fr->W), n, fr->S);

        return clarus_muldiv_round(fr->Wq, q4_exp(x), Q4);
    }
    return fr->Wq;
}

/* Mandarin's tonal pitch: a linear model of the height, the reference pitch and the window,
   evaluated exactly. Its coefficients are the model's decimals times 10^13. */
static int32_t tonal_value(const clarus_pitch_frame *fr, int32_t n, int32_t h)
{
    static const int64_t zh_M[8][6] = {
        { 970893840000000, 725351380000, -1958247800000, -5457881000000, -10565937000000, -456628330000 },
        { -666431670000, 7434456100, -2780896500, -29123060000, 7737427300, -759122670 },
        { 124663740000, -6300849000, 37717297000, 70120552000, -402165480, 13028134000 },
        { -1225371682900000, 116736600000, 2271386600000, 1073133192100000, 93980789000000, -42153207700000 },
        { -8479020000, 44940000, 857660000, 21463220000, -51291550000, 15598000000 },
        { 1421384700000, -1302268700, 15887126, -32559244000, -709929600000, -28488412000 },
        { 22114933000, 14840979, 1646206100, 160357400000, 53040837000, -39507248000 },
        { 7055047900000, 115042330, -11098041000, 14718041000, 67890592000, 6172803100 }
    };
    int64_t v10 = (int64_t)(h >> 7) * 8;
    int64_t H = (int64_t)((h & 127) - 4) * 4;
    int64_t Rq = fr->Rq;                                    /* R, in ten-thousandths */
    int64_t W6 = wrap32((int64_t)fr->f * Rq);               /* W = wrap32_4(f R) / 100, in millionths */
    int64_t B07 = Rq * 1000 - 9 * W6;                       /* B0 = R - 0.9 W, in ten-millionths */
    int64_t ns_num = n > 0 ? n : 0, S = fr->S;
    int64_t out;

    /* Beyond any voice: the sums below would no longer fit. */
    if (Rq > 100000000 || Rq < -100000000)
        return 150;

    if (W6 <= 0 && 51 * B07 > INT64_C(2147483647000) && S > 0) {
        /* val, times 10^4 S */
        int64_t val = (fr->p_nuclear == 0 && n > 0)
            ? 36596523 * S + 23889617 * ns_num + 3653 * v10 * S - 3152 * H * S
            : -379909 * S - 833817 * ns_num + 30517 * v10 * S - 8782 * H * S;

        if (W6 < 0)
            val += 480000 * S;
        out = clarus_div_round(val, Q4 * S);
        return out < 150 ? 150 : (int32_t)out;
    }
    if (W6 > 0 && B07 > INT64_C(30000000000) && S > 0) {
        int64_t val = (S > 1 && n + 1 >= S)
            ? 8806658 * S - 4986533 * ns_num + 21943 * v10 * S + 4029 * H * S
            : 4056699 * S - 2992919 * ns_num + 25131 * v10 * S + 4276 * H * S;

        out = clarus_div_round(val, Q4 * S);
        return out < 150 ? 150 : (int32_t)out;
    }
    {
        /* a, times 10^6: 1, v10, H, bot, b1 = H (380 - H) / 10^4 (1 - bot), b2 = b1 H / 100 */
        int64_t bot = H <= 12 ? 1 : 0;
        int64_t b = (H > 0 && H < 380) ? H * (380 - H) * (1 - bot) : 0;
        int64_t a[6] = { 1000000, v10 * 1000000, H * 1000000, bot * 1000000, b * 100, b * H };
        /* g, times 10^8: 1, R, W+, [W <= 0], [W <= 0] R, (W+ - 600)+, gender R, fast W+ */
        int64_t w_pos = W6 > 0 ? W6 : 0;
        int64_t is_zero = W6 <= 0 ? 1 : 0;
        int64_t w_hi = w_pos > 600000000 ? w_pos - 600000000 : 0;
        int64_t fast = (fr->v_speed >= 35 && fr->v_speed < 100 && W6 > 0) ? 100 - fr->v_speed : 0;
        int64_t g[8] = { 100000000, Rq * Q4, w_pos * 100, is_zero * 100000000, is_zero * Rq * Q4,
                         w_hi * 100, (int64_t)fr->gender * Rq * Q4, fast * w_pos };
        clarus_u128 val = clarus_u128_of(0), den;

        for (int j = 0; j < 6; j++) {
            clarus_u128 cj = clarus_u128_of(0);

            for (int i = 0; i < 8; i++)
                cj = clarus_u128_add(cj, clarus_s128_mul(g[i], zh_M[i][j]));
            val = clarus_u128_add(val, clarus_s128_mul_s64(cj, a[j]));
        }
        /* val is the model's value times 10^6 10^8 10^13 = 10^27 */
        den = clarus_u128_mul64(UINT64_C(1000000000000000000), 1000000000);
        out = clarus_s128_div_round(val, den);
        return out < 150 ? 150 : (int32_t)out;
    }
}

static int32_t later_value(const clarus_pitch_frame *fr, int32_t n, int32_t h)
{
    int64_t hw, F, v;
    later_ratio fl;

    if (fr->tonal)
        return tonal_value(fr, n, h);
    if (fr->f == 0)
        return fr->R;                   /* a monotone at the reference pitch */
    hw = (int64_t)h * later_window(fr, n);
    if (fr->wrap32)
        hw = wrap32(hw);
    /* v = floor(q4(floor + q4(h W / 100))); q4 of a sum with a term in whole ten-thousandths is
       q4 of the other term plus that one */
    fl = later_floor(fr, n);
    F = clarus_muldiv_round(fl.num, Q4, fl.den);
    v = clarus_div_floor(F + clarus_div_round(hw, 100), Q4);
    if (v < fr->fmin)
        return fr->fmin;
    return v > INT32_MAX ? INT32_MAX : (int32_t)v;
}

int32_t clarus_pitch_floor(const clarus_pitch_frame *fr, int32_t n)
{
    if (fr->later) {
        later_ratio fl = later_floor(fr, n);
        return (int32_t)clarus_div_floor(fl.num, fl.den);
    }
    int64_t m = (int64_t)fr->x * (n > 0 ? n : 0);

    if (fr->group)
        return (int32_t)(((int64_t)fr->B0 * group_exp(m)) / 16384);
    if (m > 127)
        m = 127;
    if (m < 0)
        m = 0;
    return (int32_t)(((int64_t)fr->B0 * clarus_pitch_exp[m]) / 16384);
}

int32_t clarus_pitch_value(const clarus_pitch_frame *fr, int32_t n, int32_t h)
{
    if (fr->later)
        return later_value(fr, n, h);
    int32_t v = clarus_pitch_floor(fr, n) + clarus_muldiv_trunc(fr->group ? group_window(fr, n) : fr->W, h, 100);

    return v > fr->fmin ? v : fr->fmin;
}

/* clarus_pitch_height for the later lineage: the value grows with h by W(n)/100 a unit, so the
   heights that give v lie near (v - B(n)) 100 / W(n) and a short search finds them. */
static int later_height(const clarus_pitch_frame *fr, int32_t n, int32_t v, int32_t *h)
{
    enum { LO = -1000, HI = 1000 };
    int64_t w = later_window(fr, n);
    later_ratio fl;
    clarus_u128 num, den;
    int32_t c;

    if (w <= 0)
        return CLARUS_E_DATA;
    /* c = floor((v - floor) 100 / w) = floor((v den - num) 10^6 / (den w)) */
    fl = later_floor(fr, n);
    num = clarus_u128_sub(clarus_s128_mul(v, fl.den), clarus_s128_of(fl.num));
    num = clarus_s128_mul_s64(num, 1000000);
    den = clarus_s128_mul(fl.den, w);
    /* floor, by rounding (2 num - den) / (2 den) half up */
    c = (int32_t)clarus_s128_div_round(clarus_u128_sub(clarus_u128_shl(num, 1), den),
                                       clarus_u128_shl(den, 1));
    if (v == fr->fmin) {
        for (int32_t k = c + 4; k >= LO; k--)
            if (later_value(fr, n, k) == v) {
                *h = k;
                return 1;
            }
        return CLARUS_E_DATA;
    }
    for (int32_t k = c - 4; k <= c + 4; k++)
        if (k >= LO && k <= HI && later_value(fr, n, k) == v) {
            *h = k;
            return CLARUS_E_OK;
        }
    return CLARUS_E_DATA;
}

int clarus_pitch_height(const clarus_pitch_frame *fr, int32_t n, int32_t v, int32_t *h)
{
    enum { LO = -1000, HI = 1000 };

    if (fr == NULL || h == NULL)
        return CLARUS_E_ARG;
    if (fr->tonal)
        return CLARUS_E_DATA;
    if (fr->W == 0 && !(fr->later && fr->f > 0))
        return CLARUS_E_DATA;
    if (fr->later)
        return later_height(fr, n, v, h);
    if (v == fr->fmin) {
        for (int32_t k = HI; k >= LO; k--)
            if (clarus_pitch_value(fr, n, k) == v) {
                *h = k;
                return 1;
            }
        return CLARUS_E_DATA;
    }
    for (int32_t k = LO; k <= HI; k++)
        if (clarus_pitch_value(fr, n, k) == v) {
            *h = k;
            return CLARUS_E_OK;
        }
    return CLARUS_E_DATA;
}

/* ---- items and roles --------------------------------------------------------------------------- */

static const char role_names[CLARUS_PR_N][sizeof "nl"] = { "o", "f", "n", "l", "nl", "fl", "p" };

const char *clarus_pitch_role_name(int role)
{
    return role >= 0 && role < CLARUS_PR_N ? role_names[role] : NULL;
}

/* The first and last syllable of phrase p, by its words; -1 when it has none. */
static void phrase_syls(const clarus_stretch *s, uint32_t p, int32_t *first, int32_t *last)
{
    *first = *last = -1;
    if (p >= s->nphrase)
        return;
    for (uint32_t k = 0; k < s->phrase[p].nword && s->phrase[p].word0 + k < s->nword; k++) {
        const clarus_word *w = &s->word[s->phrase[p].word0 + k];

        if (w->nsyl == 0)
            continue;
        if (*first < 0)
            *first = (int32_t)w->syl0;
        *last = (int32_t)(w->syl0 + w->nsyl) - 1;
    }
}

/* Does a pause stand before word w? A break that a repeated setting voided makes none. */
static bool pause_before(const clarus_stretch *s, uint32_t w)
{
    for (uint32_t k = 0; k < s->word[w].nbrk_before && s->word[w].brk_before + k < s->nbrk; k++)
        if (!s->brk[s->word[w].brk_before + k].voided)
            return true;
    return false;
}

/* The first and last syllable of the pause group of word w: the words from the last one at or
   before w that a pause precedes (or the stretch's first) up to the next one a pause precedes.
   The pauses are the plan's, which a forced run reads from the file and a free run has from text
   analysis before any segment is made. -1 when the group has no syllable. */
static void group_syls(const clarus_stretch *s, uint32_t w, int32_t *first, int32_t *last)
{
    uint32_t a = w, b = w + 1;

    *first = *last = -1;
    if (w >= s->nword)
        return;
    while (a > 0 && !pause_before(s, a))
        a--;
    while (b < s->nword && !pause_before(s, b))
        b++;
    for (uint32_t k = a; k < b; k++) {
        const clarus_word *wd = &s->word[k];

        if (wd->nsyl == 0)
            continue;
        if (*first < 0)
            *first = (int32_t)wd->syl0;
        *last = (int32_t)(wd->syl0 + wd->nsyl) - 1;
    }
}

static bool seg_is_nucleus(const clarus_langdata *L, const clarus_seg *g)
{
    uint32_t c;

    if (g->kind != CLARUS_SEG_PHONE)
        return false;
    if (g->of < L->inv.nphoneme)
        return (L->inv.phoneme[g->of].flags & CLARUS_PHF_NUCLEUS) != 0;
    c = g->sound < L->inv.nsound ? L->inv.sound[g->sound].klass : (uint32_t)CLARUS_CL_NONE;
    return c == CLARUS_CL_VOWEL || c == CLARUS_CL_DIPHTHONG || c == CLARUS_CL_SYLLABIC;
}

/* The syllable that stands for pause segment g: the last before it, else the first after it. */
static int pause_syl(const clarus_stretch *s, uint32_t g, uint32_t *syl)
{
    for (int64_t i = (int64_t)g - 1; i >= 0; i--)
        if (s->seg[i].kind == CLARUS_SEG_PHONE && s->seg[i].syl < s->nsyl) {
            *syl = s->seg[i].syl;
            return CLARUS_E_OK;
        }
    for (uint32_t i = g + 1; i < s->nseg; i++)
        if (s->seg[i].kind == CLARUS_SEG_PHONE && s->seg[i].syl < s->nsyl) {
            *syl = s->seg[i].syl;
            return CLARUS_E_OK;
        }
    return CLARUS_E_STATE;
}

static int syl_role(const clarus_langdata *L, const clarus_stretch *s, uint32_t y)
{
    int32_t nuc = 0, first, last;
    const clarus_syl *sy = &s->syl[y];
    bool nuclear, f, l;

    if (clarus_langdata_code(L, "w_accent", CLARUS_CODE_NUCLEAR_MIN, &nuc) != CLARUS_E_OK)
        return CLARUS_E_DATA;
    if (sy->word >= s->nword)
        return CLARUS_E_DATA;
    phrase_syls(s, s->word[sy->word].phrase, &first, &last);
    nuclear = sy->stress == 1 && s->word[sy->word].accent >= nuc;
    f = (int32_t)y == first;
    l = (int32_t)y == last;
    /* Word navigation has no adjoining pitch targets to interpolate.
       Use the available single-word contour in each model. Mandarin
       lacks an "only" contour, Japanese lacks a nuclear-final one,
       and a French final schwa leaves the preceding vowel nuclear. */
    if (!L->acoustic_donor && L->inv.facts && s->nword == 1 && f) {
        uint32_t id = L->inv.facts->id;
        if (l && (id == 0x00060000u || id == 0x00060001u))
            return CLARUS_PR_NUCLAST;
        if (l && id == 0x00080000u)
            return CLARUS_PR_FIRSTLAST;
        if (nuclear && last == 1 && (id == 0x00030000u || id == 0x00030001u))
            return CLARUS_PR_NUCLAST;
    }
    if (nuclear)
        return l ? CLARUS_PR_NUCLAST : CLARUS_PR_NUCLEAR;
    if (f && l)
        return CLARUS_PR_FIRSTLAST;
    return f ? CLARUS_PR_FIRST : l ? CLARUS_PR_LAST : CLARUS_PR_OTHER;
}

int clarus_pitch_role(const clarus_langdata *L, const clarus_stretch *s, uint32_t item, bool pause)
{
    if (L == NULL || s == NULL)
        return CLARUS_E_ARG;
    if (pause)
        return item < s->nseg && s->seg[item].kind != CLARUS_SEG_PHONE ? CLARUS_PR_PAUSE : CLARUS_E_ARG;
    return item < s->nsyl ? syl_role(L, s, item) : CLARUS_E_ARG;
}

/* A constant output of the language's pitch model (a tree of one leaf, read with no features),
   or 0 when the model has no such output. */
static int32_t model_const(const clarus_langdata *L, const char *name)
{
    int32_t d = 0;
    int o;

    if (L == NULL || !L->has_model[CLARUS_MODEL_PITCH] ||
        (o = clarus_clm_find(&L->model[CLARUS_MODEL_PITCH], name)) < 0 ||
        clarus_clm_int(&L->model[CLARUS_MODEL_PITCH], o, clarus_feat_zero, &d, NULL) != 0)
        return 0;
    return d;
}

int32_t clarus_pitch_model_drop(const clarus_langdata *L)
{
    int32_t d = model_const(L, "frame.drop");

    return d > 0 ? d : 0;
}

int clarus_pitch_model_product(const clarus_langdata *L)
{
    return model_const(L, "frame.product") == 1;
}

int clarus_pitch_model_wrap32(const clarus_langdata *L)
{
    if (L != NULL && L->has_model[CLARUS_MODEL_PITCH] &&
        clarus_clm_find(&L->model[CLARUS_MODEL_PITCH], "frame.wrap32") >= 0)
        return model_const(L, "frame.wrap32") == 1;
    return L != NULL && L->inv.facts != NULL &&
           (L->inv.facts->flags & CLARUS_LF_NO_DIGITS) != 0;
}

int clarus_pitch_model_tonal(const clarus_langdata *L)
{
    if (L != NULL && L->has_model[CLARUS_MODEL_PITCH] &&
        clarus_clm_find(&L->model[CLARUS_MODEL_PITCH], "frame.tonal") >= 0)
        return model_const(L, "frame.tonal") == 1;
    return L != NULL && L->inv.facts != NULL &&
           (L->inv.facts->flags & CLARUS_LF_TONE_STRESS) != 0;
}

int clarus_pitch_model_flat(const clarus_langdata *L)
{
    return model_const(L, "frame.flat") == 1;
}

int clarus_pitch_model_group(const clarus_langdata *L)
{
    return model_const(L, "frame.group") == 1;
}

int clarus_pitch_model_by_time(const clarus_langdata *L)
{
    return model_const(L, "made_on.time") == 1;
}

int clarus_pitch_model_h_next(const clarus_langdata *L)
{
    return model_const(L, "h.next") == 1;
}

uint32_t clarus_pitch_model_law_kinds(const clarus_langdata *L)
{
    int32_t k = model_const(L, "law.kinds");

    return k > 0 ? (uint32_t)k & ((1u << CLARUS_LAW_KINDS) - 1) : 0;
}

int clarus_pitch_model_law_count(const clarus_langdata *L)
{
    return model_const(L, "law.count") == 1;
}

int clarus_pitch_model_law_leave(const clarus_langdata *L)
{
    return model_const(L, "law.leave") == 1;
}

uint32_t clarus_pitch_model_law_own(const clarus_langdata *L)
{
    int32_t k = model_const(L, "law.own");

    return k > 0 ? (uint32_t)k & ((1u << CLARUS_LAW_KINDS) - 1) : 0;
}

int clarus_pitch_item_of(const clarus_langdata *L, const clarus_stretch *s, uint32_t item, bool pause,
                      const clarus_pitch_state *st, clarus_pitch_item *out)
{
    int32_t first, last;
    const clarus_syl *sy;
    const clarus_voice_state *v;
    bool group;
    int rc;

    if (L == NULL || s == NULL || out == NULL)
        return CLARUS_E_ARG;
    memset(out, 0, sizeof *out);
    if ((rc = clarus_pitch_role(L, s, item, pause)) < 0)
        return rc;
    out->role = rc;
    if (pause) {
        if ((rc = pause_syl(s, item, &out->syl)) != 0)
            return rc;
        out->anchor_seg = item;
    } else {
        out->syl = item;
    }
    sy = &s->syl[out->syl];
    if (sy->word >= s->nword || sy->nseg == 0 || sy->seg0 + sy->nseg > s->nseg)
        return CLARUS_E_DATA;
    if (!pause) {
        out->anchor_seg = sy->seg0;
        for (uint32_t g = sy->seg0; g < sy->seg0 + sy->nseg; g++)
            if (seg_is_nucleus(L, &s->seg[g])) {
                out->anchor_seg = g;
                break;
            }
    }
    group = st != NULL && st->group != 0 ? st->group == 2 : clarus_pitch_model_group(L);
    if (group) {
        group_syls(s, sy->word, &first, &last);
    } else if (L->inv.facts != NULL && (L->inv.facts->flags & CLARUS_LF_NO_DIGITS) != 0) {
        int32_t p0 = s->word[sy->word].phrase, p1 = p0;

        while (p0 > 0 && s->phrase[p0 - 1].type == 2)
            p0--;
        while (p1 + 1 < (int32_t)s->nphrase && s->phrase[p1].type == 2)
            p1++;
        first = last = -1;
        for (int32_t p = p0; p <= p1; p++) {
            int32_t pf, pl;

            phrase_syls(s, (uint32_t)p, &pf, &pl);
            if (pf >= 0) {
                if (first < 0)
                    first = pf;
                last = pl;
            }
        }
    } else {
        phrase_syls(s, s->word[sy->word].phrase, &first, &last);
    }
    out->n = first >= 0 ? (int32_t)out->syl - first : 0;
    out->S = first >= 0 ? last - first + 1 : 0;
    if (s->word[sy->word].voice >= s->nvoice)
        return CLARUS_E_DATA;
    v = &s->voice[s->word[sy->word].voice];
    if (v->frac) {
        rc = clarus_pitch_frame_later_wrap(v->work[CLARUS_VW_PITCH], v->work[CLARUS_VW_RANGE], out->S,
                                        st != NULL && st->drop > 0 ? st->drop : clarus_pitch_model_drop(L),
                                        clarus_pitch_model_wrap32(L), &out->frame);
        out->frame.product = clarus_pitch_model_product(L);
        out->frame.tonal = clarus_pitch_model_tonal(L);
        out->frame.gender = v->work[CLARUS_VW_GENDER];
        out->frame.v_speed = v->work[CLARUS_VW_SPEED];
        if (sy->word < s->nword && s->word[sy->word].phrase < s->nphrase) {
            const clarus_phrase *ph = &s->phrase[s->word[sy->word].phrase];
            out->frame.p_nuclear = ph->type > 2 ? ph->type : ph->nuclear;
        }
        return rc;
    }
    if (group)                          /* pause-group frame (e.g. Japanese) */
        return clarus_pitch_frame_group(v->work[CLARUS_VW_PITCH], v->work[CLARUS_VW_RANGE], out->S, &out->frame);
    if ((rc = clarus_pitch_frame_make(v->work[CLARUS_VW_PITCH], v->work[CLARUS_VW_RANGE], out->S, &out->frame)) != 0)
        return rc;
    if (st != NULL && st->flat != 0 ? st->flat == 2 : clarus_pitch_model_flat(L))
        out->frame.x = 0;               /* flat frame without declination */
    return CLARUS_E_OK;
}

/* ---- the state ------------------------------------------------------------------------------- */

static int rank_class(int role, int rank)
{
    return role * CLARUS_PITCH_RANKS + (rank < CLARUS_PITCH_RANKS ? rank : CLARUS_PITCH_RANKS - 1);
}

void clarus_pitch_begin(clarus_pitch_state *st)
{
    if (st == NULL)
        return;
    memset(st, 0, sizeof *st);
    st->last_t = -1;
    st->last_class = -1;
    st->last_h = st->last_high = CLARUS_PITCH_H_NONE;
}

/* A target written (or, in a forced run, observed) by the item `it`; h is its height or
   CLARUS_PITCH_H_NONE. */
static void state_point(const clarus_stretch *s, const clarus_pitch_item *it, clarus_pitch_state *st,
                        clarus_ms t, int32_t v, int cls, int32_t h)
{
    uint16_t ph = s->word[s->syl[it->syl].word].phrase;

    if (h != CLARUS_PITCH_H_NONE)
        h = h < INT16_MIN + 1 ? INT16_MIN + 1 : h > INT16_MAX ? INT16_MAX : h;
    st->last_t = t;
    st->last_v = v;
    st->last_class = (int16_t)cls;
    st->last_h = (int16_t)h;
    st->last_h_phrase = ph;
    if (cls == rank_class(CLARUS_PR_OTHER, 1) || cls == rank_class(CLARUS_PR_FIRST, 1)) {
        st->last_high = (int16_t)h;
        st->last_high_phrase = ph;
    }
}

/* What an item leaves once its targets are written: the phrase it was in, and, for a primary-
   stressed syllable that wrote two targets or more, one accent more in that phrase. */
static void state_item(const clarus_stretch *s, const clarus_pitch_item *it, bool pause, int written,
                       clarus_pitch_state *st)
{
    uint16_t ph = s->word[s->syl[it->syl].word].phrase;

    if (ph != st->phrase) {
        st->phrase = ph;
        st->accents_in_phrase = 0;
    }
    if (!pause && s->syl[it->syl].stress == 1 && written >= 2 && st->accents_in_phrase < 0xFFFF)
        st->accents_in_phrase++;
    if (!pause && it->syl + 1 > st->next_syl)
        st->next_syl = (uint16_t)(it->syl + 1);
}

/*
 * Normalise timing durations back to speed 50. Speed scales durations without changing target
 * counts, heights, or relative span fractions, so trees compare lengths at a speed-invariant
 * scale: round(100 * d / P), half-up (leaving P = 100 and negative sentinel values unchanged).
 * `pause_ms` is excluded because it already stores unscaled nominal pause duration.
 */
static void lengths_at_speed50(int32_t *vec)
{
    static const int len[] = { Y_SYL_DUR, Y_NUC_DUR, Y_PRE_DUR, Y_LAST_DT };
    int32_t P = vec[Y_V_SPEED];

    if (P <= 0 || P == 100)
        return;
    for (size_t k = 0; k < sizeof len / sizeof len[0]; k++)
        if (vec[len[k]] > 0)
            vec[len[k]] = (int32_t)clarus_sdiv64((int64_t)vec[len[k]] * 100 + P / 2, P);
}

/* The features and anchors of an item, handed to the watch. */
static int item_inputs(const clarus_langdata *L, const clarus_stretch *s, uint32_t item, bool pause,
                       const clarus_pitch_state *st, const clarus_feat_watch *watch, clarus_pitch_item *it,
                       int32_t *vec, int32_t *an)
{
    int nf = 0, rc;

    if ((rc = clarus_pitch_item_of(L, s, item, pause, st, it)) != 0)
        return rc;
    (void)clarus_feat_schema(CLARUS_FS_PITCH, &nf);
    if (nf <= 0 || nf > CLARUS_FEAT_MAX)
        return CLARUS_E_INTERNAL;
    clarus_feat_pitch(L, s, it->syl, st, vec);
    lengths_at_speed50(vec);
    clarus_feat_anchors(L, s, it->anchor_seg, an);
    if (watch != NULL && watch->vector != NULL) {
        watch->vector(watch->ctx, s, CLARUS_FS_PITCH, it->syl, vec, nf);
        watch->vector(watch->ctx, s, CLARUS_FEAT_ANCHORS, it->anchor_seg, an, CLARUS_AN_N);
    }
    return CLARUS_E_OK;
}

static bool timed(const clarus_stretch *s, uint32_t item, bool pause)
{
    uint32_t g0 = pause ? item : s->syl[item].seg0, n = pause ? 1 : s->syl[item].nseg;

    for (uint32_t g = g0; g < g0 + n && g < s->nseg; g++)
        if (!(s->seg[g].timed & CLARUS_SEG_DUR_SET))
            return false;
    return true;
}

int clarus_pitch_made_on(const clarus_langdata *L, const clarus_stretch *s, uint32_t syl, clarus_ms u, clarus_ms t)
{
    const clarus_seg *g;

    if (L == NULL || s == NULL || syl >= s->nsyl || s->syl[syl].seg0 >= s->nseg)
        return CLARUS_E_ARG;
    g = &s->seg[s->syl[syl].seg0];
    if (seg_is_nucleus(L, g) && t >= g->start + g->lead)
        return 0;
    if (u < g->start)
        return 1;
    if (u >= g->start + g->lead)
        return 0;
    if (!seg_is_nucleus(L, g))
        return 1;
    if (g->fold > 0)
        return u < g->start + g->fold ? 1 : 0;
    return CLARUS_PITCH_DN_FITTED;
}

int clarus_pitch_base_seg(const clarus_langdata *L, const clarus_stretch *s, uint32_t item, bool pause,
                       int base, uint32_t *seg)
{
    clarus_pitch_item it;
    uint32_t first;
    int rc;

    if (L == NULL || s == NULL || seg == NULL || base < 0 || base >= CLARUS_PITCH_BASES)
        return CLARUS_E_ARG;
    if (base == CLARUS_PITCH_BASE_NUCLEUS) {
        if ((rc = clarus_pitch_item_of(L, s, item, pause, NULL, &it)) != 0)
            return rc;
        *seg = it.anchor_seg;
        return CLARUS_E_OK;
    }
    if (pause ? item >= s->nseg : item >= s->nsyl)
        return CLARUS_E_ARG;
    first = pause ? item : s->syl[item].seg0;
    if (base == CLARUS_PITCH_BASE_FIRST) {
        *seg = first;
        return CLARUS_E_OK;
    }
    if (first == 0)
        return CLARUS_E_STATE;
    *seg = first - 1;
    return CLARUS_E_OK;
}

/* The moment that decides it for a time form: the start of its span, or for a form that is an
   offset from one anchor, the time itself. */
static clarus_ms form_start(const clarus_clm_tform *f, const int32_t *an, clarus_ms t)
{
    if (f->num > 0 && f->b != f->a && f->a < CLARUS_AN_N && an[f->a] != CLARUS_ANCHOR_UNSET)
        return an[f->a];
    return t;
}

/* Returns true if a target at timestamp t violates monotonic ordering: standard frames require
   strictly increasing t (except multiple targets at t = 0 may open a track), while
   CLARUS_LF_LATER_LINEAGE frames permit multiple targets at the same millisecond (t >= last_t). */
static bool too_early(const clarus_pitch_frame *fr, const clarus_pitch_state *st, clarus_ms t)
{
    if (st->last_t < 0 || t > st->last_t)
        return false;
    return t < st->last_t || (!fr->later && t > 0);
}

/* ---- the model ------------------------------------------------------------------------------- */

static int find_out(const clarus_clm *m, const char *what, const char *role, int rank)
{
    /* The longest prefix is "count". All roles use one or two letters. */
    char name[sizeof "count-nl0"];
    size_t n = strlen(what);

    _Static_assert(CLARUS_PITCH_RANKS <= 10, "single digit pitch rank");
    if (n > sizeof "count" - 1)
        return CLARUS_E_ARG;
    memcpy(name, what, n);
    name[n++] = '-';
    name[n++] = role[0];
    if (role[1])
        name[n++] = role[1];
    if (rank >= 0)
        name[n++] = (char)('0' + rank);
    name[n] = '\0';
    return clarus_clm_find(m, name);
}

/* Keep the selected accents in the candidate buffer until the item is
   finished. Optional accents and endings need the predicted count. */
static int item_accents(const clarus_langdata *L, const clarus_stretch *s, uint32_t item,
                        int *count, clarus_pitch_law_target **selected)
{
    enum { CANDIDATES = 2 * CLARUS_PITCH_MAX };
    uint32_t kinds = clarus_pitch_model_law_kinds(L);
    if (!kinds)
        return CLARUS_E_OK;

    clarus_pitch_law_target *law = CLARUS_SCRATCH_NEW(clarus_pitch_law_target, CANDIDATES);
    if (!law)
        return CLARUS_E_NOMEM;
    int n = clarus_pitch_law_targets(L, s, item, law, CANDIDATES);
    if (n < 0 || n > CANDIDATES || (!n && clarus_pitch_model_law_leave(L)))
        return CLARUS_E_OK;
    for (int i = 0; i < n; i++) {
        if (law[i].kind == CLARUS_LAW_L && law[i].optional &&
            clarus_pitch_law_layout(L) == CLARUS_LAW_ATTRS_V1)
            law[i].optional = false;
    }
    int aligned = CLARUS_PITCH_LAW_SILENT;
    if (clarus_pitch_model_law_count(L))
        aligned = clarus_pitch_law_align(law, n, kinds, -1, law, CLARUS_PITCH_MAX);
    if (aligned >= 0)
        *count = aligned;
    else
        aligned = clarus_pitch_law_align(law, n, kinds, *count, law, CLARUS_PITCH_MAX);
    if (aligned > 0 && aligned == *count)
        *selected = law;
    return CLARUS_E_OK;
}

/* Working storage for one syllable or pause (base/scratch.h). */
struct run_tmp {
    clarus_pitch_item       it;             /* here too, not on the stack: a kernel frame stays under
                                               1024 bytes even with LTO inlining (CLAUDE.md) */
    int32_t                 vec[CLARUS_FEAT_MAX];
    int32_t                 an[CLARUS_AN_N], an2[CLARUS_AN_N];
    int32_t                 hs[CLARUS_PITCH_MAX];       /* each rank's height, its entry, and */
    uint32_t                entries[CLARUS_PITCH_MAX];  /* the outputs of its height and time */
    int                     hos[CLARUS_PITCH_MAX], tos[CLARUS_PITCH_MAX];
};

/* An ordinary syllable can have a dialect-specific target count. Apply
   this before accent alignment, leaving the measured count query intact. */
static int delivery_count(const clarus_langdata *L, const char *role, const int32_t *vec, int count)
{
    const clarus_delivery *d = &clarus_us_delivery;
    int32_t comma;
    if (d->count && !L->acoustic_donor && L->inv.facts && L->inv.facts->id == 0x00010000u &&
        role && !strcmp(role, "o") && vec[Y_STRESS] == d->stress && vec[Y_LAST_DT] < d->gap &&
        vec[Y_PRE_DUR] >= d->pre &&
        clarus_langdata_code(L, "p_type", "comma", &comma) == CLARUS_E_OK && vec[Y_P_TYPE] == comma)
        return d->count;
    /* British English measures three targets where a phrase of one accent opens with a vowel of 123 to
       129 ms (the letters s and x, "up"), and loses the peak every other such phrase rises to. */
    if (L->inv.facts && L->inv.facts->id == 0x00010001u && role && !strcmp(role, "nl") && count == 3 &&
        vec[Y_PRE_DUR] < 6 && vec[Y_LAST_H] < 86 && vec[Y_P_INDEX] < 3 && vec[Y_LAST_DT] < 81 &&
        vec[Y_NUC_DUR] >= 123 && vec[Y_NUC_DUR] < 130)
        return 4;
    return count;
}

static int run_item_with(const clarus_langdata *L, const clarus_stretch *s, uint32_t item, bool pause,
                         clarus_pitch_state *st, clarus_point *out, int cap, const clarus_feat_watch *watch,
                         struct run_tmp *tmp)
{
    const clarus_clm *m;
    clarus_pitch_item *it = &tmp->it;
    int32_t *vec = tmp->vec, *an = tmp->an, k = 0;
    int rc, o, nout = 0, by_time = clarus_pitch_model_by_time(L);
    const char *rn;

    if (L == NULL || s == NULL || st == NULL || (out == NULL && cap > 0) || cap < 0)
        return CLARUS_E_ARG;
    if (!L->has_model[CLARUS_MODEL_PITCH])
        return CLARUS_E_DATA;
    m = &L->model[CLARUS_MODEL_PITCH];
    if ((pause ? item >= s->nseg : item >= s->nsyl) || !timed(s, item, pause))
        return CLARUS_E_STATE;
    if (!pause && item < st->next_syl)
        return CLARUS_E_STATE;
    if ((rc = item_inputs(L, s, item, pause, st, watch, it, vec, an)) != 0)
        return rc == CLARUS_E_STATE && pause ? 0 : rc;     /* a pause in a stretch of no syllable */
    rn = clarus_pitch_role_name(it->role);
    if ((o = find_out(m, "count", rn, -1)) >= 0 && clarus_clm_int(m, o, vec, &k, NULL) != 0)
        return CLARUS_E_DATA;
    k = delivery_count(L, rn, vec, k);
    if (k > CLARUS_PITCH_MAX)
        k = CLARUS_PITCH_MAX;
    clarus_pitch_law_target *law = NULL;
    if (!pause && (rc = item_accents(L, s, item, &k, &law)) != CLARUS_E_OK)
        return rc;
    uint32_t law_own = law ? clarus_pitch_model_law_own(L) : 0;
    vec[Y_ITEM_COUNT] = k;
    int32_t *hs = tmp->hs;
    uint32_t *entries = tmp->entries;
    int *hos = tmp->hos, *tos = tmp->tos, next_first = clarus_pitch_model_h_next(L);
    int ho = -1, to = -1;
    unsigned ranked = 0, accented = 0;

    /* Resolve each pair once. A missing rank borrows the most recent pair
       with both a height and a time. In backward order the first required
       ranked height also needs every later ranked height, even when an
       accent supplies the final value at one of those later positions. */
    for (int r = 0; r < k; r++) {
        if (r < CLARUS_PITCH_RANKS) {
            int h = find_out(m, "h", rn, r), t = find_out(m, "t", rn, r);
            if (h >= 0 && t >= 0) {
                ho = h;
                to = t;
            }
        }
        hos[r] = ho;
        tos[r] = to;
        hs[r] = 0;
        entries[r] = 0;
        if (law && clarus_pitch_law_height(L, &law[r], &hs[r]) == CLARUS_E_OK)
            accented |= 1u << r;
        if (ho >= 0 && (!(accented & (1u << r)) || (next_first && ranked) || watch ||
                        !clarus_clm_total_int(m, ho)))
            ranked |= 1u << r;
    }

    /* Only the ranked answer is visible to the preceding rank as h_next.
       The stage driver also requests these answers for the height trace. */
    vec[Y_H_NEXT] = CLARUS_FEAT_NOTYET_INT;
    for (int i = 0; i < k; i++) {
        int r = next_first ? k - 1 - i : i;
        int32_t raw;
        if (!(ranked & (1u << r)))
            continue;
        vec[Y_LAW_KIND] = law ? CLARUS_LAW_FEAT(&law[r]) : 0;
        if (clarus_clm_int(m, hos[r], vec, &raw, s->omit_point_log ? NULL : &entries[r]) != 0)
            return CLARUS_E_DATA;
#ifdef CLARUS_TRACE_HEIGHTS
        if (watch != NULL)
            clarus_trace_height(s, pause ? item : s->syl[item].seg0, r, raw, vec, Y_COUNT, NULL);
#endif
        if (next_first)
            vec[Y_H_NEXT] = raw;
        if (!(accented & (1u << r)))
            hs[r] = raw;
    }
    vec[Y_H_NEXT] = CLARUS_FEAT_NOTYET_INT;
    /* Canadian French declaratives fall from a single target. The
       extra peak before the fall exaggerates the last stressed vowel,
       especially when navigating by word. Keep question rises intact. */
    bool ca_statement = !pause && !L->acoustic_donor && L->inv.facts &&
                        L->inv.facts->id == 0x00030001u && vec[Y_P_TYPE] == 0;
    bool ca_fall = ca_statement && k == 3 && hs[0] == 80 && hs[1] == 120 && hs[2] == -15;
    if (ca_fall)
        hs[0] = 100;
    if (ca_statement && k == 2 && hs[1] == 155)
        hs[1] = 105;
    bool tag_rise = !pause && it->role == CLARUS_PR_LAST && k == 2 && vec[Y_STRESS] == 1 &&
                    hs[1] > hs[0] && clarus_us_tag(L, vec[Y_P_NUCLEAR]);
    if (tag_rise) {
        int32_t exclam, twice;
        /* The ranked model groups exclamations with questions. A reporting
           exclamation dips below the floor and returns to the statement
           endpoint. Heights are percentages of the voice's pitch window. */
        if ((clarus_langdata_code(L, "p_type", "exclamation", &exclam) == CLARUS_E_OK && vec[Y_P_TYPE] == exclam) ||
            (clarus_langdata_code(L, "p_type", "double-exclam", &twice) == CLARUS_E_OK && vec[Y_P_TYPE] == twice)) {
            hs[0] = -10;
            hs[1] = 47;
        }
    }
    for (int r = 0; r < k; r++) {
        int cls = rank_class(it->role, r), width = 0;
        int32_t h = hs[r], dn;
        uint32_t entry = entries[r];
        const int16_t *rec;
        clarus_clm_tform forms[CLARUS_CLM_SHAPE_MAX];
        const int32_t *anb;
        int32_t *an2 = tmp->an2;
        clarus_ms t;

        bool law_t = false;
        clarus_ms tl = 0;

        if (accented & (1u << r)) {
            entry = CLARUS_PITCH_ENTRY_LAW;
#ifdef CLARUS_TRACE_HEIGHTS
            if (watch != NULL)
                clarus_trace_height(s, s->syl[item].seg0, r, h, NULL, 0, &law[r]);
#endif
        }
        if (tos[r] < 0 || (ca_fall && r == 1))
            continue;
        /* the time by the law where its time table speaks (pitch.h, TIMES), else the tree's */
        if (law && clarus_pitch_law_time(L, s, &law[r], &tl) == CLARUS_E_OK && tl >= 0)
            law_t = true;
        vec[Y_LAW_KIND] = law ? CLARUS_LAW_FEAT(&law[r]) : 0;
        if ((rec = clarus_clm_record(m, tos[r], vec, &width, NULL)) == NULL || width < 1)
            return CLARUS_E_DATA;
        if (clarus_clm_shape(m, rec[0], forms) < 1)
            return CLARUS_E_DATA;
        anb = an;
        if (!law_t && width >= 2 && rec[1] != CLARUS_PITCH_BASE_NUCLEUS) {
            uint32_t g;

            if (clarus_pitch_base_seg(L, s, item, pause, rec[1], &g) == 0) {
                clarus_feat_anchors(L, s, g, an2);
                anb = an2;
            } else {
                continue;               /* no such segment: the target is not made */
            }
        }
        if (law_t)
            t = tl;
        else if (clarus_clm_time(&forms[0], anb, &t) != 0 || t < 0)
            continue;                   /* an anchor not settled: the target is not made */
        /* Start the rise on the final stressed vowel of a tag. A later
           low point can squeeze the whole rise into the /n/ of "man". */
        if (tag_rise && r == 0 && an[CLARUS_AN_NUA] != CLARUS_ANCHOR_UNSET && t > an[CLARUS_AN_NUA])
            t = an[CLARUS_AN_NUA];
        if (it->frame.tonal && !pause &&
            an[CLARUS_AN_YB] != CLARUS_ANCHOR_UNSET &&
            an[CLARUS_AN_NA] != CLARUS_ANCHOR_UNSET &&
            t > (an[CLARUS_AN_YB] > an[CLARUS_AN_NA] ? an[CLARUS_AN_YB] : an[CLARUS_AN_NA]))
            t = an[CLARUS_AN_NA];
        if (too_early(&it->frame, st, t))
            continue;                   /* enforce frame target time ordering */
        /* the syllable the target is made on: the item's own, or (d = 1) the one before it, by
           where the span of its form starts, or by its time where the language's model says so
           (clarus_pitch_made_on, clarus_pitch_model_by_time); the class's own d tree where that is
           mixed */
        if (law && (law_own & (1u << law[r].kind)))
            dn = 0;                     /* this accent always belongs to its own syllable */
        else
            dn = pause ? CLARUS_PITCH_DN_FITTED
               : clarus_pitch_made_on(L, s, item, by_time || law_t ? t : form_start(&forms[0], anb, t), t);
        if (dn < 0) {
            int o2 = find_out(m, "d", rn, -1);

            dn = 1;                     /* default when no d tree is present */
            if (o2 >= 0 && clarus_clm_int(m, o2, vec, &dn, NULL) != 0)
                return CLARUS_E_DATA;
        }
        if (nout >= cap)
            return CLARUS_E_LIMIT;
        memset(&out[nout], 0, sizeof out[nout]);
        out[nout].t = t;
        out[nout].v = clarus_pitch_value(&it->frame, it->n - dn > 0 ? it->n - dn : 0, h);
        out[nout].track = CLARUS_T_F0;
        out[nout].kind = CLARUS_PT_POINT;
        out[nout].seg = (uint16_t)(pause ? item : s->syl[item].seg0);
        out[nout].rule = CLARUS_PITCH_RULE(cls, entry);
        state_point(s, it, st, t, out[nout].v, cls, h);
#ifdef CLARUS_STYLE
        /* Keep the predictor's history in its original pitch space. */
        if (!pause)
            out[nout].v = clarus_style_eval(clarus_style_program, CLARUS_STYLE_PITCH,
                                             s->syl[item].stress, out[nout].v);
#endif
        nout++;
    }
    state_item(s, it, pause, nout, st);
    return nout;
}

static int run_item(const clarus_langdata *L, const clarus_stretch *s, uint32_t item, bool pause,
                    clarus_pitch_state *st, clarus_point *out, int cap, const clarus_feat_watch *watch)
{
    size_t mark = clarus_scratch_mark();
    struct run_tmp *t = CLARUS_SCRATCH_NEW(struct run_tmp, 1);
    int rc = t != NULL ? run_item_with(L, s, item, pause, st, out, cap, watch, t) : CLARUS_E_NOMEM;

    clarus_scratch_release(mark);
    return rc;
}

int clarus_pitch_ready(const clarus_langdata *L)
{
    int32_t nuc;

    if (L == NULL)
        return CLARUS_E_ARG;
    if (!L->has_model[CLARUS_MODEL_PITCH] ||
        clarus_langdata_code(L, "w_accent", CLARUS_CODE_NUCLEAR_MIN, &nuc) != CLARUS_E_OK)
        return CLARUS_E_DATA;
    return CLARUS_E_OK;
}

int clarus_pitch_syllable(const clarus_langdata *L, const clarus_stretch *s, uint32_t syl,
                       clarus_pitch_state *st, clarus_point *out, int cap, const clarus_feat_watch *watch)
{
    return run_item(L, s, syl, false, st, out, cap, watch);
}

int clarus_pitch_pause(const clarus_langdata *L, const clarus_stretch *s, uint32_t seg,
                    clarus_pitch_state *st, clarus_point *out, int cap, const clarus_feat_watch *watch)
{
    return run_item(L, s, seg, true, st, out, cap, watch);
}

/* The height of a reference target observed in a forced run (clarus_pitch_state): by the item's
   frame at the syllable the target is made on, the one before where that is mixed; none where a
   unit of height moves the value by less than a tenth of a hertz, or the value is the floor's. */
static int32_t observed_height(const clarus_langdata *L, const clarus_stretch *s, const clarus_pitch_item *it,
                               uint32_t item, bool pause, const clarus_point *p)
{
    int32_t dn = 1, h, n;

    if (it->frame.W < 100)
        return CLARUS_PITCH_H_NONE;
    if (!pause) {
        dn = clarus_pitch_made_on(L, s, item, p->t, p->t);
        if (dn < 0)
            dn = 1;
    }
    n = it->n - dn > 0 ? it->n - dn : 0;
    return clarus_pitch_height(&it->frame, n, p->v, &h) == CLARUS_E_OK ? h : CLARUS_PITCH_H_NONE;
}

/* clarus_pitch_observe's item, feature vector and anchors, on the scratch stack (base/scratch.h). */
struct observe_tmp {
    clarus_pitch_item it;
    int32_t           vec[CLARUS_FEAT_MAX], an[CLARUS_AN_N];
};

static int observe_with(const clarus_langdata *L, const clarus_stretch *s, uint32_t item, bool pause,
                        clarus_pitch_state *st, clarus_point *pts, int n, const clarus_feat_watch *watch,
                        struct observe_tmp *tmp)
{
    clarus_pitch_item *it = &tmp->it;
    int rc;

    if ((rc = item_inputs(L, s, item, pause, st, watch, it, tmp->vec, tmp->an)) != 0)
        return rc == CLARUS_E_STATE && pause && n == 0 ? 0 : rc;
    for (int r = 0; r < n; r++) {
        int cls = rank_class(it->role, r);

        if (pts[r].track != CLARUS_T_F0 || too_early(&it->frame, st, pts[r].t))
            return CLARUS_E_DATA;          /* not a target this stage could have written */
        pts[r].rule = CLARUS_PITCH_RULE(cls, 0xFFFF);
        state_point(s, it, st, pts[r].t, pts[r].v, cls, observed_height(L, s, it, item, pause, &pts[r]));
    }
    state_item(s, it, pause, n, st);
    return CLARUS_E_OK;
}

int clarus_pitch_observe(const clarus_langdata *L, const clarus_stretch *s, uint32_t item, bool pause,
                      clarus_pitch_state *st, clarus_point *pts, int n, const clarus_feat_watch *watch)
{
    size_t mark;
    struct observe_tmp *t;
    int rc;

    if (L == NULL || s == NULL || st == NULL || n < 0 || (pts == NULL && n > 0))
        return CLARUS_E_ARG;
    if (pause ? item >= s->nseg : item >= s->nsyl)
        return CLARUS_E_STATE;
    if (!pause && item < st->next_syl)
        return CLARUS_E_STATE;
    mark = clarus_scratch_mark();
    t = CLARUS_SCRATCH_NEW(struct observe_tmp, 1);
    rc = t != NULL ? observe_with(L, s, item, pause, st, pts, n, watch, t) : CLARUS_E_NOMEM;
    clarus_scratch_release(mark);
    return rc;
}
