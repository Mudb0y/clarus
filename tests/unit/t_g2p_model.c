/*
 * t_g2p_model -- unit tests for the V3 fixed-point BiGRU+CRF G2P & stress engine and compiler.
 *
 * Four parts:
 *   1. Hand-constructed V3 model verifying Exact-1-Primary CRF constraints, transitions,
 *      case-folding, non-alpha skipping + orig offsets, vowel-less fallback (0 primary stresses),
 *      clarus_ltsc_finish == clarus_ltsc_finish_v2, and set lookup / version metadata.
 *   2. Non-trivial seeded V3 model (all 11 matrices + 5 bias vectors active) verified bit-for-bit
 *      against an independent reference Q12 evaluator on diverse English-like words.
 *   3. Compiler refusals (tools/datac/kind_lts.c V3 parser) on malformed headers, mixed rules/g2p,
 *      bad chunk/lmap/qm/qv lines, and incomplete tables.
 *   4. Budgets, length limits (64 vs 65 alpha bytes), and hostile truncation + byte-flip fuzzing
 *      in exact-sized allocations (for ASan/UBSan).
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "test.h"
#include "lang/lang.h"
#include "lang/langdata.h"
#include "text/lex.h"
#include "text/lex_int.h"
#include "../../lang/en/src/word.h"

#include "../../tools/datac/kind_lts.c"

static char g_err[256];

/* ---- dynamic text builder for test model specs -------------------------------------------------- */

typedef struct strbuf {
    char  *s;
    size_t n;
    size_t cap;
} strbuf;

static void sb_init(strbuf *b)
{
    b->s = NULL;
    b->n = 0;
    b->cap = 0;
}

static void sb_free(strbuf *b)
{
    free(b->s);
    b->s = NULL;
    b->n = b->cap = 0;
}

static int sb_app(strbuf *b, const char *s, size_t n)
{
    if (b->n + n + 1 > b->cap) {
        size_t nc = b->cap ? b->cap * 2 : 4096;
        char  *ns;

        while (nc < b->n + n + 1) nc *= 2;
        ns = realloc(b->s, nc);
        if (ns == NULL) return -1;
        b->s = ns;
        b->cap = nc;
    }
    memcpy(b->s + b->n, s, n);
    b->n += n;
    b->s[b->n] = 0;
    return 0;
}

static int sb_puts(strbuf *b, const char *s)
{
    return sb_app(b, s, strlen(s));
}

static uint8_t *compile_v3(const char *text, bool v2_api, size_t *size)
{
    clarus_ltsc *c = clarus_ltsc_new();
    uint8_t     *sec = NULL;
    uint32_t     no = 0;
    int          rc;

    *size = 0;
    if (c == NULL) return NULL;
    rc = clarus_ltsc_text(c, (const uint8_t *)text, strlen(text), &no, g_err, sizeof g_err);
    if (rc != 0) {
        fprintf(stderr, "line %u: %s\n", (unsigned)no, g_err);
    } else {
        rc = v2_api ? clarus_ltsc_finish_v2(c, &sec, size, g_err, sizeof g_err)
                    : clarus_ltsc_finish(c, &sec, size, g_err, sizeof g_err);
        if (rc != 0) fprintf(stderr, "finish: %s\n", g_err);
    }
    clarus_ltsc_free(c);
    return sec;
}

static int compile_expect_fail(const char *text)
{
    clarus_ltsc *c = clarus_ltsc_new();
    uint8_t     *sec = NULL;
    size_t       sz = 0;
    uint32_t     no = 0;
    int          rc;

    if (c == NULL) return CLARUS_E_NOMEM;
    rc = clarus_ltsc_text(c, (const uint8_t *)text, strlen(text), &no, g_err, sizeof g_err);
    if (rc == 0) rc = clarus_ltsc_finish(c, &sec, &sz, g_err, sizeof g_err);
    free(sec);
    clarus_ltsc_free(c);
    return rc;
}

/* ---- capture sink ------------------------------------------------------------------------------- */

typedef struct capture {
    uint8_t out[1024];
    size_t  n;
    size_t  at[128];
    uint32_t nmatch[128];
    uint32_t ord[128];
    size_t  nrule;
} capture;

static int cap_emit(void *ctx, const uint8_t *bytes, size_t n)
{
    capture *c = ctx;

    if (n > sizeof c->out - 1 - c->n) return CLARUS_E_NOMEM;
    if (n > 0) memcpy(c->out + c->n, bytes, n);
    c->n += n;
    return 0;
}

static void cap_rule(void *ctx, size_t at, uint32_t nmatch, uint32_t ordinal)
{
    capture *c = ctx;

    if (c->nrule < 128u) {
        c->at[c->nrule] = at;
        c->nmatch[c->nrule] = nmatch;
        c->ord[c->nrule] = ordinal;
    }
    c->nrule++;
}

static capture         g_cap;
static clarus_lts_info g_info;

static int run_word(const clarus_lt_view *v, uint32_t set, const char *word, uint32_t budget)
{
    clarus_lt_sink sink = { cap_emit, cap_rule, &g_cap };
    int            rc;

    memset(&g_cap, 0, sizeof g_cap);
    rc = clarus_lt_exec(v, set, (const uint8_t *)word, strlen(word), budget, &sink, &g_info);
    g_cap.out[g_cap.n] = 0;
    return rc;
}

/* ---- model spec generator (H=4, D_EMB=2, NCHUNKS=6) --------------------------------------------- */

enum {
    TOY_NC   = 6,
    TOY_DE   = 2,
    TOY_H    = 4,
    TOY_DIN  = 3 * TOY_DE + CLARUS_LT_V3_D_META, /* 16 */
    TOY_DH   = 2 * TOY_H                         /* 8  */
};

static uint32_t rng_next(uint32_t *st)
{
    uint32_t x = *st;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *st = x;
    return x;
}

static void append_mat(strbuf *sb, const char *name, unsigned rows, unsigned cols,
                       const int8_t *w, const int16_t *sc)
{
    static const char hex[] = "0123456789abcdef";
    char              hdr[64];
    char              hx[256];

    for (unsigned r = 0; r < rows; r++) {
        snprintf(hdr, sizeof hdr, "qm\t%s\t%u\t%d\t", name, r, (int)sc[r]);
        sb_puts(sb, hdr);
        for (unsigned c = 0; c < cols; c++) {
            uint8_t b = (uint8_t)w[r * cols + c];
            hx[2u * c]      = hex[b >> 4];
            hx[2u * c + 1u] = hex[b & 0xFu];
        }
        hx[2u * cols] = '\n';
        sb_app(sb, hx, 2u * cols + 1u);
    }
}

static void append_vec(strbuf *sb, const char *name, unsigned len, const int16_t *v)
{
    char buf[32];

    snprintf(buf, sizeof buf, "qv\t%s\t", name);
    sb_puts(sb, buf);
    for (unsigned i = 0; i < len; i++) {
        snprintf(buf, sizeof buf, i == 0 ? "%d" : ",%d", (int)v[i]);
        sb_puts(sb, buf);
    }
    sb_puts(sb, "\n");
}

typedef struct toy_weights {
    int8_t  emb[CLARUS_LT_V3_VOCAB_CH * TOY_DE];
    int16_t emb_s[CLARUS_LT_V3_VOCAB_CH];
    int8_t  wx1f[3 * TOY_H * TOY_DIN];   int16_t wx1f_s[3 * TOY_H];
    int8_t  wh1f[3 * TOY_H * TOY_H];     int16_t wh1f_s[3 * TOY_H];
    int8_t  wx1b[3 * TOY_H * TOY_DIN];   int16_t wx1b_s[3 * TOY_H];
    int8_t  wh1b[3 * TOY_H * TOY_H];     int16_t wh1b_s[3 * TOY_H];
    int8_t  wx2f[3 * TOY_H * TOY_DH];    int16_t wx2f_s[3 * TOY_H];
    int8_t  wh2f[3 * TOY_H * TOY_H];     int16_t wh2f_s[3 * TOY_H];
    int8_t  wx2b[3 * TOY_H * TOY_DH];    int16_t wx2b_s[3 * TOY_H];
    int8_t  wh2b[3 * TOY_H * TOY_H];     int16_t wh2b_s[3 * TOY_H];
    int8_t  wout[TOY_NC * TOY_DH];       int16_t wout_s[TOY_NC];
    int8_t  trans[(TOY_NC + 1) * TOY_NC]; int16_t trans_s[TOY_NC + 1];
    int16_t b1f[3 * TOY_H];
    int16_t b1b[3 * TOY_H];
    int16_t b2f[3 * TOY_H];
    int16_t b2b[3 * TOY_H];
    int16_t bout[TOY_NC];
} toy_weights;

static void build_toy_spec(strbuf *sb, const toy_weights *tw)
{
    sb_puts(sb,
            "#: clarus-data 1\n"
            "#: kind lts\n"
            "g2p\t1\t6\t2\t4\t4\n"
            "chunk\t0\t_\t0\n"
            "chunk\t1\tk\t0\n"
            "chunk\t2\tt\t0\n"
            "chunk\t3\tb\t0\n"
            "chunk\t4\t0a\t0\n"
            "chunk\t5\t1a\t1\n");
    for (unsigned ch = 0; ch < 26u; ch++) {
        char        line[48];
        char        c = (char)('a' + ch);
        const char *lst;

        if (c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' || c == 'y')
            lst = "4,5,0";
        else if (c == 'b' || c == 'z')
            lst = "3,0";
        else if (c == 't' || c == 'd')
            lst = "2,0";
        else if (c == 'r')
            lst = "1,4,0";
        else
            lst = "1,0";
        snprintf(line, sizeof line, "lmap\t%c\t%s\n", c, lst);
        sb_puts(sb, line);
    }
    append_mat(sb, "emb",   CLARUS_LT_V3_VOCAB_CH, TOY_DE,  tw->emb,   tw->emb_s);
    append_mat(sb, "wx1f",  3 * TOY_H,             TOY_DIN, tw->wx1f,  tw->wx1f_s);
    append_mat(sb, "wh1f",  3 * TOY_H,             TOY_H,   tw->wh1f,  tw->wh1f_s);
    append_mat(sb, "wx1b",  3 * TOY_H,             TOY_DIN, tw->wx1b,  tw->wx1b_s);
    append_mat(sb, "wh1b",  3 * TOY_H,             TOY_H,   tw->wh1b,  tw->wh1b_s);
    append_mat(sb, "wx2f",  3 * TOY_H,             TOY_DH,  tw->wx2f,  tw->wx2f_s);
    append_mat(sb, "wh2f",  3 * TOY_H,             TOY_H,   tw->wh2f,  tw->wh2f_s);
    append_mat(sb, "wx2b",  3 * TOY_H,             TOY_DH,  tw->wx2b,  tw->wx2b_s);
    append_mat(sb, "wh2b",  3 * TOY_H,             TOY_H,   tw->wh2b,  tw->wh2b_s);
    append_mat(sb, "wout",  TOY_NC,                TOY_DH,  tw->wout,  tw->wout_s);
    append_mat(sb, "trans", TOY_NC + 1,            TOY_NC,  tw->trans, tw->trans_s);
    append_vec(sb, "b1f",   3 * TOY_H, tw->b1f);
    append_vec(sb, "b1b",   3 * TOY_H, tw->b1b);
    append_vec(sb, "b2f",   3 * TOY_H, tw->b2f);
    append_vec(sb, "b2b",   3 * TOY_H, tw->b2b);
    append_vec(sb, "bout",  TOY_NC,    tw->bout);
}

static void init_zero_toy(toy_weights *tw)
{
    memset(tw, 0, sizeof *tw);
    for (unsigned i = 0; i < CLARUS_LT_V3_VOCAB_CH; i++) tw->emb_s[i] = 100;
    for (unsigned i = 0; i < 3 * TOY_H; i++) {
        tw->wx1f_s[i] = tw->wh1f_s[i] = tw->wx1b_s[i] = tw->wh1b_s[i] = 100;
        tw->wx2f_s[i] = tw->wh2f_s[i] = tw->wx2b_s[i] = tw->wh2b_s[i] = 100;
    }
    for (unsigned i = 0; i < TOY_NC; i++) tw->wout_s[i] = 100;
    for (unsigned i = 0; i < TOY_NC + 1; i++) tw->trans_s[i] = 400;
}

/* ---- Part 1: hand-verified CRF, transitions, vowel-less fallback, offsets ----------------------- */

static void part_hand_crafted(void)
{
    toy_weights   tw;
    strbuf        sb;
    uint8_t      *sec1, *sec2;
    size_t        sz1 = 0, sz2 = 0;
    clarus_lt_view v;

    init_zero_toy(&tw);
    tw.bout[0] = -4000; /* suppress silent '_' */
    tw.bout[1] =  2000; /* k */
    tw.bout[2] =  2000; /* t */
    tw.bout[3] =  2000; /* b */
    tw.bout[4] =  1000; /* 0a */
    tw.bout[5] =  1000; /* 1a */
    /* Transition bonus from 1a (5) -> b (3) selects b1ab0a over b0ab1a on "baba". */
    tw.trans[5 * TOY_NC + 3] = 10;

    sb_init(&sb);
    build_toy_spec(&sb, &tw);
    sec1 = compile_v3(sb.s, false, &sz1);
    sec2 = compile_v3(sb.s, true,  &sz2);
    sb_free(&sb);

    CHECK(sec1 != NULL && sec2 != NULL);
    if (sec1 == NULL || sec2 == NULL) { free(sec1); free(sec2); return; }

    CHECK_EQ(sz1, sz2);
    CHECK(memcmp(sec1, sec2, sz1) == 0);
    CHECK_EQ(clarus_lt_open(&v, sec1, sz1), 0);
    CHECK_EQ(v.version, CLARUS_LT_VERSION_V3);
    CHECK_EQ(v.nset, 1u);
    CHECK_EQ(clarus_lt_validate(&v), 0);
    CHECK_EQ(clarus_lt_set(&v, "default"), 0);
    CHECK_EQ(clarus_lt_set(&v, "nucleus"), -1);

    /* "cat": single vowel must take primary stress '1a' -> "k1at". */
    CHECK_EQ(run_word(&v, 0, "cat", 0), 0);
    CHECK_STR((const char *)g_cap.out, "k1at");
    CHECK_EQ(g_info.applied, 3u);
    CHECK_EQ(g_info.unread, 0u);
    CHECK_EQ(g_cap.nrule, 3u);
    CHECK_EQ(g_cap.at[0], 0u);
    CHECK_EQ(g_cap.at[1], 1u);
    CHECK_EQ(g_cap.at[2], 2u);
    CHECK_EQ(g_cap.nmatch[0], 1u);
    CHECK_EQ(g_cap.ord[1], 5u);

    /* Uppercase folds identically. */
    CHECK_EQ(run_word(&v, 0, "CAT", 0), 0);
    CHECK_STR((const char *)g_cap.out, "k1at");

    /* Non-alpha bytes skipped into unread; orig offsets remain exact. */
    CHECK_EQ(run_word(&v, 0, "c-a't", 0), 0);
    CHECK_STR((const char *)g_cap.out, "k1at");
    CHECK_EQ(g_info.applied, 3u);
    CHECK_EQ(g_info.unread, 2u);
    CHECK_EQ(g_cap.at[0], 0u);
    CHECK_EQ(g_cap.at[1], 2u);
    CHECK_EQ(g_cap.at[2], 4u);

    /* Empty and non-alpha-only inputs emit nothing and succeed. */
    CHECK_EQ(run_word(&v, 0, "", 0), 0);
    CHECK_EQ(g_cap.n, 0u);
    CHECK_EQ(g_info.unread, 0u);
    CHECK_EQ(run_word(&v, 0, "---", 0), 0);
    CHECK_EQ(g_cap.n, 0u);
    CHECK_EQ(g_info.unread, 3u);

    /* Vowel-less token ("zdr"): has_vowel==0 -> zero primary stresses -> "btk". */
    CHECK_EQ(run_word(&v, 0, "zdr", 0), 0);
    CHECK_STR((const char *)g_cap.out, "btk");
    CHECK(strchr((const char *)g_cap.out, '1') == NULL);

    /* Multi-vowel token ("baba"): Exact-1-Primary CRF + trans[5][3]=+10 -> "b1ab0a". */
    CHECK_EQ(run_word(&v, 0, "baba", 0), 0);
    CHECK_STR((const char *)g_cap.out, "b1ab0a");

    /* Flip transition so 0a (4) -> b (3) wins instead -> "b0ab1a". */
    free(sec1);
    free(sec2);
    tw.trans[5 * TOY_NC + 3] = 0;
    tw.trans[4 * TOY_NC + 3] = 10;
    sb_init(&sb);
    build_toy_spec(&sb, &tw);
    sec1 = compile_v3(sb.s, false, &sz1);
    sb_free(&sb);
    CHECK(sec1 != NULL);
    if (sec1 != NULL) {
        CHECK_EQ(clarus_lt_open(&v, sec1, sz1), 0);
        CHECK_EQ(run_word(&v, 0, "baba", 0), 0);
        CHECK_STR((const char *)g_cap.out, "b0ab1a");
        /* Invalid set index must return CLARUS_E_DATA. */
        CHECK_EQ(run_word(&v, 1, "cat", 0), CLARUS_E_DATA);
        free(sec1);
    }
}

/* ---- Part 2: independent reference Q12 BiGRU+CRF check on seeded non-zero weights --------------- */

static int32_t ref_asr(int64_t x, unsigned sh)
{
    int64_t r = x >= 0 ? (x >> sh) : -(((-x) + (((int64_t)1 << sh) - 1)) >> sh);
    if (r > 1000000000LL) return 1000000000;
    if (r < -1000000000LL) return -1000000000;
    return (int32_t)r;
}

static int16_t ref_clamp16(int32_t x)
{
    return x > 32767 ? 32767 : (x < -32767 ? -32767 : (int16_t)x);
}

static int16_t ref_sig(int32_t x_q12)
{
    static int16_t lut[257];
    static bool    init = false;
    int32_t        u;

    if (!init) {
        for (int i = 0; i <= 256; i++) {
            double x = -8.0 + (double)i * (16.0 / 256.0);
            double s = 1.0 / (1.0 + exp(-x));
            lut[i] = (int16_t)llround(s * 4096.0);
        }
        init = true;
    }
    if (x_q12 <= -32768) return lut[0];
    if (x_q12 >= 32768) return lut[256];
    u = x_q12 + 32768;
    return (int16_t)(lut[u >> 8] + ref_asr((int64_t)(lut[(u >> 8) + 1] - lut[u >> 8]) * (u & 255), 8));
}

static int16_t ref_tanh(int32_t x_q12)
{
    static int16_t lut[257];
    static bool    init = false;
    int32_t        u;

    if (!init) {
        for (int i = 0; i <= 256; i++) {
            double x = -8.0 + (double)i * (16.0 / 256.0);
            lut[i] = (int16_t)llround(tanh(x) * 4096.0);
        }
        init = true;
    }
    if (x_q12 <= -32768) return lut[0];
    if (x_q12 >= 32768) return lut[256];
    u = x_q12 + 32768;
    return (int16_t)(lut[u >> 8] + ref_asr((int64_t)(lut[(u >> 8) + 1] - lut[u >> 8]) * (u & 255), 8));
}

static int32_t ref_qdot(const int8_t *w, const int16_t *sc, unsigned row, unsigned cols, const int16_t *x)
{
    int64_t acc = 0;

    for (unsigned j = 0; j < cols; j++) acc += (int64_t)w[row * cols + j] * (int64_t)x[j];
    return ref_asr(acc * (int64_t)sc[row], 14);
}

static void ref_gru(const int16_t *x, unsigned T, unsigned D, int dir,
                    const int8_t *wx, const int16_t *wxs,
                    const int8_t *wh, const int16_t *whs,
                    const int16_t *b, int16_t *out)
{
    int16_t h[TOY_H];

    memset(h, 0, sizeof h);
    for (unsigned step = 0; step < T; step++) {
        unsigned t = dir > 0 ? step : (T - 1u - step);
        const int16_t *xt = x + t * D;
        int16_t z[TOY_H], r[TOY_H], rh[TOY_H], n_act[TOY_H];

        for (unsigned j = 0; j < TOY_H; j++) {
            int32_t pre_z = b[j] + ref_qdot(wx, wxs, j, D, xt) + ref_qdot(wh, whs, j, TOY_H, h);
            int32_t pre_r = b[TOY_H + j] + ref_qdot(wx, wxs, TOY_H + j, D, xt)
                          + ref_qdot(wh, whs, TOY_H + j, TOY_H, h);
            z[j]  = ref_sig(pre_z);
            r[j]  = ref_sig(pre_r);
            rh[j] = ref_clamp16(ref_asr((int64_t)r[j] * (int64_t)h[j], 12));
        }
        for (unsigned j = 0; j < TOY_H; j++) {
            int32_t pre_n = b[2 * TOY_H + j] + ref_qdot(wx, wxs, 2 * TOY_H + j, D, xt)
                          + ref_qdot(wh, whs, 2 * TOY_H + j, TOY_H, rh);
            n_act[j] = ref_tanh(pre_n);
            h[j] = ref_clamp16(ref_asr((int64_t)(4096 - z[j]) * (int64_t)n_act[j]
                                       + (int64_t)z[j] * (int64_t)h[j], 12));
            out[t * TOY_H + j] = h[j];
        }
    }
}

static bool ref_isv(uint8_t c)
{
    return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' || c == 'y';
}

static void ref_eval_word(const toy_weights *tw, const char *word, char *dst)
{
    static const char *const cstr[TOY_NC] = { "", "k", "t", "b", "0a", "1a" };
    static const uint8_t     cprim[TOY_NC] = { 0, 0, 0, 0, 0, 1 };
    static int16_t  x0[64 * TOY_DIN];
    static int16_t  h1f[64 * TOY_H], h1b[64 * TOY_H], u1[64 * TOY_DH], h2f[64 * TOY_H], h2b[64 * TOY_H];
    static int32_t  dp[64][3][2];
    static int8_t   bk[64][3][2], bs[64][3][2];
    uint8_t  w[64];
    unsigned T = 0;
    uint8_t  is_v[64], is_sl[64], ga[64], gb[64], heavy[64], dbl[64], hiat[64], pg[64];
    unsigned raw_v = 0, ng = 0, pen_h = 0;

    for (size_t i = 0; word[i]; i++) {
        uint8_t c = (uint8_t)word[i];
        if (c >= 'A' && c <= 'Z') c = (uint8_t)(c - 'A' + 'a');
        if (c >= 'a' && c <= 'z') w[T++] = c;
    }
    memset(is_sl, 0, sizeof is_sl);
    for (unsigned i = 0; i < T; i++) {
        bool v = ref_isv(w[i]);
        if (i == 0 && w[0] == 'y' && T > 1 && ref_isv(w[1])) v = false;
        if (i > 0 && w[i - 1] == 'q' && w[i] == 'u' && i + 1 < T && ref_isv(w[i + 1])) v = false;
        is_v[i] = v ? 1 : 0;
        if (v) raw_v++;
    }
    if (raw_v >= 2) {
        if (T >= 3 && w[T - 1] == 'e' && w[T - 2] == 'l' && !is_v[T - 3]) {
            is_v[T - 1] = 0; is_sl[T - 2] = 1;
        } else if (T >= 3 && w[T - 1] == 'e' && !is_v[T - 2]) {
            is_v[T - 1] = 0;
        } else if (T >= 4 && w[T - 1] == 'd' && w[T - 2] == 'e' && !is_v[T - 3] &&
                   w[T - 3] != 't' && w[T - 3] != 'd' && !(w[T - 3] == 'l' && T >= 5 && !is_v[T - 4])) {
            is_v[T - 2] = 0;
        } else if (T >= 4 && w[T - 1] == 's' && w[T - 2] == 'e' && !is_v[T - 3] &&
                   strchr("szxcg", w[T - 3]) == NULL &&
                   !(w[T - 3] == 'h' && T >= 5 && (w[T - 4] == 'c' || w[T - 4] == 's')) &&
                   !(w[T - 3] == 'l' && T >= 5 && !is_v[T - 4])) {
            is_v[T - 2] = 0;
        }
    }
    for (unsigned i = 0; i < T;) {
        if (is_v[i] || is_sl[i]) {
            unsigned st = i;
            if (is_sl[i]) i++;
            else {
                i++;
                while (i < T && is_v[i]) {
                    uint8_t a = w[i - 1], b = w[i];
                    bool is_pal_i = (a == 'i' && st > 0 && strchr("tcgs", w[st - 1]) != NULL &&
                                     (b == 'o' || b == 'a' || b == 'u'));
                    bool is_ean = (a == 'e' && b == 'a' && i + 1 < T &&
                                   (w[i + 1] == 'n' || w[i + 1] == 'l') && i + 2 == T);
                    bool is_h = (a == 'i' && (b == 'a' || b == 'o' || b == 'u'))
                             || (a == 'e' && b == 'o') || (a == 'u' && (b == 'a' || b == 'o'))
                             || (a == 'a' && b == 'o');
                    if ((!is_pal_i && is_h) || is_ean) break;
                    i++;
                }
            }
            ga[ng] = (uint8_t)st; gb[ng] = (uint8_t)i; ng++;
        } else i++;
    }
    if (ng == 0) { ng = 1; ga[0] = 0; gb[0] = 1; }
    memset(heavy, 0, sizeof heavy);
    memset(dbl, 0, sizeof dbl);
    memset(hiat, 0, sizeof hiat);
    for (unsigned g = 0; g < ng; g++) {
        unsigned end = gb[g];
        unsigned next_start = (g + 1 < ng) ? (unsigned)ga[g + 1] : T;
        unsigned cc = next_start - end;
        unsigned vl = end - ga[g];
        if (g + 1 == ng && end < T && w[T - 1] == 'e' && !is_v[T - 1] && !(T >= 2 && is_sl[T - 2]))
            if (cc > 0) cc--;
        if (cc >= 2 && end + 1 < T && w[end] == w[end + 1]) dbl[g] = 1;
        if (g + 1 < ng && ga[g + 1] == end) { hiat[g] = 1; hiat[g + 1] = 1; }
        bool h = (vl >= 2);
        if (cc >= 2) {
            uint8_t a = w[end], b = w[end + 1];
            bool o2 = (b == 'r' && strchr("pbtkdgfc", a)) || (b == 'l' && strchr("pbkgfc", a))
                   || (b == 'h' && strchr("tcspwg", a)) || (a == 'q' && b == 'u');
            if (cc >= 3 || dbl[g] || !o2) h = true;
        }
        if (g + 1 == ng) {
            if (cc >= 2) h = true;
            if (T >= 3 && w[T - 1] == 'e' && !is_v[T - 1] && !is_sl[T - 2] && cc == 1) h = true;
        }
        heavy[g] = h ? 1 : 0;
    }
    if (ng >= 2) pen_h = heavy[ng - 2];
    for (unsigned i = 0, cg = 0; i < T; i++) {
        while (cg + 1 < ng && i >= ga[cg + 1]) cg++;
        pg[i] = (uint8_t)cg;
    }

    for (unsigned t = 0; t < T; t++) {
        unsigned cs[3];
        cs[0] = t == 0 ? 26u : (unsigned)(w[t - 1] - 'a');
        cs[1] = (unsigned)(w[t] - 'a');
        cs[2] = t + 1 == T ? 27u : (unsigned)(w[t + 1] - 'a');
        for (unsigned p = 0; p < 3; p++)
            for (unsigned j = 0; j < TOY_DE; j++)
                x0[t * TOY_DIN + p * TOY_DE + j] = ref_clamp16(
                    ref_asr((int64_t)tw->emb[cs[p] * TOY_DE + j] * (int64_t)tw->emb_s[cs[p]], 2));
        unsigned g = pg[t];
        unsigned ge = ng - 1u - g; if (ge > 5) ge = 5;
        unsigned ngc = ng > 6 ? 6 : ng;
        bool me = (t + 2 == T - 1 && !ref_isv(w[t + 1]) && w[T - 1] == 'e')
               || (t + 3 == T - 1 && !ref_isv(w[t + 1]) && w[t + 2] == 'e' && (w[T - 1] == 's' || w[T - 1] == 'd'));
        int16_t *md = x0 + t * TOY_DIN + 3 * TOY_DE;
        md[0] = ref_isv(w[t]) ? 4096 : -4096;
        md[1] = t == 0 ? 4096 : (t + 1 == T ? -4096 : 0);
        md[2] = (int16_t)((4096 * (int32_t)g) / (int32_t)ng);
        md[3] = (int16_t)((4096 * (int32_t)ge) / 5);
        md[4] = (int16_t)((4096 * (int32_t)ngc) / 6);
        md[5] = heavy[g] ? 4096 : -4096;
        md[6] = pen_h ? 4096 : -4096;
        md[7] = dbl[g] ? 4096 : -4096;
        md[8] = hiat[g] ? 4096 : -4096;
        md[9] = me ? 4096 : -4096;
    }

    ref_gru(x0, T, TOY_DIN, +1, tw->wx1f, tw->wx1f_s, tw->wh1f, tw->wh1f_s, tw->b1f, h1f);
    ref_gru(x0, T, TOY_DIN, -1, tw->wx1b, tw->wx1b_s, tw->wh1b, tw->wh1b_s, tw->b1b, h1b);
    for (unsigned t = 0; t < T; t++) {
        memcpy(u1 + t * TOY_DH,         h1f + t * TOY_H, TOY_H * sizeof(int16_t));
        memcpy(u1 + t * TOY_DH + TOY_H, h1b + t * TOY_H, TOY_H * sizeof(int16_t));
    }
    ref_gru(u1, T, TOY_DH, +1, tw->wx2f, tw->wx2f_s, tw->wh2f, tw->wh2f_s, tw->b2f, h2f);
    ref_gru(u1, T, TOY_DH, -1, tw->wx2b, tw->wx2b_s, tw->wh2b, tw->wh2b_s, tw->b2b, h2b);

    uint8_t lc_tbl[64][3], lcnt[64];
    for (unsigned t = 0; t < T; t++) {
        uint8_t c = w[t];
        if (ref_isv(c)) { lc_tbl[t][0] = 4; lc_tbl[t][1] = 5; lc_tbl[t][2] = 0; lcnt[t] = 3; }
        else if (c == 'b' || c == 'z') { lc_tbl[t][0] = 3; lc_tbl[t][1] = 0; lcnt[t] = 2; }
        else if (c == 't' || c == 'd') { lc_tbl[t][0] = 2; lc_tbl[t][1] = 0; lcnt[t] = 2; }
        else if (c == 'r') { lc_tbl[t][0] = 1; lc_tbl[t][1] = 4; lc_tbl[t][2] = 0; lcnt[t] = 3; }
        else { lc_tbl[t][0] = 1; lc_tbl[t][1] = 0; lcnt[t] = 2; }
        int16_t vt[TOY_DH];
        for (unsigned j = 0; j < TOY_H; j++) {
            vt[j]         = ref_clamp16((int32_t)h2f[t * TOY_H + j] + (int32_t)u1[t * TOY_DH + j]);
            vt[TOY_H + j] = ref_clamp16((int32_t)h2b[t * TOY_H + j] + (int32_t)u1[t * TOY_DH + TOY_H + j]);
        }
        for (unsigned k = 0; k < lcnt[t]; k++) {
            unsigned cid = lc_tbl[t][k];
            int32_t  em = tw->bout[cid] + ref_qdot(tw->wout, tw->wout_s, cid, TOY_DH, vt);
            if (raw_v == 0 && (cid == 4 || cid == 5)) em -= 1000000;
            dp[t][k][0] = dp[t][k][1] = -1000000000;
            bk[t][k][0] = bk[t][k][1] = -1;
            bs[t][k][0] = bs[t][k][1] = 0;
            if (t == 0) {
                int32_t tr = ref_asr((int64_t)tw->trans[TOY_NC * TOY_NC + cid] * tw->trans_s[TOY_NC], 2);
                dp[0][k][cprim[cid]] = em + tr;
            } else {
                for (unsigned pk = 0; pk < lcnt[t - 1]; pk++) {
                    unsigned pcid = lc_tbl[t - 1][pk];
                    int32_t  tr = ref_asr((int64_t)tw->trans[pcid * TOY_NC + cid] * tw->trans_s[pcid], 2);
                    for (unsigned ps = 0; ps < 2; ps++) {
                        unsigned ns = ps + cprim[cid];
                        int32_t  cand;
                        if (ns > 1 || dp[t - 1][pk][ps] <= -500000000) continue;
                        cand = dp[t - 1][pk][ps] + tr + em;
                        if (cand > dp[t][k][ns]) {
                            dp[t][k][ns] = cand;
                            bk[t][k][ns] = (int8_t)pk;
                            bs[t][k][ns] = (int8_t)ps;
                        }
                    }
                }
            }
        }
    }
    unsigned ws = raw_v > 0 ? 1u : 0u, best_k = 0;
    int32_t  best = -1000000000;
    for (unsigned k = 0; k < lcnt[T - 1]; k++)
        if (dp[T - 1][k][ws] > best) { best = dp[T - 1][k][ws]; best_k = k; }
    uint8_t out_c[64];
    for (unsigned t = T; t-- > 0;) {
        out_c[t] = lc_tbl[t][best_k];
        if (t > 0) {
            unsigned pk = (unsigned)bk[t][best_k][ws];
            unsigned ps = (unsigned)bs[t][best_k][ws];
            best_k = pk; ws = ps;
        }
    }
    dst[0] = 0;
    for (unsigned t = 0; t < T; t++) strcat(dst, cstr[out_c[t]]);
}

static void fill_rand_mat(uint32_t *rng, int8_t *w, unsigned rows, unsigned cols, int16_t *sc)
{
    for (unsigned r = 0; r < rows; r++) {
        sc[r] = (int16_t)(100 + (rng_next(rng) % 500));
        for (unsigned c = 0; c < cols; c++)
            w[r * cols + c] = (int8_t)((int)(rng_next(rng) % 31) - 15);
    }
}

static void fill_rand_vec(uint32_t *rng, int16_t *v, unsigned n)
{
    for (unsigned i = 0; i < n; i++) v[i] = (int16_t)((int)(rng_next(rng) % 4001) - 2000);
}

static void part_bit_exact_reference(void)
{
    static const char *const words[] = {
        "a", "cat", "baba", "table", "quack", "quiet", "nation", "apple", "zdr",
        "diorama", "azkaban", "jezebel", "cloche", "yell", "rate", "caked", "bakes"
    };
    toy_weights    tw;
    strbuf         sb;
    uint32_t       rng = 0x13579BDFu;
    uint8_t       *sec;
    size_t         sz = 0;
    clarus_lt_view v;

    fill_rand_mat(&rng, tw.emb,   CLARUS_LT_V3_VOCAB_CH, TOY_DE,  tw.emb_s);
    fill_rand_mat(&rng, tw.wx1f,  3 * TOY_H,             TOY_DIN, tw.wx1f_s);
    fill_rand_mat(&rng, tw.wh1f,  3 * TOY_H,             TOY_H,   tw.wh1f_s);
    fill_rand_mat(&rng, tw.wx1b,  3 * TOY_H,             TOY_DIN, tw.wx1b_s);
    fill_rand_mat(&rng, tw.wh1b,  3 * TOY_H,             TOY_H,   tw.wh1b_s);
    fill_rand_mat(&rng, tw.wx2f,  3 * TOY_H,             TOY_DH,  tw.wx2f_s);
    fill_rand_mat(&rng, tw.wh2f,  3 * TOY_H,             TOY_H,   tw.wh2f_s);
    fill_rand_mat(&rng, tw.wx2b,  3 * TOY_H,             TOY_DH,  tw.wx2b_s);
    fill_rand_mat(&rng, tw.wh2b,  3 * TOY_H,             TOY_H,   tw.wh2b_s);
    fill_rand_mat(&rng, tw.wout,  TOY_NC,                TOY_DH,  tw.wout_s);
    fill_rand_mat(&rng, tw.trans, TOY_NC + 1,            TOY_NC,  tw.trans_s);
    fill_rand_vec(&rng, tw.b1f,   3 * TOY_H);
    fill_rand_vec(&rng, tw.b1b,   3 * TOY_H);
    fill_rand_vec(&rng, tw.b2f,   3 * TOY_H);
    fill_rand_vec(&rng, tw.b2b,   3 * TOY_H);
    memset(tw.bout, 0, sizeof tw.bout);
    for (unsigned r = 0; r < TOY_NC; r++) tw.wout_s[r] = (int16_t)(900 + (rng_next(&rng) % 600));

    sb_init(&sb);
    build_toy_spec(&sb, &tw);
    sec = compile_v3(sb.s, false, &sz);
    sb_free(&sb);
    CHECK(sec != NULL);
    if (sec == NULL) return;

    CHECK_EQ(clarus_lt_open(&v, sec, sz), 0);
    CHECK_EQ(clarus_lt_validate(&v), 0);
    for (size_t i = 0; i < CLARUS_COUNT(words); i++) {
        char expect[256];

        ref_eval_word(&tw, words[i], expect);
        CHECK_EQ(run_word(&v, 0, words[i], 0), 0);
        CHECK_STR((const char *)g_cap.out, expect);
    }
    free(sec);
}

/* ---- Part 3: compiler refusals ------------------------------------------------------------------ */

static void part_compiler_refusals(void)
{
    static const char *const bad[] = {
        /* Mixing rules and g2p (both orders). */
        "set\tdefault\ng2p\t1\t6\t2\t4\t4\n",
        "g2p\t1\t6\t2\t4\t4\nset\tdefault\n",
        "g2p\t1\t6\t2\t4\t4\nrule\t\ta\t\tA\n",
        "class\tV\taeiou\ng2p\t1\t6\t2\t4\t4\n",
        /* Duplicate g2p header. */
        "g2p\t1\t6\t2\t4\t4\ng2p\t1\t6\t2\t4\t4\n",
        /* Bad schema / dimensions / h1 != h2. */
        "g2p\t2\t6\t2\t4\t4\n",
        "g2p\t1\t0\t2\t4\t4\n",
        "g2p\t1\t6\t0\t4\t4\n",
        "g2p\t1\t6\t2\t4\t8\n",
        "g2p\t1\t6\t2\t200\t200\n",
        /* Directives before g2p header. */
        "chunk\t0\t_\t0\n",
        "lmap\ta\t0\n",
        "qm\temb\t0\t100\t0000\n",
        "qv\tbout\t0\n",
        /* Bad chunk lines. */
        "g2p\t1\t2\t2\t4\t4\nchunk\t2\ta\t0\n",
        "g2p\t1\t2\t2\t4\t4\nchunk\t0\tabcdefg\t0\n",
        "g2p\t1\t2\t2\t4\t4\nchunk\t0\ta\t2\n",
        "g2p\t1\t2\t2\t4\t4\nchunk\t0\ta\t0\nchunk\t0\tb\t0\n",
        /* Bad lmap lines. */
        "g2p\t1\t2\t2\t4\t4\nlmap\tA\t0\n",
        "g2p\t1\t2\t2\t4\t4\nlmap\ta\t2\n",
        "g2p\t1\t2\t2\t4\t4\nlmap\ta\t0\nlmap\ta\t1\n",
        /* Bad qm / qv lines. */
        "g2p\t1\t2\t2\t4\t4\nqm\tnope\t0\t100\t0000\n",
        "g2p\t1\t2\t2\t4\t4\nqm\temb\t0\t0\t0000\n",
        "g2p\t1\t2\t2\t4\t4\nqm\temb\t0\t100\t00\n",
        "g2p\t1\t2\t2\t4\t4\nqm\temb\t0\t100\t00zz\n",
        "g2p\t1\t2\t2\t4\t4\nqv\tnope\t0\n",
        "g2p\t1\t2\t2\t4\t4\nqv\tbout\t0\n",
        "g2p\t1\t2\t2\t4\t4\nqv\tbout\t0,1,2\n",
        /* Incomplete model at finish. */
        "g2p\t1\t2\t2\t4\t4\nchunk\t0\t_\t0\nchunk\t1\ta\t1\n",
    };

    for (size_t i = 0; i < CLARUS_COUNT(bad); i++)
        CHECK_EQ(compile_expect_fail(bad[i]), CLARUS_E_DATA);
}

/* ---- Part 4: budgets, length limits, and hostile corruption fuzzing ----------------------------- */

static void part_budget_and_fuzz(void)
{
    toy_weights    tw;
    strbuf         sb;
    uint8_t       *sec;
    size_t         sz = 0;
    clarus_lt_view v;
    char           w64[65], w65[66], w64p[80];
    uint32_t       cost;
    uint32_t       rng = 0xCAFEBABEu;

    init_zero_toy(&tw);
    tw.bout[1] = 2000;
    tw.bout[4] = 1000;
    tw.bout[5] = 1000;
    sb_init(&sb);
    build_toy_spec(&sb, &tw);
    sec = compile_v3(sb.s, false, &sz);
    sb_free(&sb);
    CHECK(sec != NULL);
    if (sec == NULL) return;
    CHECK_EQ(clarus_lt_open(&v, sec, sz), 0);

    /* Exact step count: 5 * T (4 GRU directions + 1 Viterbi pass). */
    CHECK_EQ(run_word(&v, 0, "abacus", 0), 0);
    cost = g_info.steps;
    CHECK_EQ(cost, 5u * 6u);
    CHECK_EQ(run_word(&v, 0, "abacus", cost), 0);
    CHECK_EQ(run_word(&v, 0, "abacus", cost - 1u), CLARUS_E_LIMIT);
    CHECK_EQ(g_cap.n, 0u);
    CHECK_EQ(run_word(&v, 0, "abacus", 1u), CLARUS_E_LIMIT);

    /* 64 alpha letters succeeds under default budget; 65 alpha letters returns CLARUS_E_LIMIT. */
    memset(w64, 'a', 64); w64[64] = 0;
    memset(w65, 'a', 65); w65[65] = 0;
    CHECK_EQ(run_word(&v, 0, w64, 0), 0);
    CHECK_EQ(g_info.applied, 64u);
    CHECK_EQ(run_word(&v, 0, w65, 0), CLARUS_E_LIMIT);

    /* 64 alpha letters interleaved with non-alpha punctuation still succeeds. */
    memcpy(w64p, "---", 3);
    memcpy(w64p + 3, w64, 64);
    memcpy(w64p + 67, "---", 4);
    CHECK_EQ(run_word(&v, 0, w64p, 0), 0);
    CHECK_EQ(g_info.applied, 64u);
    CHECK_EQ(g_info.unread, 6u);

    /* Truncation check in exact-sized heap allocations (for ASan). */
    for (size_t cut = 0; cut < sz; cut += (cut < 128 ? 1 : 37)) {
        uint8_t *copy = malloc(cut > 0 ? cut : 1);
        clarus_lt_view cv;

        CHECK(copy != NULL);
        if (copy == NULL) break;
        if (cut > 0) memcpy(copy, sec, cut);
        CHECK_EQ(clarus_lt_open(&cv, copy, cut), CLARUS_E_DATA);
        free(copy);
    }

    /* Random single- and double-byte flips across the whole section. */
    {
        uint8_t *copy = malloc(sz);

        CHECK(copy != NULL);
        if (copy != NULL) {
            for (unsigned iter = 0; iter < 1500u; iter++) {
                clarus_lt_view cv;
                size_t         p1 = rng_next(&rng) % sz;
                size_t         p2 = rng_next(&rng) % sz;

                memcpy(copy, sec, sz);
                copy[p1] ^= (uint8_t)(1u + (rng_next(&rng) % 255u));
                if ((iter & 1u) != 0) copy[p2] ^= (uint8_t)(1u + (rng_next(&rng) % 255u));
                if (clarus_lt_open(&cv, copy, sz) == 0) {
                    int vrc = clarus_lt_validate(&cv);
                    int erc = run_word(&cv, 0, "abacus", 0);

                    CHECK(vrc == 0 || vrc == CLARUS_E_DATA);
                    CHECK(erc == 0 || erc == CLARUS_E_DATA || erc == CLARUS_E_LIMIT);
                }
            }
            free(copy);
        }
    }
    free(sec);
}

static void fill_const_mat(int8_t *w, unsigned rows, unsigned cols, int8_t val, int16_t *sc, int16_t sval)
{
    memset(w, (uint8_t)val, (size_t)rows * cols);
    for (unsigned r = 0; r < rows; r++) sc[r] = sval;
}

static void fill_const_vec(int16_t *v, unsigned n, int16_t val)
{
    for (unsigned i = 0; i < n; i++) v[i] = val;
}

/* Hostile valid V3 packs with extreme scales (32767), weights (+127/-128), and biases on T=64. */
static void part_extreme_overflow(void)
{
    static const int8_t  wout_vals[2] = { 127, -128 };
    static const int16_t bout_vals[2] = { 32767, -32768 };
    char w64v[65], w64c[65];

    for (unsigned i = 0; i < 64u; i++) {
        w64v[i] = (i & 1u) ? 'b' : 'a';
        w64c[i] = (i % 3u == 0) ? 'z' : ((i % 3u == 1u) ? 'd' : 'r');
    }
    w64v[64] = 0;
    w64c[64] = 0;

    for (unsigned mode = 0; mode < 2u; mode++) {
        toy_weights    tw;
        strbuf         sb;
        uint8_t       *sec;
        size_t         sz = 0;
        clarus_lt_view v;
        unsigned       nprim = 0;

        /* Positive GRU/emb saturation gives vt = +8192 so wout * vt hits +/-1e9 every step. */
        fill_const_mat(tw.emb,   CLARUS_LT_V3_VOCAB_CH, TOY_DE,  127, tw.emb_s,   32767);
        fill_const_mat(tw.wx1f,  3 * TOY_H,             TOY_DIN, 127, tw.wx1f_s,  32767);
        fill_const_mat(tw.wh1f,  3 * TOY_H,             TOY_H,   127, tw.wh1f_s,  32767);
        fill_const_mat(tw.wx1b,  3 * TOY_H,             TOY_DIN, 127, tw.wx1b_s,  32767);
        fill_const_mat(tw.wh1b,  3 * TOY_H,             TOY_H,   127, tw.wh1b_s,  32767);
        fill_const_mat(tw.wx2f,  3 * TOY_H,             TOY_DH,  127, tw.wx2f_s,  32767);
        fill_const_mat(tw.wh2f,  3 * TOY_H,             TOY_H,   127, tw.wh2f_s,  32767);
        fill_const_mat(tw.wx2b,  3 * TOY_H,             TOY_DH,  127, tw.wx2b_s,  32767);
        fill_const_mat(tw.wh2b,  3 * TOY_H,             TOY_H,   127, tw.wh2b_s,  32767);
        fill_const_mat(tw.wout,  TOY_NC,                TOY_DH,  wout_vals[mode], tw.wout_s,  32767);
        fill_const_mat(tw.trans, TOY_NC + 1,            TOY_NC,  wout_vals[mode], tw.trans_s, 32767);
        fill_const_vec(tw.b1f,   3 * TOY_H, 32767);
        fill_const_vec(tw.b1b,   3 * TOY_H, 32767);
        fill_const_vec(tw.b2f,   3 * TOY_H, 32767);
        fill_const_vec(tw.b2b,   3 * TOY_H, 32767);
        fill_const_vec(tw.bout,  TOY_NC,    bout_vals[mode]);

        sb_init(&sb);
        build_toy_spec(&sb, &tw);
        sec = compile_v3(sb.s, false, &sz);
        sb_free(&sb);
        CHECK(sec != NULL);
        if (sec == NULL) continue;

        CHECK_EQ(clarus_lt_open(&v, sec, sz), 0);
        CHECK_EQ(clarus_lt_validate(&v), 0);
        CHECK_EQ(run_word(&v, 0, w64v, 0), 0);
        CHECK_EQ(g_info.applied, 64u);
        for (size_t i = 0; i < g_cap.n; i++)
            if (g_cap.out[i] == '1') nprim++;
        CHECK_EQ(nprim, 1u);

        CHECK_EQ(run_word(&v, 0, w64c, 0), 0);
        CHECK_EQ(g_info.applied, 64u);
        CHECK(strchr((const char *)g_cap.out, '1') == NULL);
        CHECK(strchr((const char *)g_cap.out, '0') == NULL);
        free(sec);
    }
}

/* Verify British RP V3 chunks: centring diphthongs (1Ix/1Ex/y1Ux -> join=1, no offglide stress
   digit), split hiatus (1Y.+0x -> join=0, part=0), trailing '.' safety before consonants, and
   RP LOT (@) + syllabic lateral (L) through clarus_lt_exec -> en_wp_parse -> en_wp_rules(EN_GB). */
static void part_gb_centring_and_vowels(void)
{
    enum { GB_NC = 12 };
    int8_t   zmat[3 * TOY_H * TOY_DIN];
    int16_t  smat[3 * TOY_H > CLARUS_LT_V3_VOCAB_CH ? 3 * TOY_H : CLARUS_LT_V3_VOCAB_CH];
    int16_t  zvec[3 * TOY_H];
    int16_t  bout[GB_NC];
    int8_t   wout[GB_NC * TOY_DH];
    int16_t  wout_s[GB_NC];
    int8_t   trans[(GB_NC + 1) * GB_NC];
    int16_t  trans_s[GB_NC + 1];
    strbuf   sb;
    uint8_t *sec;
    size_t   sz = 0;
    clarus_lt_view v;

    memset(zmat, 0, sizeof zmat);
    memset(zvec, 0, sizeof zvec);
    memset(wout, 0, sizeof wout);
    memset(trans, 0, sizeof trans);
    for (unsigned i = 0; i < CLARUS_COUNT(smat); i++) smat[i] = 100;
    for (unsigned i = 0; i < GB_NC; i++) wout_s[i] = 100;
    for (unsigned i = 0; i <= GB_NC; i++) trans_s[i] = 400;

    /* Chunks: 0=_, 1=n, 2=k, 3=s, 4=t, 5=1Ix, 6=1Ex, 7=y1Ux, 8=1Y., 9=0x, 10=1@, 11=0L */
    bout[0]  = -4000;
    bout[1]  =  2000;
    bout[2]  =  2000;
    bout[3]  =  2000;
    bout[4]  =  2000;
    bout[5]  =  2000;
    bout[6]  =  2000;
    bout[7]  =  2000;
    bout[8]  =  2000;
    bout[9]  =  2000;
    bout[10] =  2000;
    bout[11] =  2000;

    sb_init(&sb);
    sb_puts(&sb,
            "#: clarus-data 1\n"
            "#: kind lts\n"
            "g2p\t1\t12\t2\t4\t4\n"
            "chunk\t0\t_\t0\n"
            "chunk\t1\tn\t0\n"
            "chunk\t2\tk\t0\n"
            "chunk\t3\ts\t0\n"
            "chunk\t4\tt\t0\n"
            "chunk\t5\t1Ix\t1\n"
            "chunk\t6\t1Ex\t1\n"
            "chunk\t7\ty1Ux\t1\n"
            "chunk\t8\t1Y.\t1\n"
            "chunk\t9\t0x\t0\n"
            "chunk\t10\t1@\t1\n"
            "chunk\t11\t0L\t0\n");
    for (unsigned ch = 0; ch < 26u; ch++) {
        char        line[48];
        char        c = (char)('a' + ch);
        const char *lst;

        if (c == 'n')      lst = "1,0";
        else if (c == 'k') lst = "2,0";
        else if (c == 's') lst = "3,0";
        else if (c == 't') lst = "4,0";
        else if (c == 'e') lst = "5,0";
        else if (c == 'a') lst = "6,9,0";
        else if (c == 'u') lst = "7,0";
        else if (c == 'i') lst = "8,0";
        else if (c == 'o') lst = "10,0";
        else if (c == 'l') lst = "11,0";
        else               lst = "0";
        snprintf(line, sizeof line, "lmap\t%c\t%s\n", c, lst);
        sb_puts(&sb, line);
    }
    append_mat(&sb, "emb",   CLARUS_LT_V3_VOCAB_CH, TOY_DE,  zmat, smat);
    append_mat(&sb, "wx1f",  3 * TOY_H,             TOY_DIN, zmat, smat);
    append_mat(&sb, "wh1f",  3 * TOY_H,             TOY_H,   zmat, smat);
    append_mat(&sb, "wx1b",  3 * TOY_H,             TOY_DIN, zmat, smat);
    append_mat(&sb, "wh1b",  3 * TOY_H,             TOY_H,   zmat, smat);
    append_mat(&sb, "wx2f",  3 * TOY_H,             TOY_DH,  zmat, smat);
    append_mat(&sb, "wh2f",  3 * TOY_H,             TOY_H,   zmat, smat);
    append_mat(&sb, "wx2b",  3 * TOY_H,             TOY_DH,  zmat, smat);
    append_mat(&sb, "wh2b",  3 * TOY_H,             TOY_H,   zmat, smat);
    append_mat(&sb, "wout",  GB_NC,                 TOY_DH,  wout, wout_s);
    append_mat(&sb, "trans", GB_NC + 1,             GB_NC,   trans, trans_s);
    append_vec(&sb, "b1f",   3 * TOY_H, zvec);
    append_vec(&sb, "b1b",   3 * TOY_H, zvec);
    append_vec(&sb, "b2f",   3 * TOY_H, zvec);
    append_vec(&sb, "b2b",   3 * TOY_H, zvec);
    append_vec(&sb, "bout",  GB_NC,     bout);

    sec = compile_v3(sb.s, false, &sz);
    sb_free(&sb);
    CHECK(sec != NULL);
    if (sec == NULL) return;
    CHECK_EQ(clarus_lt_open(&v, sec, sz), 0);
    CHECK_EQ(clarus_lt_validate(&v), 0);

    {
        static const struct {
            const char *word;
            const char *raw;
            const char *gb_out;
            int         check_idx;
            uint8_t     want_join;
            uint8_t     want_part;
        } cases[] = {
            /* Centring diphthongs Ix/Ex/yUx: offglide 'x' sets join=1 -> single syllable. */
            { "ner",  "n1Ix",    ".1nIx",    2, 1, 0 },
            { "sar",  "s1Ex",    ".1sEx",    2, 1, 0 },
            { "kur",  "ky1Ux",   ".1kyUx",   3, 1, 0 },
            /* Split hiatus 1Y. + 0x: '.' prevents join without setting part -> two syllables. */
            { "siat", "s1Y.0xt", ".1sY.0xt", 2, 0, 0 },
            /* Trailing '.' before consonant never sets part -> normal single syllable. */
            { "sit",  "s1Y.t",   ".1sYt",    2, 0, 0 },
            /* RP LOT '@' and syllabic lateral 'L' without US flapping. */
            { "kotl", "k1@t0L",  ".1k@.0tL", 3, 0, 0 }
        };
        clarus_buf out = CLARUS_BUF_INIT;

        for (size_t i = 0; i < CLARUS_COUNT(cases); i++) {
            en_wp w;

            CHECK_EQ(run_word(&v, 0, cases[i].word, 0), 0);
            CHECK_STR((const char *)g_cap.out, cases[i].raw);
            CHECK_EQ(en_wp_parse(&w, g_cap.out, g_cap.n), 0);
            CHECK(cases[i].check_idx < w.n);
            CHECK_EQ(w.join[cases[i].check_idx], cases[i].want_join);
            CHECK_EQ(w.part[cases[i].check_idx], cases[i].want_part);
            en_wp_stress(&w);
            en_wp_rules(&w, EN_GB, (const uint8_t *)cases[i].word, strlen(cases[i].word), 0);
            out.len = 0;
            CHECK_EQ(en_wp_print(&w, &out), 0);
            CHECK_EQ(clarus_buf_putc(&out, 0), 0);
            CHECK_STR((const char *)out.p, cases[i].gb_out);
        }
        /* Contrast joined "n1Ix" (join=1 -> .1nIx) against split "n1I.0x" (join=0 -> .1nI.0x). */
        {
            en_wp w;
            CHECK_EQ(en_wp_parse(&w, (const uint8_t *)"n1I.0x", 6), 0);
            CHECK_EQ(w.n, 3);
            CHECK_EQ(w.st[1], 1u);
            CHECK_EQ(w.st[2], 0u);
            CHECK_EQ(w.join[2], 0u);
            en_wp_syllabify(&w, EN_CV_GB_OFF);
            out.len = 0;
            CHECK_EQ(en_wp_print(&w, &out), 0);
            CHECK_EQ(clarus_buf_putc(&out, 0), 0);
            CHECK_STR((const char *)out.p, ".1nI.0x");
        }
        clarus_buf_free(&out);
    }
    free(sec);
}

/* Verify word.c skips legacy vowel_before_r/give_nucleus on V3 G2P packs (enus & engb) while
   keeping V1/V2 rule behavior intact on non-V3 languages (e.g. dede / frfr). */
static void part_en_g2p_word_hook(void)
{
    static const struct { const char *word; const char *want; } us_cases[] = {
        { "siren",  ".1sYr.0Xn"    },
        { "pirate", ".1pYr.0Xt"    },
        { "virus",  ".1vYr.0xs"    },
        { "safari", ".0sx.1far.0i" },
        { "garage", ".0gx.1raZ"    },
        { "mirage", ".0mx.1raZ"    }
    };
    static const struct { const char *word; const char *want; } gb_cases[] = {
        /* Authentic RP centring diphthongs, split hiatus, non-rhotic codas, LOT '@', syllabic 'L' */
        { "near",     ".1nIx"              },
        { "square",   ".1skwEx"            },
        { "cure",     ".1kyUx"             },
        { "curious",  ".1kyUx.0ri.0xs"     },
        { "science",  ".1sY.0xns"          },
        { "quiet",    ".1kwY.0xt"          },
        { "power",    ".1pW.0x"            },
        { "water",    ".1wc.0tx"           },
        { "bird",     ".1bRd"              },
        { "hospital", ".1h@.0spX.0tL"      },
        { "bottle",   ".1b@.0tL"           },
        /* British RP OOV G2P + word-level stress */
        { "diorama",  ".2dY.0x.1ra.0mx"    },
        { "privet",   ".1prI.0vXt"         },
        { "frowsy",   ".1frW.0zi"          },
        { "cerulean", ".0sx.1ru.0li.0xn"   },
        { "jezebel",  ".1JE.0zx.2bEl"      },
        { "plokle",   ".1plo.0kL"          },
        { "plotle",   ".1plo.0tL"          },
        { "kneazle",  ".1ni.0zL"           },
        { "frabjous", ".1frAb.0Jxs"        },
        { "aragorn",  ".1A.0rx.2gcn"       }
    };
    const clarus_lang *us = NULL, *gb = NULL, *v12 = NULL;

    for (int i = 0; i < clarus_lang_count(); i++) {
        const clarus_lang *L = clarus_lang_at(i);
        if (strcmp(L->tag, "enus") == 0) us = L;
        if (strcmp(L->tag, "engb") == 0) gb = L;
        if (v12 == NULL && (strcmp(L->tag, "dede") == 0 || strcmp(L->tag, "frfr") == 0)) v12 = L;
    }
    if (us != NULL) {
        clarus_langdata d;
        clarus_buf b = CLARUS_BUF_INIT;

        CHECK_EQ(clarus_langdata_open(&d, us->pack, *us->pack_size, NULL, NULL), 0);
        CHECK(clarus_lts_is_g2p(&d));
        for (size_t i = 0; i < sizeof us_cases / sizeof us_cases[0]; i++) {
            int src = 0;
            b.len = 0;
            CHECK_EQ(en_word_pron(&d, EN_US, (const uint8_t *)us_cases[i].word,
                                  strlen(us_cases[i].word), 0, EN_WM_NO_LEXICON, &b, &src), 0);
            CHECK_EQ(clarus_buf_putc(&b, 0), 0);
            CHECK_EQ(src, EN_WS_RULES);
            CHECK_STR((const char *)b.p, us_cases[i].want);
        }
        clarus_buf_free(&b);
    }
    if (gb != NULL) {
        clarus_langdata d;
        clarus_buf b = CLARUS_BUF_INIT;

        CHECK_EQ(clarus_langdata_open(&d, gb->pack, *gb->pack_size, NULL, NULL), 0);
        CHECK(clarus_lts_is_g2p(&d));
        for (size_t i = 0; i < sizeof gb_cases / sizeof gb_cases[0]; i++) {
            int src = 0;
            b.len = 0;
            CHECK_EQ(en_word_pron(&d, EN_GB, (const uint8_t *)gb_cases[i].word,
                                  strlen(gb_cases[i].word), 0, EN_WM_NO_LEXICON, &b, &src), 0);
            CHECK_EQ(clarus_buf_putc(&b, 0), 0);
            CHECK_EQ(src, EN_WS_RULES);
            CHECK_STR((const char *)b.p, gb_cases[i].want);
        }
        /* Vowel-less token still triggers letter-by-letter spelling in EN_GB. */
        {
            int src = 0;
            b.len = 0;
            CHECK_EQ(en_word_pron(&d, EN_GB, (const uint8_t *)"zdr", 3, 0, EN_WM_NO_LEXICON, &b, &src), 0);
            CHECK_EQ(src, EN_WS_LETTERS);
        }
        clarus_buf_free(&b);
    }
    if (v12 != NULL) {
        clarus_langdata d;
        CHECK_EQ(clarus_langdata_open(&d, v12->pack, *v12->pack_size, NULL, NULL), 0);
        CHECK(!clarus_lts_is_g2p(&d));
    }
}

int main(void)
{
    part_hand_crafted();
    part_bit_exact_reference();
    part_compiler_refusals();
    part_budget_and_fuzz();
    part_extreme_overflow();
    part_gb_centring_and_vowels();
    part_en_g2p_word_hook();
    return clarus_test_end();
}
