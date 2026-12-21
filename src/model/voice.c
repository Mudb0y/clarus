/*
 * model/voice.c -- voice setup derivation, parameter target adjustments, and pitch frame math.
 * Contract: model/voice.h.
 */
#include <string.h>

#include "model/pitch.h"
#include "model/voice.h"

/* ---- integer arithmetic helpers --------------------------------------------------------------- */

static int32_t tdiv(int64_t a, int64_t b)           /* truncation toward zero */
{
    return (int32_t)clarus_sdiv64(a, b);
}

static int32_t fdiv(int64_t a, int64_t b)           /* floor, for b > 0 */
{
    int64_t q = clarus_sdiv64(a, b);
    if (q * b != a && a < 0)
        q--;
    return (int32_t)q;
}

static int32_t imin(int32_t a, int32_t b) { return a < b ? a : b; }
static int32_t imax(int32_t a, int32_t b) { return a > b ? a : b; }

static bool later_lineage(const clarus_langdata *L)
{
    return L->inv.facts != NULL && (L->inv.facts->flags & CLARUS_LF_LATER_LINEAGE) != 0;
}

/* ---- the language's model "voice" ------------------------------------------------------------- */

static const char *const remap_name[5] = { "remap1", "remap2", "remap3", "remap4", "remap5" };

static int out_id(const clarus_clm *m, const char *name)
{
    int id = clarus_clm_find(m, name);
    return id < 0 ? CLARUS_E_DATA : id;
}

/* The value of the form `name` of the model at args. */
static int run_form(const clarus_langdata *L, const char *name, const int32_t *args, int nargs, int32_t *out)
{
    const clarus_clm *m = &L->model[CLARUS_MODEL_VOICE];
    int id, rc;

    if (!L->has_model[CLARUS_MODEL_VOICE])
        return CLARUS_E_DATA;
    if ((id = out_id(m, name)) < 0)
        return id;
    rc = clarus_clm_form(m, id, args, nargs, out);
    return rc == CLARUS_E_ARG ? CLARUS_E_DATA : rc;
}

/* The four voice classes use the same seven columns on every
   segment. Keep a view into the checked pack, with no copied cells. */
void clarus_voice_bind(clarus_langdata *L)
{
    const clarus_clm *m = &L->model[CLARUS_MODEL_VOICE];
    L->bound_voice = NULL;
    L->voice_idle = NULL;
    if (!L->has_model[CLARUS_MODEL_VOICE])
        return;
    for (int i = 0; i < 5; i++) {
        int id = clarus_clm_find(m, remap_name[i]);
        if (id < 0 || id > UINT8_MAX)
            return;
        L->voice_remap[i] = (uint8_t)id;
    }
    L->voice_idle = clarus_clm_form_grid(m, clarus_clm_find(m, "idle"), 0, 4, 1, 7);
    L->bound_voice = m->blob;
}

/* Called with a validated class and a bandwidth or upper formant. */
static int idle_at(const clarus_langdata *L, int cls, int column, int32_t *out)
{
    if (L->voice_idle && L->has_model[CLARUS_MODEL_VOICE] &&
        L->bound_voice == L->model[CLARUS_MODEL_VOICE].blob) {
        *out = L->voice_idle[7 * cls + column - 1];
        return 0;
    }
    int32_t args[2] = { cls, column };
    return run_form(L, "idle", args, 2, out);
}

int clarus_voice_ready(const clarus_langdata *L)
{
    int32_t value, pos = CLARUS_P_F6, cls[2] = { 0, 1 };

    if (!L->has_model[CLARUS_MODEL_VOICE])
        return CLARUS_E_DATA;
    for (int i = 0; i < 5; i++) {
        int32_t f = 1000;
        if (run_form(L, remap_name[i], &f, 1, &value) != 0)
            return CLARUS_E_DATA;
    }
    if (run_form(L, "konst", &pos, 1, &value) != 0 || run_form(L, "idle", cls, 2, &value) != 0)
        return CLARUS_E_DATA;
    cls[1] = 7;
    if (run_form(L, "idle", cls, 2, &value) != 0 || run_form(L, "vol0", NULL, 0, &value) != 0)
        return CLARUS_E_DATA;
    return 0;
}

/* ---- the voice, as the laws below see it ------------------------------------------------------- */

enum { KIND_ORDINARY = 0, KIND_THREE_FORMANT, KIND_SMALL_FEMALE };      /* 2.2 */
enum { CLS_MALE = 0, CLS_FEMALE, CLS_SMALL_FEMALE, CLS_WHISPER };       /* 7.1 */

typedef struct vc {
    int32_t g, H, b, f, r, y, s, v;     /* the eight numbers (0.2)                     */
    int32_t SR;                         /* 8000 or 11025                               */
    int32_t NF;                         /* 2.1                                         */
    int     kind;                       /* 2.2                                         */
    int     cls;                        /* 7.1                                         */
    bool    later;                      /* 0.3: the later lineage                      */
} vc;

static int voice_class(const clarus_langdata *L, const clarus_voice_state *st, vc *c)
{
    const int32_t *n = st->v;

    c->g = n[0]; c->H = n[1]; c->b = n[2]; c->f = n[3]; c->r = n[4]; c->y = n[5]; c->s = n[6]; c->v = n[7];
    c->SR = st->rate_hz;
    if ((c->g != 0 && c->g != 1) || c->H < 0 || c->H > 100 || c->b < 0 || c->b > 100 || c->f < 0 || c->f > 100 ||
        c->r < 0 || c->r > 100 || c->y < 0 || c->y > 100 || c->s < 0 || c->s > 250 || c->v < 0 || c->v > 100 ||
        (c->SR != 8000 && c->SR != 11025))
        return CLARUS_E_ARG;
    c->later = later_lineage(L);
    /* 2.1: the rate, and whether the head is small for its gender */
    bool small = c->g ? c->H <= 40 : c->H <= 30;
    c->NF = (c->SR == 11025 ? 5 : 4) - (small ? 1 : 0);
    /* 2.2 */
    if (c->g == 1 && c->H < 30)
        c->kind = KIND_SMALL_FEMALE;
    else if (c->NF == 3)
        c->kind = KIND_THREE_FORMANT;
    else
        c->kind = KIND_ORDINARY;
    /* 7.1 */
    if (c->g == 0)
        c->cls = CLS_MALE;
    else if (c->H < 30)
        c->cls = CLS_SMALL_FEMALE;
    else
        c->cls = c->y == 100 ? CLS_WHISPER : CLS_FEMALE;
    return 0;
}

/* ---- synthesiser setup computation ------------------------------------------------------------ */

int clarus_voice_setup_from(const clarus_langdata *L, const clarus_voice_state *st, const clarus_setup *prev, clarus_setup *out)
{
    vc c;
    int rc;
    int32_t base, level, mult;

    if ((rc = voice_class(L, st, &c)) != 0)
        return rc;
    memset(out, 0, sizeof *out);
    out->SR = c.SR;
    out->NF = c.NF;
    out->RS = 8;                                        /* constant 8 across voices */
    out->OS = 0;
    out->time_scale = 100;

    /* Gain defaults */
    out->GH = 6;
    out->GV = c.g ? -3 : -5;
    out->GF = c.g ? -7 : 0;
    base = c.kind == KIND_THREE_FORMANT ? 7 : c.kind == KIND_SMALL_FEMALE ? 5 : c.g ? 3 : 4;

    /* 3 */
    if (c.v > 80) {
        level = 100;
        mult = c.later ? 100 + (17 * (c.v - 80) + 1) / 2 : 100 + tdiv(17 * (c.v - 80), 2);
    } else {
        int32_t m0;
        if (c.v == 0) {                                 /* language data: is volume 0 silence? */
            if ((rc = run_form(L, "vol0", NULL, 0, &m0)) != 0)
                return rc;
        } else {
            m0 = 100;
        }
        if (c.v == 0 && m0 == 0) {
            level = 100;
            mult = 0;
        } else {
            level = tdiv(5 * c.v, 4);
            mult = 100;
        }
    }
    out->volume = mult;
    out->G0 = c.later ? tdiv(4 * base + (level - 100), 4) : base + tdiv(level - 100, 4);

    /* the 28 constants that never move, then the five that do (2.4) */
    for (int pos = 1; pos < CLARUS_FRAME_N; pos++) {
        int32_t key = pos, val;
        if (clarus_frame_track(pos) >= 0 || pos == CLARUS_P_DF1 || pos == CLARUS_P_BTZ || pos == CLARUS_P_B3F ||
            pos == CLARUS_P_B4F || pos == CLARUS_P_B5F)
            continue;
        if ((rc = run_form(L, "konst", &key, 1, &val)) != 0)
            return rc;
        out->konst[pos] = val;
    }
    switch (c.kind) {
    case KIND_ORDINARY:
        out->konst[CLARUS_P_DF1] = 0;  out->konst[CLARUS_P_BTZ] = 90;
        out->konst[CLARUS_P_B3F] = 350; out->konst[CLARUS_P_B4F] = 500; out->konst[CLARUS_P_B5F] = 500;
        break;
    case KIND_THREE_FORMANT:
        out->konst[CLARUS_P_DF1] = 100; out->konst[CLARUS_P_BTZ] = 15;
        out->konst[CLARUS_P_B3F] = 1000; out->konst[CLARUS_P_B4F] = 1000;
        out->konst[CLARUS_P_B5F] = prev != NULL ? prev->konst[CLARUS_P_B5F] : 0;
        break;
    default:
        out->konst[CLARUS_P_DF1] = 0;  out->konst[CLARUS_P_BTZ] = 90;
        out->konst[CLARUS_P_B3F] = 1000; out->konst[CLARUS_P_B4F] = 1000;
        out->konst[CLARUS_P_B5F] = prev != NULL ? prev->konst[CLARUS_P_B5F] : 0;
        break;
    }
    return 0;
}

int clarus_voice_setup(const clarus_langdata *L, const clarus_voice_state *v, clarus_setup *out)
{
    return clarus_voice_setup_from(L, v, NULL, out);
}

/* ---- target voice adjustments ---------------------------------------------------------------- */

/* Default voice idle source values (male, breathiness and roughness 0, 11,025 Hz). */
enum { DEF_OQ = 56, DEF_TL = 0, DEF_AH = 34, DEF_DI = 0 };

/* 6.1: head size on one formant frequency */
static int32_t head_size(const vc *c, int32_t F)
{
    if (c->later) {
        if (c->H == 50)
            return F;
        return fdiv((int64_t)F * (125 - (c->H + 1) / 2), 100);     /* 125 - ceil(H / 2) */
    }
    return tdiv((int64_t)F * (125 - c->H / 2), 100);
}

/* 6.1 to 6.3 with no idle value put in place of the point. */
static int formant_law(const clarus_langdata *L, const vc *c, int n, int32_t F, int32_t *out)
{
    int rc;

    F = head_size(c, F);
    if (c->g == 1) {
        const clarus_clm *m = &L->model[CLARUS_MODEL_VOICE];
        int32_t in = F;
        if (L->bound_voice && L->bound_voice == m->blob && L->has_model[CLARUS_MODEL_VOICE])
            rc = clarus_clm_form(m, L->voice_remap[n - 1], &in, 1, &F);
        else
            rc = run_form(L, remap_name[n - 1], &in, 1, &F);
        if (rc != 0)
            return rc == CLARUS_E_ARG ? CLARUS_E_DATA : rc;
    }
    if (c->SR == 8000) {
        if (n == 3)
            F = imin(F, 3600);
        if (n == 4)
            F = imin(F, 3900);
    }
    *out = F;
    return 0;
}

/* The rows of 7.2 alone. */
static int32_t bandwidth_rows(const vc *c, int n, int32_t B)
{
    if (n == 5 && c->g == 0 && c->H <= 40)
        B = 8 * B;
    if (n == 4 && c->g == 1 && c->H <= 40)
        B = tdiv(16 * (int64_t)B, 10);
    if (c->SR == 8000) {
        if (n == 4)
            B = c->g ? 1000 : tdiv(15 * (int64_t)B, 10);
        if (n == 3 && c->g == 1) {
            if (c->H > 40)
                B = imin(500, 2 * B);
            else if (c->H >= 30)
                B = imin(1000, 4 * B);
            else
                B = imin(3000, 8 * B);
        }
    }
    return B;
}

/* Apply the idle substitution before the shared bandwidth rows. */
static int bandwidth(const clarus_langdata *L, const vc *c, int n, int32_t B, int32_t *out)
{
    int32_t male;
    int rc = idle_at(L, CLS_MALE, n, &male);
    if (rc != 0)
        return rc;
    if (B == male && c->cls != CLS_MALE) {
        if ((rc = idle_at(L, c->cls, n, &B)) != 0)
            return rc;
    }
    *out = bandwidth_rows(c, n, B);
    return 0;
}

/* Substitute the female idle frequency before the usual mapping. */
static int formant(const clarus_langdata *L, const vc *c, int n, int32_t F, int32_t *out)
{
    if (c->g == 1 && n >= 4) {
        int32_t male;
        int rc = idle_at(L, CLS_MALE, n + 2, &male);
        if (rc != 0)
            return rc;
        if (F == male && (rc = idle_at(L, CLS_FEMALE, n + 2, &F)) != 0)
            return rc;
    }
    return formant_law(L, c, n, F, out);
}

/* 8.1, 8.2 and 8.4: the idle value of the source tracks under this voice. */
static int32_t idle_oq(const vc *c)
{
    if (c->g)
        return c->NF == 5 ? 100 : c->NF == 4 ? 85 : 70;
    return c->later ? fdiv(56 * 100 + 43 * (int64_t)c->y, 100) : 56 + 43 * tdiv(c->y, 100);
}

static int32_t idle_tl(const vc *c)
{
    int32_t tl = c->g ? tdiv(36 * c->y, 100) : tdiv(35 * c->y, 100);
    if (c->g && c->SR == 8000)
        tl = tdiv(8 * tl, 10);
    if (c->kind == KIND_SMALL_FEMALE)
        tl += 18;
    return tl;
}

static int32_t idle_ah(const vc *c)
{
    int32_t ah = c->g ? tdiv(50 * c->y, 100) : 34 + tdiv(20 * c->y, 100);
    if (c->g && c->SR == 8000)
        ah = tdiv(8 * ah, 10);
    return ah;
}

/* Is the segment of point i voiced: has some point of its segment a voicing amplitude above 0? The
   tilt of a sound that is not voiced is its own, 0, and not the idle one (8.2: "sounds with a source
   target of their own that ignores the setting"); a tilt of 0 is the idle one only in a voiced
   sound. A rule of thumb found on the black box, that holds for about nine tenths of the points of
   a tilt of 0 and that the targets stage may refine with the sound itself. */
static bool voiced_at(const clarus_point *pts, int n, int i)
{
    for (int j = 0; j < n; j++)
        if (pts[j].track == CLARUS_T_AV && pts[j].seg == pts[i].seg && pts[j].v > 0)
            return true;
    return false;
}

int clarus_voice_adjust(const clarus_langdata *L, const clarus_voice_state *st, clarus_point *pts, int n, int cap)
{
    vc c;
    int rc;

    if ((rc = voice_class(L, st, &c)) != 0)
        return rc;
    if (n < 0 || n > cap)
        return CLARUS_E_LIMIT;
    for (int pass = 0; pass < 2; pass++)        /* pass 0 reads AV as the default voice has it; pass 1 writes it */
    for (int i = 0; i < n; i++) {
        clarus_point *p = &pts[i];
        int32_t v = p->v;

        if ((p->track == CLARUS_T_AV) != (pass == 1))
            continue;

        switch (p->track) {
        case CLARUS_T_F1: case CLARUS_T_F2: case CLARUS_T_F3: case CLARUS_T_F4: case CLARUS_T_F5:
            rc = formant(L, &c, p->track - CLARUS_T_F1 + 1, v, &v);
            break;
        case CLARUS_T_B1: case CLARUS_T_B2: case CLARUS_T_B3: case CLARUS_T_B4: case CLARUS_T_B5:
            rc = bandwidth(L, &c, p->track - CLARUS_T_B1 + 1, v, &v);
            break;
        case CLARUS_T_OQ:
            if (v == DEF_OQ)
                v = idle_oq(&c);
            else if (v == DEF_OQ / 3)
                v = tdiv(idle_oq(&c), 3);
            rc = 0;
            break;
        case CLARUS_T_TL: if (v == DEF_TL && voiced_at(pts, n, i)) v = idle_tl(&c); rc = 0; break;
        case CLARUS_T_AH: if (v == DEF_AH) v = idle_ah(&c); rc = 0; break;
        case CLARUS_T_DI: if (v == DEF_DI) v = tdiv(2 * c.r, 5); rc = 0; break;
        case CLARUS_T_AV: if (c.y == 100) v = 0; rc = 0; break;       /* 8.3 */
        default: rc = 0; break;
        }
        if (rc != 0)
            return rc;
        p->v = v;
    }
    return n;
}

/* ---- voice codes (model/voice.h) --------------------------------------------------------------- */

bool clarus_voice_coded(const clarus_voice_state *st)
{
    return st->v[0] != 0 || st->v[4] != 0 || st->v[5] != 0;
}

static int idle_of(const clarus_langdata *L, const vc *c, int track, int32_t *out)
{
    switch (track) {
    case CLARUS_T_OQ: *out = idle_oq(c); return 0;
    case CLARUS_T_TL: *out = idle_tl(c); return 0;
    case CLARUS_T_AH: *out = idle_ah(c); return 0;
    case CLARUS_T_DI: *out = tdiv(2 * c->r, 5); return 0;
    case CLARUS_T_B1: case CLARUS_T_B2: case CLARUS_T_B3: case CLARUS_T_B4: case CLARUS_T_B5:
        return idle_at(L, c->cls, track - CLARUS_T_B1 + 1, out);
    case CLARUS_T_F4: case CLARUS_T_F5:
        return idle_at(L, c->g ? CLS_FEMALE : CLS_MALE, track - CLARUS_T_F4 + 6, out);
    default:
        return CLARUS_E_ARG;
    }
}

int clarus_voice_code(const clarus_langdata *L, const clarus_voice_state *st, int track, int form,
                   int32_t k, int32_t cc, int32_t d, int32_t *out)
{
    vc c;
    int rc, flags = form >> 4;
    int32_t v, idle;

    if ((rc = voice_class(L, st, &c)) != 0)
        return rc;
    switch (form & 15) {
    case CLARUS_VC_KEEP:
        v = d;
        break;
    case CLARUS_VC_ABS:
        v = k;
        break;
    case CLARUS_VC_LIN: {
        int32_t B = d, T;
        if (flags & CLARUS_VC_IDLE_BASE) {
            vc ci = c;
            if (flags & CLARUS_VC_IDLE_11K)
                ci.SR = 11025;          /* the idle value without the 8,000 Hz factor (8.2) */
            if ((rc = idle_of(L, &ci, track, &B)) != 0)
                return rc;
            if (((flags & CLARUS_VC_IDLE_ZERO) && B == 0) || ((flags & CLARUS_VC_IDLE_LOW) && B < 10)) {
                v = 0;
                break;
            }
            if (flags & (CLARUS_VC_IDLE_OWN | CLARUS_VC_FLOOR)) {
                /* c is a value here, not a step of the tilt */
                v = B == 0 ? cc : imax((flags & CLARUS_VC_FLOOR) ? cc : 0, B + k);
                break;
            }
        }
        T = c.g ? tdiv(36 * c.y, 100) : tdiv(35 * c.y, 100);
        if (c.g && c.SR == 8000 && !(flags & CLARUS_VC_TILT_11K))
            T = tdiv(8 * T, 10);
        v = imax(0, B + k + tdiv(cc * T, 40));
        break;
    }
    case CLARUS_VC_THIRD:
        if ((rc = idle_of(L, &c, track, &idle)) != 0)
            return rc;
        v = tdiv(idle, 3);
        break;
    case CLARUS_VC_BREATH: {
        vc ci = c;
        if ((c.g ? tdiv(36 * c.y, 100) : tdiv(35 * c.y, 100)) == 0) {
            v = d;
            break;
        }
        if (flags & CLARUS_VC_IDLE_11K)
            ci.SR = 11025;
        if ((rc = idle_of(L, &ci, track, &idle)) != 0)
            return rc;
        v = imax(0, d + k + tdiv(idle + cc, 10));
        break;
    }
    default:
        return CLARUS_E_ARG;
    }
    if (track >= CLARUS_T_F1 && track <= CLARUS_T_F5) {
        if ((flags & CLARUS_VC_UNMAPPED) && (form & 15) != CLARUS_VC_ABS) {
            /* the 8,000 Hz pair: head size, no more than the gender's idle value, the caps */
            if (track >= CLARUS_T_F4) {
                if ((rc = idle_of(L, &c, track, &idle)) != 0)
                    return rc;
                v = imin(head_size(&c, v), idle);
            } else {
                v = head_size(&c, v);
            }
            if (c.SR == 8000) {
                if (track == CLARUS_T_F3)
                    v = imin(v, 3600);
                if (track == CLARUS_T_F4)
                    v = imin(v, 3900);
            }
            *out = v;
            return 0;
        }
        return formant_law(L, &c, track - CLARUS_T_F1 + 1, v, out);
    }
    if (track >= CLARUS_T_B1 && track <= CLARUS_T_B5)
        v = bandwidth_rows(&c, track - CLARUS_T_B1 + 1, v);
    *out = v;
    return 0;
}

/* ---- pitch ------------------------------------------------------------------------------------- */

int clarus_voice_ref_pitch(const clarus_langdata *L, int b)
{
    if (b < 0 || b > 100)
        return CLARUS_E_ARG;
    return clarus_pitch_ref[later_lineage(L) ? 1 : 0][b];
}

int clarus_voice_pitch_frame(const clarus_langdata *L, int b, int f, clarus_voice_pitch *out)
{
    int R = clarus_voice_ref_pitch(L, b);

    if (R < 0 || f < 0 || f > 100)
        return CLARUS_E_ARG;
    out->R = R;
    out->W = tdiv((int64_t)f * R, 100);
    out->B0 = R - tdiv(9 * (int64_t)out->W, 10);
    out->Fmin = tdiv(R, 2);
    return 0;
}

/* 4.3: the logarithm table of 1/2048 of a natural logarithm: round(2048 ln(16 i)), with 0 at 0,
   generated at build time (clarus_pitch_log16, model/pitch.h). */
static int32_t log_table(int i)
{
    return clarus_pitch_log16[i];
}

static int32_t log_of(int32_t u)               /* lambda(u), interpolated between sixteenths */
{
    int i = u / 16, j = u % 16;
    int32_t a = log_table(i);

    return j == 0 ? a : a + fdiv((int64_t)(log_table(i + 1) - a) * j, 16);
}

int clarus_voice_pitch_target(const clarus_voice_pitch *p, int h, int x, int n)
{
    int32_t D, E, rho, k, floor_;

    if (n < 1 || x < 0)
        return CLARUS_E_ARG;
    if (p->W == 0)                              /* f = 0: a monotone at the reference pitch */
        return p->R;
    D = imin(3 * n, p->Fmin);
    E = p->B0 - D > 0 ? p->B0 - D : 20;
    if (p->B0 < 1 || p->B0 > 4184 || E > 4184)
        return CLARUS_E_ARG;
    rho = tdiv((int64_t)log_of(p->B0) - log_of(E), n);
    {
        int64_t prod = (int64_t)rho * x;
        k = prod < 0 ? 0 : prod > 127 ? 127 : (int32_t)prod;
    }
    if (E == p->B0 || rho == 0) {
        floor_ = p->B0;
    } else {
        int32_t e = clarus_pitch_exp[k];        /* round(16384 e^(-k / 2048)), k <= 127 */
        floor_ = fdiv((int64_t)e * p->B0, 16384);
    }
    return imax(p->Fmin, floor_ + tdiv((int64_t)h * p->W, 100));
}
