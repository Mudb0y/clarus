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
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "model/feat_list.h"
#include "model/pitch.h"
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

/* The window on syllable n of a pause-group frame: falls with syllable index alongside the floor. */
static int32_t group_window(const clarus_pitch_frame *fr, int32_t n)
{
    int64_t m = (int64_t)fr->xw * (n > 0 ? n : 0);

    if (m > 127)
        m = 127;
    if (m < 0)
        m = 0;
    return (int32_t)(((int64_t)fr->W * clarus_pitch_exp[m]) / 16384);
}

/* ---- later-lineage frame (pitch.h clarus_pitch_frame_later) ------------------------------------ */

/* Quantise half-up to four decimal places. */
static double q4(double v)
{
    return floor(v * 10000.0 + 0.5) / 10000.0;
}

static double wrap32_4(double v)
{
    double s = floor(v * 10000.0 + 0.5);
    uint32_t u = (uint32_t)(int64_t)s;
    int32_t w = u <= (uint32_t)INT32_MAX ? (int32_t)u : -(int32_t)(0xFFFFFFFFu - u) - 1;

    return (double)w / 10000.0;
}

int clarus_pitch_frame_later_wrap(int32_t R4, int32_t f, int32_t S, int32_t drop, int32_t wrap32,
                               clarus_pitch_frame *fr)
{
    double fR;

    if (fr == NULL || R4 < 0 || R4 > 1000000000 || f < 0 || f > 100 || S < 0 || S > 1000000)
        return CLARUS_E_ARG;
    memset(fr, 0, sizeof *fr);
    fr->later = 1;
    fr->wrap32 = wrap32 != 0;
    fr->f = f;
    fr->S = S;
    fr->Rl = (double)R4 / CLARUS_VW_FRAC;
    fR = (double)f * fr->Rl;
    if (fr->wrap32)
        fR = wrap32_4(fR);
    fr->Wl = q4(fR / 100.0);
    fr->B0l = q4(fr->Rl - q4(0.9 * fr->Wl));
    fr->R = (int32_t)floor(fr->Rl);
    fr->W = (int32_t)floor(fr->Wl);
    fr->B0 = (int32_t)floor(fr->B0l);
    fr->fmin = (int32_t)floor(fr->Rl / 2.0);
    fr->D = drop > 0 ? drop : 3 * S;
    if (fr->D > fr->fmin)
        fr->D = fr->fmin;
    if (f > 0 && S > 0) {
        int32_t E = fr->B0 - fr->D;

        if (E <= 10)
            E = 10;
        fr->rho = q4(q4(log(q4((double)fr->B0 / E))) / S);
    }
    return CLARUS_E_OK;
}

int clarus_pitch_frame_later(int32_t R4, int32_t f, int32_t S, int32_t drop, clarus_pitch_frame *fr)
{
    return clarus_pitch_frame_later_wrap(R4, f, S, drop, 0, fr);
}

/* Floor on syllable n: B0 / q4(e^(rho * n)), or q4(B0 * e^(-rho * n)) when fr->product is set
   (`clarus_pitch_model_product`). */
static double later_floor(const clarus_pitch_frame *fr, int32_t n)
{
    if (fr->rho == 0.0 || n <= 0)
        return fr->B0l;
    if (fr->product)
        return q4(fr->B0l * exp(-fr->rho * n));
    return fr->B0l / q4(exp(fr->rho * n));
}

/* The window on syllable n: W, but grown toward 10 across the phrase when 0 < W <= 10. */
static double later_window(const clarus_pitch_frame *fr, int32_t n)
{
    if (fr->W > 0 && fr->W <= 10 && fr->S > 0 && n > 0)
        return q4(fr->Wl * q4(pow(10.0 / fr->W, (double)n / fr->S)));
    return fr->Wl;
}

static int32_t later_value(const clarus_pitch_frame *fr, int32_t n, int32_t h)
{
    double hw, v;

    if (fr->tonal) {
        static const double zh_M[8][6] = {
            {   97.089384,    0.072535138,   -0.19582478,    -0.5457881,   -1.0565937,    -0.045662833  },
            {   -0.066643167, 0.00074344561, -0.00027808965, -0.002912306,  0.00077374273, -0.000075912267 },
            {    0.012466374, -0.0006300849,  0.0037717297,   0.0070120552, -0.000040216548, 0.0013028134 },
            { -122.53716829,  0.01167366,     0.22713866,   107.31331921,   9.3980789,    -4.21532077   },
            {   -0.000847902, 0.000004494,    0.000085766,    0.002146322, -0.005129155,   0.0015598    },
            {    0.14213847,  -0.00013022687, 0.0000015887126, -0.0032559244, -0.07099296, -0.0028488412 },
            {    0.0022114933, 0.0000014840979, 0.00016462061, 0.01603574,  0.0053040837, -0.0039507248 },
            {    0.70550479,  0.000011504233, -0.0011098041,  0.0014718041, 0.0067890592,  0.00061728031 }
        };
        double v10 = (double)(h >> 7) * 8.0;
        double H = (double)((h & 127) - 4) * 4.0;
        double R = fr->Rl;
        double W = wrap32_4((double)fr->f * R) / 100.0;
        double B0 = R - 0.9 * W;
        int32_t out;

        if (W <= 0.0 && 51.0 * B0 > 214748.3647 && fr->S > 0) {
            double ns = (double)(n > 0 ? n : 0) / (double)fr->S;
            double val = (fr->p_nuclear == 0 && n > 0)
                ? (3659.6523 + 2388.9617 * ns + 0.3653 * v10 - 0.3152 * H)
                : (-37.9909 - 83.3817 * ns + 3.0517 * v10 - 0.8782 * H);
            if (W < 0.0)
                val += 48.0;
            out = (int32_t)floor(val + 0.5);
            return out < 150 ? 150 : out;
        }
        if (W > 0.0 && B0 > 3000.0 && fr->S > 0) {
            double ns = (double)(n > 0 ? n : 0) / (double)fr->S;
            double val = (fr->S > 1 && n + 1 >= fr->S)
                ? (880.6658 - 498.6533 * ns + 2.1943 * v10 + 0.4029 * H)
                : (405.6699 - 299.2919 * ns + 2.5131 * v10 + 0.4276 * H);
            out = (int32_t)floor(val + 0.5);
            return out < 150 ? 150 : out;
        }
        {
            double bot = H <= 12.0 ? 1.0 : 0.0;
            double b1 = (H > 0.0 && H < 380.0) ? (H * (380.0 - H) / 10000.0) * (1.0 - bot) : 0.0;
            double b2 = b1 * (H / 100.0);
            double a[6] = { 1.0, v10, H, bot, b1, b2 };
            double w_pos = W > 0.0 ? W : 0.0;
            double is_zero = W <= 0.0 ? 1.0 : 0.0;
            double w_hi = w_pos > 600.0 ? w_pos - 600.0 : 0.0;
            double fast = (fr->v_speed >= 35 && fr->v_speed < 100 && W > 0.0)
                ? (100.0 - (double)fr->v_speed) / 100.0 : 0.0;
            double g[8] = { 1.0, R, w_pos, is_zero, is_zero * R, w_hi, (double)fr->gender * R, fast * w_pos };
            double val = 0.0;

            for (int j = 0; j < 6; j++) {
                double cj = 0.0;

                for (int i = 0; i < 8; i++)
                    cj += g[i] * zh_M[i][j];
                val += a[j] * cj;
            }
            out = (int32_t)floor(val + 0.5);
            return out < 150 ? 150 : out;
        }
    }
    if (fr->f == 0)
        return fr->R;                   /* a monotone at the reference pitch */
    hw = (double)h * later_window(fr, n);
    if (fr->wrap32)
        hw = wrap32_4(hw);
    v = floor(q4(later_floor(fr, n) + q4(hw / 100.0)));
    if (v < fr->fmin)
        return fr->fmin;
    return v > INT32_MAX ? INT32_MAX : (int32_t)v;
}

int32_t clarus_pitch_floor(const clarus_pitch_frame *fr, int32_t n)
{
    if (fr->later)
        return (int32_t)floor(later_floor(fr, n));
    int64_t m = (int64_t)fr->x * (n > 0 ? n : 0);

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
    double w = later_window(fr, n);
    int32_t c;

    if (w <= 0.0)
        return CLARUS_E_DATA;
    c = (int32_t)floor((v - later_floor(fr, n)) * 100.0 / w);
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

static const char *const role_names[CLARUS_PR_N] = { "o", "f", "n", "l", "nl", "fl", "p" };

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
    int32_t zero[CLARUS_FEAT_MAX] = { 0 }, d = 0;
    int o;

    if (L == NULL || !L->has_model[CLARUS_MODEL_PITCH] ||
        (o = clarus_clm_find(&L->model[CLARUS_MODEL_PITCH], name)) < 0 ||
        clarus_clm_int(&L->model[CLARUS_MODEL_PITCH], o, zero, &d, NULL) != 0)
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
            vec[len[k]] = (int32_t)(((int64_t)vec[len[k]] * 100 + P / 2) / P);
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
    char name[32];

    if (rank < 0)
        snprintf(name, sizeof name, "%s-%s", what, role);
    else
        snprintf(name, sizeof name, "%s-%s%d", what, role, rank);
    return clarus_clm_find(m, name);
}

static int run_item(const clarus_langdata *L, const clarus_stretch *s, uint32_t item, bool pause,
                    clarus_pitch_state *st, clarus_point *out, int cap, const clarus_feat_watch *watch)
{
    const clarus_clm *m;
    clarus_pitch_item it;
    int32_t vec[CLARUS_FEAT_MAX], an[CLARUS_AN_N], k = 0;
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
    if ((rc = item_inputs(L, s, item, pause, st, watch, &it, vec, an)) != 0)
        return rc == CLARUS_E_STATE && pause ? 0 : rc;     /* a pause in a stretch of no syllable */
    rn = clarus_pitch_role_name(it.role);
    if ((o = find_out(m, "count", rn, -1)) >= 0 && clarus_clm_int(m, o, vec, &k, NULL) != 0)
        return CLARUS_E_DATA;
    if (k > CLARUS_PITCH_MAX)
        k = CLARUS_PITCH_MAX;
    /* The law (pitch.h, THE LAW): where it speaks, it gives the count when the language's model
       says so, and the heights of an item whose count is its own. */
    clarus_pitch_law_target lall[2 * CLARUS_PITCH_MAX], law[CLARUS_PITCH_MAX];
    uint32_t kinds = pause ? 0 : clarus_pitch_model_law_kinds(L);
    int nall = kinds ? clarus_pitch_law_targets(L, s, item, lall, (int)CLARUS_COUNT(lall)) : CLARUS_PITCH_LAW_SILENT;
    uint32_t law_own = kinds ? clarus_pitch_model_law_own(L) : 0;
    if (nall > (int)CLARUS_COUNT(lall))
        nall = CLARUS_PITCH_LAW_SILENT;
    if (nall == 0 && clarus_pitch_model_law_leave(L))
        nall = CLARUS_PITCH_LAW_SILENT;    /* nothing placed here: the trees decide (law.leave) */
    if (nall > 0 && clarus_pitch_law_layout(L) == CLARUS_LAW_ATTRS_V1)
        for (int i = 0; i < nall; i++)  /* in the first layout no low may be missing */
            if (lall[i].kind == CLARUS_LAW_L)
                lall[i].optional = false;
    if (nall >= 0 && clarus_pitch_model_law_count(L)) {
        int c = clarus_pitch_law_align(lall, nall, kinds, -1, law, CLARUS_PITCH_MAX);

        if (c >= 0)
            k = c;
    }
    int nlaw = nall >= 0 ? clarus_pitch_law_align(lall, nall, kinds, k, law, CLARUS_PITCH_MAX)
                         : CLARUS_PITCH_LAW_SILENT;
    vec[Y_ITEM_COUNT] = k;              /* what the height and time trees read of the law */
    /* The heights first. Where the language's model says so (clarus_pitch_model_h_next) they are
       decided from the item's last target to its first, each tree reading the height chosen for
       the target after it (feature h_next); otherwise in rank order with h_next not yet, which
       is what every model before it was fitted for. Times are placed afterwards in rank order. */
    int32_t hs[CLARUS_PITCH_MAX];
    uint32_t entries[CLARUS_PITCH_MAX];
    int hos[CLARUS_PITCH_MAX], tos[CLARUS_PITCH_MAX], next_first = clarus_pitch_model_h_next(L);
    for (int i = 0; i < k; i++) {
        int r = next_first ? k - 1 - i : i, cls = rank_class(it.role, r);

        hos[r] = tos[r] = -1;
        entries[r] = 0;
        hs[r] = 0;
        /* a class the fit never saw falls back to the rank before it */
        for (int q = cls % CLARUS_PITCH_RANKS; q >= 0 && (hos[r] < 0 || tos[r] < 0); q--) {
            hos[r] = find_out(m, "h", rn, q);
            tos[r] = find_out(m, "t", rn, q);
        }
        if (hos[r] < 0 || tos[r] < 0)
            continue;
        vec[Y_H_NEXT] = next_first && r + 1 < k && hos[r + 1] >= 0 && tos[r + 1] >= 0 ? hs[r + 1]
                      : CLARUS_FEAT_NOTYET_INT;
        vec[Y_LAW_KIND] = nlaw == k ? CLARUS_LAW_FEAT(&law[r]) : 0;
        if (clarus_clm_int(m, hos[r], vec, &hs[r], &entries[r]) != 0)
            return CLARUS_E_DATA;
    }
    vec[Y_H_NEXT] = CLARUS_FEAT_NOTYET_INT;
    if (nlaw == k)
        for (int r = 0; r < k; r++) {
            int32_t h;

            if (clarus_pitch_law_height(L, &law[r], &h) == CLARUS_E_OK) {
                hs[r] = h;
                entries[r] = CLARUS_PITCH_ENTRY_LAW;
            }
        }
    for (int r = 0; r < k; r++) {
        int to = tos[r], cls = rank_class(it.role, r), width = 0;
        int32_t h = hs[r], dn;
        uint32_t entry = entries[r];
        const int16_t *rec;
        const clarus_clm_tform *forms;
        const int32_t *anb;
        int32_t an2[CLARUS_AN_N];
        clarus_ms t;

        bool law_t = false;
        clarus_ms tl = 0;

        if (hos[r] < 0 || to < 0)
            continue;
        /* the time by the law where its time table speaks (pitch.h, TIMES), else the tree's */
        if (nlaw == k && clarus_pitch_law_time(L, s, &law[r], &tl) == CLARUS_E_OK && tl >= 0)
            law_t = true;
        vec[Y_LAW_KIND] = nlaw == k ? CLARUS_LAW_FEAT(&law[r]) : 0;
        if ((rec = clarus_clm_record(m, to, vec, &width, NULL)) == NULL || width < 1)
            return CLARUS_E_DATA;
        if (clarus_clm_shape(m, rec[0], &forms) < 1)
            return CLARUS_E_DATA;
        anb = an;
        if (width >= 2 && rec[1] != CLARUS_PITCH_BASE_NUCLEUS) {
            uint32_t g;

            if (clarus_pitch_base_seg(L, s, item, pause, rec[1], &g) == 0) {
                clarus_feat_anchors(L, s, g, an2);
                anb = an2;
            } else if (!law_t) {
                continue;               /* no such segment: the target is not made */
            }
        }
        if (law_t)
            t = tl;
        else if (clarus_clm_time(&forms[0], anb, &t) != 0 || t < 0)
            continue;                   /* an anchor not settled: the target is not made */
        if (it.frame.tonal && !pause &&
            an[CLARUS_AN_YB] != CLARUS_ANCHOR_UNSET &&
            an[CLARUS_AN_NA] != CLARUS_ANCHOR_UNSET &&
            t > (an[CLARUS_AN_YB] > an[CLARUS_AN_NA] ? an[CLARUS_AN_YB] : an[CLARUS_AN_NA]))
            t = an[CLARUS_AN_NA];
        if (too_early(&it.frame, st, t))
            continue;                   /* enforce frame target time ordering */
        /* the syllable the target is made on: the item's own, or (d = 1) the one before it, by
           where the span of its form starts, or by its time where the language's model says so
           (clarus_pitch_made_on, clarus_pitch_model_by_time); the class's own d tree where that is
           mixed */
        dn = pause ? CLARUS_PITCH_DN_FITTED
           : clarus_pitch_made_on(L, s, item, by_time || law_t ? t : form_start(&forms[0], anb, t), t);
        if (nlaw == k && (law_own & (1u << law[r].kind)))
            dn = 0;                     /* a kind the language always makes on its own syllable */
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
        out[nout].v = clarus_pitch_value(&it.frame, it.n - dn > 0 ? it.n - dn : 0, h);
        out[nout].track = CLARUS_T_F0;
        out[nout].kind = CLARUS_PT_POINT;
        out[nout].seg = (uint16_t)(pause ? item : s->syl[item].seg0);
        out[nout].rule = CLARUS_PITCH_RULE(cls, entry);
        state_point(s, &it, st, t, out[nout].v, cls, h);
        nout++;
    }
    state_item(s, &it, pause, nout, st);
    return nout;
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

int clarus_pitch_observe(const clarus_langdata *L, const clarus_stretch *s, uint32_t item, bool pause,
                      clarus_pitch_state *st, clarus_point *pts, int n, const clarus_feat_watch *watch)
{
    clarus_pitch_item it;
    int32_t vec[CLARUS_FEAT_MAX], an[CLARUS_AN_N];
    int rc;

    if (L == NULL || s == NULL || st == NULL || n < 0 || (pts == NULL && n > 0))
        return CLARUS_E_ARG;
    if (pause ? item >= s->nseg : item >= s->nsyl)
        return CLARUS_E_STATE;
    if (!pause && item < st->next_syl)
        return CLARUS_E_STATE;
    if ((rc = item_inputs(L, s, item, pause, st, watch, &it, vec, an)) != 0)
        return rc == CLARUS_E_STATE && pause && n == 0 ? 0 : rc;
    for (int r = 0; r < n; r++) {
        int cls = rank_class(it.role, r);

        if (pts[r].track != CLARUS_T_F0 || too_early(&it.frame, st, pts[r].t))
            return CLARUS_E_DATA;          /* not a target this stage could have written */
        pts[r].rule = CLARUS_PITCH_RULE(cls, 0xFFFF);
        state_point(s, &it, st, pts[r].t, pts[r].v, cls, observed_height(L, s, &it, item, pause, &pts[r]));
    }
    state_item(s, &it, pause, n, st);
    return CLARUS_E_OK;
}
