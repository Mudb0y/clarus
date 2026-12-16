/*
 * text/g2p.c -- fixed-point Q12 2-layer residual BiGRU + Exact-1-Primary Linear-Chain CRF
 * grapheme-to-phoneme and word-level stress engine ("lts" section version 3).
 *
 * Pure C11 integer arithmetic (zero floating point, zero libm, zero VLAs, < 4 KiB stack frames),
 * thread-safe and reentrant with zero mutable global state. Every header offset, matrix dimension,
 * scale, chunk index, and loop budget is checked so corrupted or hostile inputs return
 * CLARUS_E_DATA / CLARUS_E_LIMIT without out-of-bounds access or undefined behavior.
 *
 * Layer 4. Contract: text/lex.h, text/lex_int.h, text/lexdata.h.
 */
#include <stdlib.h>
#include <string.h>

#include "base/scratch.h"
#include "text/lex.h"
#include "text/lex_int.h"

/* ---- Exact Q12 (1.0 = 4096) sigmoid & tanh lookup tables over [-8.0, +8.0] step 1/16 ------------ */

static const int16_t g2p_lut_sig[257] = {
        1,     1,     2,     2,     2,     2,     2,     2,     2,     2,     3,     3,     3,     3,     3,     4,
        4,     4,     4,     5,     5,     5,     5,     6,     6,     7,     7,     7,     8,     8,     9,    10,
       10,    11,    11,    12,    13,    14,    15,    16,    17,    18,    19,    20,    21,    23,    24,    26,
       27,    29,    31,    33,    35,    37,    40,    42,    45,    48,    51,    54,    58,    61,    65,    69,
       74,    78,    83,    89,    94,   100,   106,   113,   120,   128,   136,   144,   153,   162,   172,   183,
      194,   206,   219,   232,   246,   261,   277,   293,   311,   329,   349,   369,   391,   413,   437,   462,
      488,   516,   545,   575,   606,   639,   674,   710,   747,   786,   827,   869,   912,   957,  1004,  1052,
     1102,  1153,  1205,  1259,  1314,  1370,  1428,  1487,  1546,  1607,  1668,  1731,  1793,  1857,  1920,  1984,
     2048,  2112,  2176,  2239,  2303,  2365,  2428,  2489,  2550,  2609,  2668,  2726,  2782,  2837,  2891,  2943,
     2994,  3044,  3092,  3139,  3184,  3227,  3269,  3310,  3349,  3386,  3422,  3457,  3490,  3521,  3551,  3580,
     3608,  3634,  3659,  3683,  3705,  3727,  3747,  3767,  3785,  3803,  3819,  3835,  3850,  3864,  3877,  3890,
     3902,  3913,  3924,  3934,  3943,  3952,  3960,  3968,  3976,  3983,  3990,  3996,  4002,  4007,  4013,  4018,
     4022,  4027,  4031,  4035,  4038,  4042,  4045,  4048,  4051,  4054,  4056,  4059,  4061,  4063,  4065,  4067,
     4069,  4070,  4072,  4073,  4075,  4076,  4077,  4078,  4079,  4080,  4081,  4082,  4083,  4084,  4085,  4085,
     4086,  4086,  4087,  4088,  4088,  4089,  4089,  4089,  4090,  4090,  4091,  4091,  4091,  4091,  4092,  4092,
     4092,  4092,  4093,  4093,  4093,  4093,  4093,  4094,  4094,  4094,  4094,  4094,  4094,  4094,  4094,  4095,
     4095,
};

static const int16_t g2p_lut_tanh[257] = {
    -4096, -4096, -4096, -4096, -4096, -4096, -4096, -4096, -4096, -4096, -4096, -4096, -4096, -4096, -4096, -4096,
    -4096, -4096, -4096, -4096, -4096, -4096, -4096, -4096, -4096, -4096, -4096, -4096, -4096, -4096, -4096, -4096,
    -4096, -4096, -4096, -4096, -4096, -4096, -4096, -4096, -4096, -4096, -4096, -4096, -4096, -4096, -4096, -4096,
    -4096, -4096, -4096, -4095, -4095, -4095, -4095, -4095, -4095, -4095, -4095, -4095, -4094, -4094, -4094, -4094,
    -4093, -4093, -4092, -4092, -4091, -4091, -4090, -4089, -4089, -4088, -4086, -4085, -4084, -4082, -4080, -4078,
    -4076, -4073, -4070, -4067, -4063, -4058, -4053, -4048, -4041, -4034, -4026, -4016, -4006, -3994, -3981, -3966,
    -3949, -3929, -3908, -3883, -3856, -3825, -3790, -3751, -3707, -3659, -3604, -3543, -3475, -3399, -3315, -3222,
    -3119, -3007, -2883, -2748, -2602, -2443, -2272, -2088, -1893, -1686, -1468, -1240, -1003,  -759,  -509,  -256,
        0,   256,   509,   759,  1003,  1240,  1468,  1686,  1893,  2088,  2272,  2443,  2602,  2748,  2883,  3007,
     3119,  3222,  3315,  3399,  3475,  3543,  3604,  3659,  3707,  3751,  3790,  3825,  3856,  3883,  3908,  3929,
     3949,  3966,  3981,  3994,  4006,  4016,  4026,  4034,  4041,  4048,  4053,  4058,  4063,  4067,  4070,  4073,
     4076,  4078,  4080,  4082,  4084,  4085,  4086,  4088,  4089,  4089,  4090,  4091,  4091,  4092,  4092,  4093,
     4093,  4094,  4094,  4094,  4094,  4095,  4095,  4095,  4095,  4095,  4095,  4095,  4095,  4095,  4096,  4096,
     4096,  4096,  4096,  4096,  4096,  4096,  4096,  4096,  4096,  4096,  4096,  4096,  4096,  4096,  4096,  4096,
     4096,  4096,  4096,  4096,  4096,  4096,  4096,  4096,  4096,  4096,  4096,  4096,  4096,  4096,  4096,  4096,
     4096,  4096,  4096,  4096,  4096,  4096,  4096,  4096,  4096,  4096,  4096,  4096,  4096,  4096,  4096,  4096,
     4096,
};

/* ---- Safe integer helpers ----------------------------------------------------------------------- */

static inline int16_t ld_i16(const uint8_t *p)
{
    uint16_t u = (uint16_t)clarus_ld_u16(p);

    return u < 0x8000u ? (int16_t)u : (int16_t)((int32_t)u - 0x10000);
}

static inline int32_t asr64(int64_t x, unsigned sh)
{
    int64_t r;

    if (x >= 0) {
        r = (int64_t)((uint64_t)x >> sh);
    } else {
        uint64_t ax = (uint64_t)(-(x + 1)) + 1u;
        uint64_t mask = ((uint64_t)1u << sh) - 1u;

        r = -(int64_t)((ax + mask) >> sh);
    }
    if (r > 1000000000LL) return 1000000000;
    if (r < -1000000000LL) return -1000000000;
    return (int32_t)r;
}

static inline int16_t clamp16(int32_t x)
{
    if (x > 32767) return 32767;
    if (x < -32767) return -32767;
    return (int16_t)x;
}

static inline int16_t q12_interp(const int16_t *lut, int64_t x_q12)
{
    int32_t u;
    unsigned idx, frac;

    if (x_q12 <= -32768) return lut[0];
    if (x_q12 >= 32768) return lut[256];
    u = (int32_t)x_q12 + 32768;
    idx = (unsigned)u >> 8;
    frac = (unsigned)u & 255u;
    return (int16_t)(lut[idx] + asr64((int64_t)(lut[idx + 1] - lut[idx]) * (int64_t)frac, 8));
}

/* ---- Matrix offsets derived from header dimensions ---------------------------------------------- */

typedef struct g2p_layout {
    uint32_t s_off[CLARUS_LT_V3_NMATS];  /* scale index (in int16 units) for each matrix            */
    uint32_t w_off[CLARUS_LT_V3_NMATS];  /* weight byte offset for each matrix                      */
    uint32_t rows[CLARUS_LT_V3_NMATS];
    uint32_t cols[CLARUS_LT_V3_NMATS];
    uint32_t b_off[CLARUS_LT_V3_NVECS];  /* bias index (in int16 units) for each bias vector        */
    uint32_t blen[CLARUS_LT_V3_NVECS];
    uint32_t n_scales, n_biases, n_weights;
} g2p_layout;

enum {
    G2P_M_EMB = 0,
    G2P_M_WX1F, G2P_M_WH1F,
    G2P_M_WX1B, G2P_M_WH1B,
    G2P_M_WX2F, G2P_M_WH2F,
    G2P_M_WX2B, G2P_M_WH2B,
    G2P_M_WOUT, G2P_M_TRANS
};

enum {
    G2P_B_1F = 0, G2P_B_1B, G2P_B_2F, G2P_B_2B, G2P_B_OUT
};

static bool g2p_compute_layout(const clarus_lt_view *v, g2p_layout *l)
{
    uint32_t nc = v->g2p_nchunks;
    uint32_t de = v->g2p_d_emb;
    uint32_t h1 = v->g2p_h1;
    uint32_t h2 = v->g2p_h2;
    uint32_t dm = v->g2p_d_meta;
    uint32_t vc = v->g2p_vocab_ch;
    uint32_t din, dh1, dh2;
    uint64_t so = 0, wo = 0, bo = 0;

    if (v->g2p_schema != CLARUS_LT_V3_SCHEMA) return false;
    if (nc == 0 || nc > CLARUS_LT_V3_CHUNKS_MAX) return false;
    if (de == 0 || de > CLARUS_LT_V3_D_EMB_MAX) return false;
    if (h1 == 0 || h1 > CLARUS_LT_V3_H_MAX || h2 != h1) return false;
    if (dm != CLARUS_LT_V3_D_META || vc != CLARUS_LT_V3_VOCAB_CH) return false;

    din = 3u * de + dm;
    dh1 = 2u * h1;
    dh2 = 2u * h2;

    l->rows[G2P_M_EMB]   = vc;       l->cols[G2P_M_EMB]   = de;
    l->rows[G2P_M_WX1F]  = 3u * h1;  l->cols[G2P_M_WX1F]  = din;
    l->rows[G2P_M_WH1F]  = 3u * h1;  l->cols[G2P_M_WH1F]  = h1;
    l->rows[G2P_M_WX1B]  = 3u * h1;  l->cols[G2P_M_WX1B]  = din;
    l->rows[G2P_M_WH1B]  = 3u * h1;  l->cols[G2P_M_WH1B]  = h1;
    l->rows[G2P_M_WX2F]  = 3u * h2;  l->cols[G2P_M_WX2F]  = dh1;
    l->rows[G2P_M_WH2F]  = 3u * h2;  l->cols[G2P_M_WH2F]  = h2;
    l->rows[G2P_M_WX2B]  = 3u * h2;  l->cols[G2P_M_WX2B]  = dh1;
    l->rows[G2P_M_WH2B]  = 3u * h2;  l->cols[G2P_M_WH2B]  = h2;
    l->rows[G2P_M_WOUT]  = nc;       l->cols[G2P_M_WOUT]  = dh2;
    l->rows[G2P_M_TRANS] = nc + 1u;  l->cols[G2P_M_TRANS] = nc;

    for (unsigned m = 0; m < CLARUS_LT_V3_NMATS; m++) {
        l->s_off[m] = (uint32_t)so;
        l->w_off[m] = (uint32_t)wo;
        so += l->rows[m];
        wo += (uint64_t)l->rows[m] * (uint64_t)l->cols[m];
    }

    l->blen[G2P_B_1F]  = 3u * h1;
    l->blen[G2P_B_1B]  = 3u * h1;
    l->blen[G2P_B_2F]  = 3u * h2;
    l->blen[G2P_B_2B]  = 3u * h2;
    l->blen[G2P_B_OUT] = nc;
    for (unsigned b = 0; b < CLARUS_LT_V3_NVECS; b++) {
        l->b_off[b] = (uint32_t)bo;
        bo += l->blen[b];
    }
    if (so > UINT32_MAX || bo > UINT32_MAX || wo > UINT32_MAX) return false;
    l->n_scales  = (uint32_t)so;
    l->n_biases  = (uint32_t)bo;
    l->n_weights = (uint32_t)wo;
    return true;
}

static bool span_ok(uint32_t total, uint32_t off, uint64_t len)
{
    return off >= CLARUS_LT_V3_HEADER && off <= total && len <= (uint64_t)(total - off);
}

/* ---- Open, validate, budget --------------------------------------------------------------------- */

int clarus_g2p_open(clarus_lt_view *v, const void *sec, size_t n)
{
    const uint8_t *p = sec;
    g2p_layout     lay;
    uint32_t       size;

    if (v == NULL || p == NULL) return CLARUS_E_ARG;
    if (n < CLARUS_LT_V3_HEADER || memcmp(p, CLARUS_LT_MAGIC, 4) != 0) return CLARUS_E_DATA;
    if (clarus_ld_u32(p + 4) != CLARUS_LT_VERSION_V3) return CLARUS_E_DATA;
    size = clarus_ld_u32(p + 8);
    if (size < CLARUS_LT_V3_HEADER || size > n) return CLARUS_E_DATA;

    memset(v, 0, sizeof *v);
    v->p               = p;
    v->size            = size;
    v->version         = CLARUS_LT_VERSION_V3;
    v->nset            = 1;
    v->g2p_schema      = p[12];
    v->g2p_nchunks     = p[13];
    v->g2p_d_emb       = p[14];
    v->g2p_h1          = p[15];
    v->g2p_h2          = p[16];
    v->g2p_d_meta      = p[17];
    v->g2p_vocab_ch    = p[18];
    v->g2p_budget      = clarus_ld_u32(p + 20);
    v->g2p_off_vocab   = clarus_ld_u32(p + 24);
    v->g2p_off_scales  = clarus_ld_u32(p + 28);
    v->g2p_off_biases  = clarus_ld_u32(p + 32);
    v->g2p_off_weights = clarus_ld_u32(p + 36);
    v->g2p_n_scales    = clarus_ld_u32(p + 40);
    v->g2p_n_biases    = clarus_ld_u32(p + 44);
    v->g2p_n_weights   = clarus_ld_u32(p + 48);

    if (p[19] != 0 || v->g2p_budget == 0) return CLARUS_E_DATA;
    for (unsigned i = 52; i < CLARUS_LT_V3_HEADER; i++)
        if (p[i] != 0) return CLARUS_E_DATA;
    if (!g2p_compute_layout(v, &lay)) return CLARUS_E_DATA;
    if (v->g2p_n_scales != lay.n_scales || v->g2p_n_biases != lay.n_biases || v->g2p_n_weights != lay.n_weights)
        return CLARUS_E_DATA;

    if (!span_ok(size, v->g2p_off_vocab, (uint64_t)v->g2p_nchunks * CLARUS_LT_V3_CHUNK_REC + 26u))
        return CLARUS_E_DATA;
    if (!span_ok(size, v->g2p_off_scales, (uint64_t)lay.n_scales * 2u)) return CLARUS_E_DATA;
    if (!span_ok(size, v->g2p_off_biases, (uint64_t)lay.n_biases * 2u)) return CLARUS_E_DATA;
    if (!span_ok(size, v->g2p_off_weights, (uint64_t)lay.n_weights)) return CLARUS_E_DATA;
    return 0;
}

int clarus_g2p_validate(const clarus_lt_view *v)
{
    g2p_layout     lay;
    uint32_t       nc, lmap_off, list_off, tot_lc = 0;
    const uint8_t *vocab;

    if (v == NULL || v->version != CLARUS_LT_VERSION_V3) return CLARUS_E_ARG;
    if (!g2p_compute_layout(v, &lay)) return CLARUS_E_DATA;
    nc = v->g2p_nchunks;
    vocab = v->p + v->g2p_off_vocab;

    for (uint32_t i = 0; i < nc; i++) {
        const uint8_t *rec = vocab + i * CLARUS_LT_V3_CHUNK_REC;

        if (rec[0] > CLARUS_LT_V3_CHUNK_STR || rec[1] > 1u) return CLARUS_E_DATA;
        for (unsigned k = 0; k < rec[0]; k++)
            if (rec[2u + k] == 0) return CLARUS_E_DATA;
    }
    lmap_off = v->g2p_off_vocab + nc * CLARUS_LT_V3_CHUNK_REC;
    if (!span_ok(v->size, lmap_off, 26u)) return CLARUS_E_DATA;
    for (unsigned ch = 0; ch < 26u; ch++) {
        uint8_t cnt = v->p[lmap_off + ch];

        if (cnt == 0 || cnt > CLARUS_LT_V3_LCHUNKS_MAX) return CLARUS_E_DATA;
        tot_lc += cnt;
    }
    list_off = lmap_off + 26u;
    if (!span_ok(v->size, list_off, tot_lc)) return CLARUS_E_DATA;
    for (uint32_t i = 0; i < tot_lc; i++)
        if (v->p[list_off + i] >= nc) return CLARUS_E_DATA;

    for (uint32_t i = 0; i < lay.n_scales; i++) {
        int16_t sc = ld_i16(v->p + v->g2p_off_scales + i * 2u);

        if (sc <= 0) return CLARUS_E_DATA;
    }
    return 0;
}

uint32_t clarus_g2p_budget(const clarus_lt_view *v, size_t n)
{
    uint64_t per, b;

    if (v == NULL || v->version != CLARUS_LT_VERSION_V3) return 0;
    if (n >= CLARUS_LTS_BUDGET_CEIL) return CLARUS_LTS_BUDGET_CEIL;
    per = v->g2p_budget != 0 ? v->g2p_budget : 64u;
    b = per * (uint64_t)n;
    if (b < 1u) b = 1u;
    return b > CLARUS_LTS_BUDGET_CEIL ? CLARUS_LTS_BUDGET_CEIL : (uint32_t)b;
}

/* ---- Orthographic syllable analysis (exact integer mirror of trainer) --------------------------- */

static bool g2p_is_vowel(uint8_t c)
{
    return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' || c == 'y';
}

static bool g2p_in(uint8_t c, const char *s)
{
    return c != 0 && strchr(s, (int)c) != NULL;
}

static bool g2p_is_onset2(uint8_t a, uint8_t b)
{
    if (b == 'r' && g2p_in(a, "pbtkdgfc")) return true;
    if (b == 'l' && g2p_in(a, "pbkgfc")) return true;
    if (b == 'h' && g2p_in(a, "tcspwg")) return true;
    if (a == 'q' && b == 'u') return true;
    return false;
}

static bool g2p_is_hiatus(uint8_t a, uint8_t b)
{
    if (a == 'i' && (b == 'a' || b == 'o' || b == 'u')) return true;
    if (a == 'e' && b == 'o') return true;
    if (a == 'u' && (b == 'a' || b == 'o')) return true;
    if (a == 'a' && b == 'o') return true;
    return false;
}

typedef struct g2p_meta {
    uint8_t ng;
    uint8_t ga[CLARUS_LT_V3_WORD_MAX];
    uint8_t gb[CLARUS_LT_V3_WORD_MAX];
    uint8_t heavy[CLARUS_LT_V3_WORD_MAX];
    uint8_t dbl_coda[CLARUS_LT_V3_WORD_MAX];
    uint8_t hiatus[CLARUS_LT_V3_WORD_MAX];
    uint8_t pos_g[CLARUS_LT_V3_WORD_MAX];
    uint8_t penult_heavy;
    uint8_t has_vowel;
} g2p_meta;

static void g2p_analyze(const uint8_t *w, unsigned n, g2p_meta *m)
{
    uint8_t  is_v[CLARUS_LT_V3_WORD_MAX];
    uint8_t  is_syl_l[CLARUS_LT_V3_WORD_MAX];
    unsigned raw_v = 0, ng = 0, i, g, cg;
    bool     has_cle;

    memset(m, 0, sizeof *m);
    memset(is_syl_l, 0, sizeof is_syl_l);
    for (i = 0; i < n; i++) {
        bool v = g2p_is_vowel(w[i]);

        if (i == 0 && w[0] == 'y' && n > 1u && g2p_is_vowel(w[1])) v = false;
        if (i > 0 && w[i - 1] == 'q' && w[i] == 'u' && i + 1u < n && g2p_is_vowel(w[i + 1])) v = false;
        is_v[i] = v ? 1u : 0u;
        if (v) raw_v++;
    }
    m->has_vowel = raw_v > 0 ? 1u : 0u;

    has_cle = (n >= 3u && w[n - 1] == 'e' && w[n - 2] == 'l' && !is_v[n - 3]);
    if (raw_v >= 2u) {
        if (has_cle) {
            is_v[n - 1] = 0;
            is_syl_l[n - 2] = 1;
        } else if (n >= 3u && w[n - 1] == 'e' && !is_v[n - 2]) {
            is_v[n - 1] = 0;
        } else if (n >= 4u && w[n - 1] == 'd' && w[n - 2] == 'e' && !is_v[n - 3] &&
                   w[n - 3] != 't' && w[n - 3] != 'd' && !(w[n - 3] == 'l' && n >= 5u && !is_v[n - 4])) {
            is_v[n - 2] = 0;
        } else if (n >= 4u && w[n - 1] == 's' && w[n - 2] == 'e' && !is_v[n - 3] &&
                   !g2p_in(w[n - 3], "szxcg") &&
                   !(w[n - 3] == 'h' && n >= 5u && (w[n - 4] == 'c' || w[n - 4] == 's')) &&
                   !(w[n - 3] == 'l' && n >= 5u && !is_v[n - 4])) {
            is_v[n - 2] = 0;
        }
    }

    for (i = 0; i < n;) {
        if (is_v[i] || is_syl_l[i]) {
            unsigned start = i;

            if (is_syl_l[i]) {
                i++;
            } else {
                i++;
                while (i < n && is_v[i]) {
                    bool is_pal_i = (w[i - 1] == 'i' && start > 0 && g2p_in(w[start - 1], "tcgs") &&
                                     (w[i] == 'o' || w[i] == 'a' || w[i] == 'u'));
                    bool is_ean = (w[i - 1] == 'e' && w[i] == 'a' && i + 1u < n &&
                                   (w[i + 1] == 'n' || w[i + 1] == 'l') && i + 2u == n);
                    if ((!is_pal_i && g2p_is_hiatus(w[i - 1], w[i])) || is_ean)
                        break;
                    i++;
                }
            }
            m->ga[ng] = (uint8_t)start;
            m->gb[ng] = (uint8_t)i;
            ng++;
        } else {
            i++;
        }
    }
    if (ng == 0) {
        m->ga[0] = 0;
        m->gb[0] = 1;
        ng = 1;
    }
    m->ng = (uint8_t)ng;

    for (g = 0; g < ng; g++) {
        unsigned end = m->gb[g];
        unsigned next_start = (g + 1u < ng) ? m->ga[g + 1] : n;
        unsigned cc = next_start - end;
        unsigned vlen = end - m->ga[g];
        bool     h;

        if (g + 1u == ng && end < n && w[n - 1] == 'e' && !is_v[n - 1] && !(n >= 2u && is_syl_l[n - 2]))
            if (cc > 0) cc--;
        if (cc >= 2u && end + 1u < n && w[end] == w[end + 1]) m->dbl_coda[g] = 1;
        if (g + 1u < ng && m->ga[g + 1] == end) {
            m->hiatus[g] = 1;
            m->hiatus[g + 1] = 1;
        }
        h = (vlen >= 2u);
        if (cc >= 2u && (cc >= 3u || m->dbl_coda[g] || !g2p_is_onset2(w[end], w[end + 1])))
            h = true;
        if (g + 1u == ng) {
            if (cc >= 2u) h = true;
            if (n >= 3u && w[n - 1] == 'e' && !is_v[n - 1] && !is_syl_l[n - 2] && cc == 1u)
                h = true;
        }
        m->heavy[g] = h ? 1u : 0u;
    }
    m->penult_heavy = (ng >= 2u) ? m->heavy[ng - 2] : 0u;
    cg = 0;
    for (i = 0; i < n; i++) {
        while (cg + 1u < ng && i >= m->ga[cg + 1]) cg++;
        m->pos_g[i] = (uint8_t)cg;
    }
}

/* ---- Fixed-point Q12 GRU forward & Exact-1-Primary Viterbi -------------------------------------- */

static int32_t g2p_qdot(const clarus_lt_view *v, const g2p_layout *lay, unsigned mat,
                        unsigned row, const int16_t *x)
{
    unsigned       cols = lay->cols[mat];
    const uint8_t *wptr = v->p + v->g2p_off_weights + lay->w_off[mat] + (uint32_t)row * cols;
    int16_t        sc   = ld_i16(v->p + v->g2p_off_scales + (lay->s_off[mat] + row) * 2u);
    int32_t        acc  = 0;
    unsigned       k    = 0;

    /* cols <= 2*H_MAX (256), |w| <= 128, |x| <= 32767 -> |acc| <= 1.07e9 < INT32_MAX. */
    for (; k + 4u <= cols; k += 4u) {
        acc += (int32_t)(int8_t)wptr[k]      * (int32_t)x[k]
             + (int32_t)(int8_t)wptr[k + 1u] * (int32_t)x[k + 1u]
             + (int32_t)(int8_t)wptr[k + 2u] * (int32_t)x[k + 2u]
             + (int32_t)(int8_t)wptr[k + 3u] * (int32_t)x[k + 3u];
    }
    for (; k < cols; k++)
        acc += (int32_t)(int8_t)wptr[k] * (int32_t)x[k];
    return asr64((int64_t)acc * (int64_t)sc, 14);
}

/* g2p_gru_dir's state, room clarus_g2p_exec takes from the scratch stack (base/scratch.h). */
typedef struct g2p_gru_tmp {
    int16_t hprev[CLARUS_LT_V3_H_MAX];
    int16_t z[CLARUS_LT_V3_H_MAX];
    int16_t r[CLARUS_LT_V3_H_MAX];
    int16_t rh[CLARUS_LT_V3_H_MAX];
} g2p_gru_tmp;

static int g2p_gru_dir(const clarus_lt_view *v, const g2p_layout *lay,
                       const int16_t *x, unsigned T, unsigned din, unsigned H, int dir,
                       unsigned m_wx, unsigned m_wh, unsigned b_idx,
                       int16_t *h_out, uint32_t *steps, uint32_t budget, g2p_gru_tmp *gt)
{
    int16_t       *hprev = gt->hprev;
    int16_t       *z     = gt->z;
    int16_t       *r     = gt->r;
    int16_t       *rh    = gt->rh;
    const uint8_t *bbase = v->p + v->g2p_off_biases + lay->b_off[b_idx] * 2u;

    memset(hprev, 0, (size_t)H * sizeof(int16_t));
    for (unsigned step = 0; step < T; step++) {
        unsigned       t  = dir > 0 ? step : (T - 1u - step);
        const int16_t *xt = x + (size_t)t * din;
        int16_t       *ht = h_out + (size_t)t * H;

        if (*steps >= budget) return CLARUS_E_LIMIT;
        (*steps)++;

        for (unsigned j = 0; j < H; j++) {
            int64_t sz = (int64_t)ld_i16(bbase + j * 2u)
                       + (int64_t)g2p_qdot(v, lay, m_wx, j, xt)
                       + (int64_t)g2p_qdot(v, lay, m_wh, j, hprev);
            int64_t sr = (int64_t)ld_i16(bbase + (H + j) * 2u)
                       + (int64_t)g2p_qdot(v, lay, m_wx, H + j, xt)
                       + (int64_t)g2p_qdot(v, lay, m_wh, H + j, hprev);

            z[j] = q12_interp(g2p_lut_sig, sz);
            r[j] = q12_interp(g2p_lut_sig, sr);
            rh[j] = clamp16(asr64((int64_t)r[j] * (int64_t)hprev[j], 12));
        }
        for (unsigned j = 0; j < H; j++) {
            int64_t sn = (int64_t)ld_i16(bbase + (2u * H + j) * 2u)
                       + (int64_t)g2p_qdot(v, lay, m_wx, 2u * H + j, xt)
                       + (int64_t)g2p_qdot(v, lay, m_wh, 2u * H + j, rh);
            int16_t nv = q12_interp(g2p_lut_tanh, sn);
            int64_t hv = (int64_t)(4096 - z[j]) * (int64_t)nv + (int64_t)z[j] * (int64_t)hprev[j];

            ht[j] = clamp16(asr64(hv, 12));
        }
        memcpy(hprev, ht, (size_t)H * sizeof(int16_t));
    }
    return 0;
}

static unsigned g2p_ch_idx(const uint8_t *w, unsigned T, int pos)
{
    if (pos < 0) return 26u;
    if ((unsigned)pos >= T) return 27u;
    return (unsigned)(w[pos] - 'a');
}

/* Builds the (3*d_emb + d_meta) Q12 input vector for all T letters. */
static void g2p_build_inputs(const clarus_lt_view *v, const g2p_layout *lay,
                             const uint8_t *w, unsigned T, const g2p_meta *m, int16_t *x0)
{
    unsigned       de   = v->g2p_d_emb;
    unsigned       din  = 3u * de + v->g2p_d_meta;
    const uint8_t *ew   = v->p + v->g2p_off_weights + lay->w_off[G2P_M_EMB];
    const uint8_t *esc  = v->p + v->g2p_off_scales + lay->s_off[G2P_M_EMB] * 2u;

    for (unsigned t = 0; t < T; t++) {
        int16_t *dst = x0 + (size_t)t * din;
        unsigned cs[3];
        unsigned g, ge, ngc;
        bool     mag_e;

        cs[0] = g2p_ch_idx(w, T, (int)t - 1);
        cs[1] = g2p_ch_idx(w, T, (int)t);
        cs[2] = g2p_ch_idx(w, T, (int)t + 1);
        for (unsigned p = 0; p < 3u; p++) {
            unsigned c = cs[p];
            int16_t  sc = ld_i16(esc + c * 2u);

            for (unsigned j = 0; j < de; j++) {
                int8_t q = (int8_t)ew[c * de + j];
                dst[p * de + j] = clamp16(asr64((int64_t)q * (int64_t)sc, 2));
            }
        }
        g = m->pos_g[t];
        ge = (unsigned)(m->ng - 1u - g);
        if (ge > 5u) ge = 5u;
        ngc = m->ng > 6u ? 6u : (unsigned)m->ng;
        mag_e = (t + 2u == T - 1u && !g2p_is_vowel(w[t + 1]) && w[T - 1] == 'e')
             || (t + 3u == T - 1u && !g2p_is_vowel(w[t + 1]) && w[t + 2] == 'e' &&
                 (w[T - 1] == 's' || w[T - 1] == 'd'));

        dst[3u * de + 0] = g2p_is_vowel(w[t]) ? 4096 : -4096;
        dst[3u * de + 1] = t == 0 ? 4096 : (t + 1u == T ? -4096 : 0);
        dst[3u * de + 2] = (int16_t)((4096 * (int32_t)g) / (int32_t)m->ng);
        dst[3u * de + 3] = (int16_t)((4096 * (int32_t)ge) / 5);
        dst[3u * de + 4] = (int16_t)((4096 * (int32_t)ngc) / 6);
        dst[3u * de + 5] = m->heavy[g] ? 4096 : -4096;
        dst[3u * de + 6] = m->penult_heavy ? 4096 : -4096;
        dst[3u * de + 7] = m->dbl_coda[g] ? 4096 : -4096;
        dst[3u * de + 8] = m->hiatus[g] ? 4096 : -4096;
        dst[3u * de + 9] = mag_e ? 4096 : -4096;
    }
}

static bool g2p_chunk_has_stress(const uint8_t *rec)
{
    for (unsigned i = 0; i < rec[0]; i++)
        if (rec[2u + i] >= '0' && rec[2u + i] <= '2') return true;
    return false;
}

/* g2p_viterbi's scores and input vector, room clarus_g2p_exec takes from the scratch stack
   (base/scratch.h). */
typedef struct g2p_viterbi_tmp {
    int64_t dp_prev[CLARUS_LT_V3_LCHUNKS_MAX][2];
    int64_t dp_cur[CLARUS_LT_V3_LCHUNKS_MAX][2];
    int16_t vt[2u * CLARUS_LT_V3_H_MAX];
} g2p_viterbi_tmp;

/* Exact-1-Primary Viterbi decoding over the per-letter candidate chunks. */
static int g2p_viterbi(const clarus_lt_view *v, const g2p_layout *lay,
                       const uint8_t *w, unsigned T, const g2p_meta *m,
                       const int16_t *u1, const int16_t *h2f, const int16_t *h2b,
                       uint8_t *out_cid, uint32_t *steps, uint32_t budget, g2p_viterbi_tmp *vtmp)
{
    const int64_t  NEG_INF  = -((int64_t)1 << 60);
    unsigned       H2       = v->g2p_h2;
    unsigned       dh2      = 2u * H2;
    unsigned       nc_all   = v->g2p_nchunks;
    const uint8_t *vocab    = v->p + v->g2p_off_vocab;
    const uint8_t *lcnt     = vocab + (size_t)nc_all * CLARUS_LT_V3_CHUNK_REC;
    const uint8_t *llist    = lcnt + 26u;
    const uint8_t *bout_ptr = v->p + v->g2p_off_biases + lay->b_off[G2P_B_OUT] * 2u;
    const uint8_t *tw_ptr   = v->p + v->g2p_off_weights + lay->w_off[G2P_M_TRANS];
    const uint8_t *ts_ptr   = v->p + v->g2p_off_scales + lay->s_off[G2P_M_TRANS] * 2u;
    uint16_t       loff[26];
    int64_t      (*dp_prev)[2] = vtmp->dp_prev;
    int64_t      (*dp_cur)[2]  = vtmp->dp_cur;
    int16_t       *vt          = vtmp->vt;
    int8_t        *btk = NULL;
    int8_t        *bts = NULL;
    size_t         bt_sz = (size_t)T * CLARUS_LT_V3_LCHUNKS_MAX * 2u;
    unsigned       acc_off = 0, want_s, best_k = 0, cur_k, cur_s;
    int64_t        best_sc;
    int            rc = 0;

    for (unsigned ch = 0; ch < 26u; ch++) {
        loff[ch] = (uint16_t)acc_off;
        acc_off += lcnt[ch];
    }
    btk = malloc(bt_sz);
    bts = malloc(bt_sz);
    if (btk == NULL || bts == NULL) {
        free(btk);
        free(bts);
        return CLARUS_E_NOMEM;
    }

    for (unsigned t = 0; t < T; t++) {
        unsigned       ch  = (unsigned)(w[t] - 'a');
        unsigned       nct = lcnt[ch];
        const uint8_t *lc  = llist + loff[ch];

        if (*steps >= budget) { rc = CLARUS_E_LIMIT; goto done; }
        (*steps)++;

        for (unsigned j = 0; j < H2; j++) {
            vt[j]      = clamp16((int32_t)h2f[(size_t)t * H2 + j] + (int32_t)u1[(size_t)t * dh2 + j]);
            vt[H2 + j] = clamp16((int32_t)h2b[(size_t)t * H2 + j] + (int32_t)u1[(size_t)t * dh2 + H2 + j]);
        }

        for (unsigned k = 0; k < nct; k++) {
            unsigned       cid = lc[k];
            const uint8_t *rec = vocab + (size_t)cid * CLARUS_LT_V3_CHUNK_REC;
            unsigned       hp  = rec[1];
            int64_t        em  = (int64_t)ld_i16(bout_ptr + cid * 2u) + (int64_t)g2p_qdot(v, lay, G2P_M_WOUT, cid, vt);
            size_t         bi0 = ((size_t)t * CLARUS_LT_V3_LCHUNKS_MAX + k) * 2u;

            if (!m->has_vowel && g2p_chunk_has_stress(rec)) em -= (int64_t)10000000000LL;

            dp_cur[k][0] = NEG_INF;
            dp_cur[k][1] = NEG_INF;
            btk[bi0]     = -1;
            btk[bi0 + 1] = -1;
            bts[bi0]     = 0;
            bts[bi0 + 1] = 0;

            if (t == 0) {
                int16_t sc_tr = ld_i16(ts_ptr + nc_all * 2u);
                int8_t  q_tr  = (int8_t)tw_ptr[nc_all * nc_all + cid];
                int64_t tr    = asr64((int64_t)q_tr * (int64_t)sc_tr, 2);

                dp_cur[k][hp ? 1u : 0u] = em + tr;
            } else {
                unsigned       chp = (unsigned)(w[t - 1] - 'a');
                unsigned       ncp = lcnt[chp];
                const uint8_t *lcp = llist + loff[chp];

                for (unsigned kp = 0; kp < ncp; kp++) {
                    unsigned pcid  = lcp[kp];
                    int16_t  sc_tr = ld_i16(ts_ptr + pcid * 2u);
                    int8_t   q_tr  = (int8_t)tw_ptr[pcid * nc_all + cid];
                    int64_t  tr    = asr64((int64_t)q_tr * (int64_t)sc_tr, 2);

                    if (hp) {
                        if (dp_prev[kp][0] > NEG_INF / 2) {
                            int64_t sc = dp_prev[kp][0] + tr + em;
                            if (sc > dp_cur[k][1]) {
                                dp_cur[k][1] = sc;
                                btk[bi0 + 1] = (int8_t)kp;
                                bts[bi0 + 1] = 0;
                            }
                        }
                    } else {
                        if (dp_prev[kp][0] > NEG_INF / 2) {
                            int64_t sc = dp_prev[kp][0] + tr + em;
                            if (sc > dp_cur[k][0]) {
                                dp_cur[k][0] = sc;
                                btk[bi0]     = (int8_t)kp;
                                bts[bi0]     = 0;
                            }
                        }
                        if (dp_prev[kp][1] > NEG_INF / 2) {
                            int64_t sc = dp_prev[kp][1] + tr + em;
                            if (sc > dp_cur[k][1]) {
                                dp_cur[k][1] = sc;
                                btk[bi0 + 1] = (int8_t)kp;
                                bts[bi0 + 1] = 1;
                            }
                        }
                    }
                }
            }
        }
        memcpy(dp_prev, dp_cur, sizeof vtmp->dp_prev);
    }

    want_s = m->has_vowel ? 1u : 0u;
    best_sc = NEG_INF;
    {
        unsigned ncl = lcnt[(unsigned)(w[T - 1] - 'a')];

        for (unsigned k = 0; k < ncl; k++)
            if (dp_prev[k][want_s] > best_sc) { best_sc = dp_prev[k][want_s]; best_k = k; }
        if (best_sc <= NEG_INF / 2) {
            want_s = 1u - want_s;
            for (unsigned k = 0; k < ncl; k++)
                if (dp_prev[k][want_s] > best_sc) { best_sc = dp_prev[k][want_s]; best_k = k; }
        }
    }
    cur_k = best_k;
    cur_s = want_s;
    for (unsigned t = T; t-- > 0;) {
        unsigned       ch  = (unsigned)(w[t] - 'a');
        const uint8_t *lc  = llist + loff[ch];
        size_t         bi  = ((size_t)t * CLARUS_LT_V3_LCHUNKS_MAX + cur_k) * 2u + cur_s;

        out_cid[t] = lc[cur_k];
        if (t > 0) {
            int8_t pk = btk[bi];
            int8_t ps = bts[bi];

            cur_k = pk >= 0 ? (unsigned)pk : 0u;
            cur_s = ps ? 1u : 0u;
        }
    }

done:
    free(btk);
    free(bts);
    return rc;
}

/* ---- Main entry point --------------------------------------------------------------------------- */

/* clarus_g2p_exec's large temporaries and those of the stages it runs, on the scratch stack
   (base/scratch.h). */
struct exec_tmp {
    size_t          orig[CLARUS_LT_V3_WORD_MAX];
    g2p_meta        meta;
    g2p_gru_tmp     gru;
    g2p_viterbi_tmp vit;
};

static int exec_with(const clarus_lt_view *v, const uint8_t *letters, size_t n,
                     uint32_t budget, const clarus_lt_sink *sink, clarus_lts_info *info, struct exec_tmp *tmp)
{
    g2p_layout lay;
    uint8_t    w[CLARUS_LT_V3_WORD_MAX];
    size_t    *orig = tmp->orig;
    uint8_t    out_cid[CLARUS_LT_V3_WORD_MAX];
    g2p_meta  *mp = &tmp->meta;
    uint32_t   bud, steps = 0, applied = 0, unread = 0;
    unsigned   T = 0, din, h1, h2;
    int16_t   *work = NULL;
    int16_t   *x0, *h1f, *h1b, *u1, *h2f, *h2b;
    size_t     n_i16;
    int        rc = 0;

    if (info != NULL) memset(info, 0, sizeof *info);
    if (v == NULL || sink == NULL || sink->emit == NULL || (letters == NULL && n != 0))
        return CLARUS_E_ARG;
    if (v->version != CLARUS_LT_VERSION_V3) return CLARUS_E_DATA;
    if (clarus_g2p_validate(v) != 0) return CLARUS_E_DATA;
    if (!g2p_compute_layout(v, &lay)) return CLARUS_E_DATA;

    if (n == 0) return 0;
    bud = budget != 0 ? budget : clarus_g2p_budget(v, n);

    for (size_t i = 0; i < n; i++) {
        uint8_t c = letters[i];

        if (c >= 'A' && c <= 'Z') c = (uint8_t)(c - 'A' + 'a');
        if (c >= 'a' && c <= 'z') {
            if (T >= CLARUS_LT_V3_WORD_MAX) {
                rc = CLARUS_E_LIMIT;
                goto done;
            }
            w[T] = c;
            orig[T] = i;
            T++;
        } else {
            unread++;
        }
    }
    if (T == 0) goto done;

    g2p_analyze(w, T, mp);
    din = 3u * v->g2p_d_emb + v->g2p_d_meta;
    h1  = v->g2p_h1;
    h2  = v->g2p_h2;
    n_i16 = (size_t)T * (din + 4u * h1 + 2u * h2);
    work = malloc(n_i16 * sizeof(int16_t));
    if (work == NULL) {
        rc = CLARUS_E_NOMEM;
        goto done;
    }
    x0  = work;
    h1f = x0  + (size_t)T * din;
    h1b = h1f + (size_t)T * h1;
    u1  = h1b + (size_t)T * h1;
    h2f = u1  + (size_t)T * (2u * h1);
    h2b = h2f + (size_t)T * h2;

    g2p_build_inputs(v, &lay, w, T, mp, x0);
    if ((rc = g2p_gru_dir(v, &lay, x0, T, din, h1, +1, G2P_M_WX1F, G2P_M_WH1F, G2P_B_1F, h1f, &steps, bud,
                           &tmp->gru)) != 0)
        goto done;
    if ((rc = g2p_gru_dir(v, &lay, x0, T, din, h1, -1, G2P_M_WX1B, G2P_M_WH1B, G2P_B_1B, h1b, &steps, bud,
                           &tmp->gru)) != 0)
        goto done;
    for (unsigned t = 0; t < T; t++) {
        memcpy(u1 + (size_t)t * (2u * h1),      h1f + (size_t)t * h1, (size_t)h1 * sizeof(int16_t));
        memcpy(u1 + (size_t)t * (2u * h1) + h1, h1b + (size_t)t * h1, (size_t)h1 * sizeof(int16_t));
    }
    if ((rc = g2p_gru_dir(v, &lay, u1, T, 2u * h1, h2, +1, G2P_M_WX2F, G2P_M_WH2F, G2P_B_2F, h2f, &steps, bud,
                           &tmp->gru)) != 0)
        goto done;
    if ((rc = g2p_gru_dir(v, &lay, u1, T, 2u * h1, h2, -1, G2P_M_WX2B, G2P_M_WH2B, G2P_B_2B, h2b, &steps, bud,
                           &tmp->gru)) != 0)
        goto done;
    if ((rc = g2p_viterbi(v, &lay, w, T, mp, u1, h2f, h2b, out_cid, &steps, bud, &tmp->vit)) != 0)
        goto done;

    {
        const uint8_t *vocab = v->p + v->g2p_off_vocab;

        for (unsigned t = 0; t < T; t++) {
            const uint8_t *rec = vocab + (size_t)out_cid[t] * CLARUS_LT_V3_CHUNK_REC;
            uint8_t        slen = rec[0];

            if (sink->rule != NULL) sink->rule(sink->ctx, orig[t], 1u, out_cid[t]);
            rc = sink->emit(sink->ctx, rec + 2u, slen);
            if (rc < 0) goto done;
            if (rc > 0) rc = 0;
            applied++;
        }
    }

done:
    free(work);
    if (info != NULL) {
        info->steps   = steps;
        info->applied = applied;
        info->unread  = unread;
    }
    return rc;
}

int clarus_g2p_exec(const clarus_lt_view *v, const uint8_t *letters, size_t n,
                    uint32_t budget, const clarus_lt_sink *sink, clarus_lts_info *info)
{
    size_t mark = clarus_scratch_mark();
    struct exec_tmp *t = CLARUS_SCRATCH_NEW(struct exec_tmp, 1);
    int rc = CLARUS_E_NOMEM;

    if (t != NULL)
        rc = exec_with(v, letters, n, budget, sink, info, t);
    else if (info != NULL)
        memset(info, 0, sizeof *info);
    clarus_scratch_release(mark);
    return rc;
}
