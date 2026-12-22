/*
 * tests/unit/t_zh_text.c -- unit & case tests for Mandarin (zhcn, 0x00060000) and Taiwanese
 * Mandarin (zhtw, 0x00060001) text analysis (`lang/zh/src/`).
 *
 * Covers: accepted/rejected code sets, GB2312/GBK trail-byte recovery, Big5, UTF-16LE BOM &
 * surrogates, fullwidth normalization, typed Pinyin mode, `ext`/`main` user dicts, polyphone
 * disambiguation, yi/bu/erhua/coda-assim/AA/liaison sandhi, numbers/dates/times/currency/units,
 * punctuation pauses & stretch splits, cancellation, and `lang/{zhcn,zhtw}/cases/report.tsv`.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "test.h"
#include "base/arena.h"
#include "lang/lang.h"
#include "lang/langdata.h"
#include "text/dict.h"
#include "text/input.h"
#include "text/pron.h"

typedef struct kv_entry {
    int            vol;
    const uint8_t *key;
    size_t         key_len;
    const char    *val;
} kv_entry;

typedef struct test_ctx {
    const kv_entry *dict;
    size_t          ndict;
    bool            cancel;
} test_ctx;

static int test_dict_cb(void *ctx, int volume, const uint8_t *key, size_t n, clarus_buf *out)
{
    const test_ctx *tc = ctx;
    if (tc == NULL || tc->dict == NULL)
        return 0;
    for (size_t i = 0; i < tc->ndict; i++) {
        if (tc->dict[i].vol == volume && tc->dict[i].key_len == n &&
            memcmp(tc->dict[i].key, key, n) == 0) {
            const char *v = tc->dict[i].val;
            for (size_t j = 0; v[j] != '\0'; j++) {
                if (clarus_buf_putc(out, (uint8_t)v[j]) != 0)
                    return -1;
            }
            return 1;
        }
    }
    return 0;
}

static bool test_cancel_cb(void *ctx)
{
    const test_ctx *tc = ctx;
    return tc != NULL && tc->cancel;
}

static int run_report_full(const clarus_lang *lg, const clarus_langdata *L, uint32_t cs_word,
                           const uint8_t *bytes, size_t len, unsigned flags,
                           const kv_entry *dict, size_t ndict, bool cancel_flag,
                           clarus_buf *out_rep, uint32_t *out_stretches,
                           int32_t *last_ptype, int16_t *last_brk_ms)
{
    test_ctx tc = { dict, ndict, cancel_flag };
    clarus_lang_env env = { .ctx = &tc, .dict = test_dict_cb, .cancelled = test_cancel_cb };
    clarus_lang_state *st = NULL;
    clarus_input *in = NULL;
    clarus_arena *a = NULL;
    clarus_text_state ts;
    size_t used = 0;
    int rc;

    if (out_stretches) *out_stretches = 0;
    if (last_ptype) *last_ptype = -1;
    if (last_brk_ms) *last_brk_ms = -1;

    rc = lg->ops->open(lg, L, &env, &st);
    if (rc != 0)
        return rc;
    if (clarus_input_create(&in) != 0 || clarus_arena_create(&a, 1u << 16, 1u << 26) != 0) {
        if (in) clarus_input_destroy(in);
        lg->ops->close(st);
        return CLARUS_E_NOMEM;
    }
    memset(&ts, 0, sizeof ts);
    rc = clarus_input_text(in, L, (cs_word >> 8) & 0xFFu, bytes, len, flags, 0, &used);
    if (rc == 0) {
        for (int guard = 0; !clarus_input_empty(in) && guard < 128; guard++) {
            clarus_unit_in ui;
            clarus_unit_out uo;
            memset(&ui, 0, sizeof ui);
            ui.item = clarus_input_items(in, &ui.nitem, &ui.text, &ui.first_byte);
            ui.complete = true;
            ui.ts = ts;
            ui.utt = 1;
            if (ui.nitem == 0)
                break;
            clarus_arena_reset(a);
            memset(&uo, 0, sizeof uo);
            rc = lg->ops->next_unit(st, &ui, a, &uo);
            if (rc < 0)
                break;
            rc = 0;
            ts = uo.ts;
            if (uo.stretch != NULL) {
                const char *where = NULL;
                CHECK_EQ(clarus_stretch_check(&L->inv, uo.stretch, CLARUS_CHK_TEXT, &where), 0);
                if (out_stretches)
                    (*out_stretches)++;
                if (last_ptype && uo.stretch->nphrase > 0)
                    *last_ptype = uo.stretch->phrase[uo.stretch->nphrase - 1u].type;
                if (last_brk_ms && uo.stretch->nbrk > 0)
                    *last_brk_ms = uo.stretch->brk[uo.stretch->nbrk - 1u].ms;
                if (clarus_report_write(L, uo.stretch, out_rep) < 0) {
                    rc = CLARUS_E_INTERNAL;
                    break;
                }
            }
            if (uo.items == 0 && uo.bytes <= ui.first_byte)
                break;
            clarus_input_consume(in, uo.items, uo.bytes);
        }
    }
    clarus_arena_destroy(a);
    clarus_input_destroy(in);
    lg->ops->close(st);
    return rc;
}

static size_t unescape_bytes(const char *s, uint8_t *out, size_t cap)
{
    size_t o = 0;
    for (size_t i = 0; s[i] && o < cap; i++) {
        unsigned v = 0;
        if (s[i] == '\\' && s[i + 1] == 'x' && sscanf(s + i + 2, "%2x", &v) == 1) {
            out[o++] = (uint8_t)v;
            i += 3;
        } else {
            out[o++] = (uint8_t)s[i];
        }
    }
    return o;
}

static void run_case_file(const clarus_lang *lg, const clarus_langdata *L, const char *path)
{
    FILE *f = fopen(path, "r");
    char line[4096];
    int lineno = 0, ran = 0;

    CHECK(f != NULL);
    if (f == NULL)
        return;

    while (fgets(line, sizeof line, f) != NULL) {
        lineno++;
        if (line[0] == '#' || line[0] == '!' || line[0] == '\n' || line[0] == '\r')
            continue;
        line[strcspn(line, "\r\n")] = '\0';
        char *want = strchr(line, '\t');
        if (want == NULL)
            continue;
        *want++ = '\0';
        char *src = strchr(want, '\t');
        if (src != NULL)
            *src = '\0';

        uint8_t bytes[1024];
        size_t n = unescape_bytes(line, bytes, sizeof bytes);
        clarus_buf rep = CLARUS_BUF_INIT;
        clarus_test_checks++;
        int rc = run_report_full(lg, L, lg->id, bytes, n, 0u, NULL, 0, false, &rep, NULL, NULL, NULL);
        const char *got = rep.p ? (const char *)rep.p : "";
        size_t glen = rep.len;
        while (glen > 0 && got[0] == ' ') {
            got++;
            glen--;
        }
        if (rc != 0 || glen != strlen(want) || memcmp(got, want, glen) != 0) {
            clarus_test_failures++;
            fprintf(stderr, "%s:%d: rc=%d got \"%.*s\", want \"%s\"\n",
                    path, lineno, rc, (int)glen, got, want);
        }
        clarus_buf_free(&rep);
        ran++;
    }
    fclose(f);
    CHECK(ran >= 25);
}

/* A screen reader can queue many cursor marks at the same word. Check
   both ends of a stretch, including more than eight at one position. */
static void check_cursor_marks(const clarus_lang *lg, const clarus_langdata *L)
{
    clarus_lang_state *st = NULL;
    clarus_input *in = NULL;
    clarus_arena *a = NULL;
    clarus_unit_in ui = {0};
    clarus_unit_out uo = {0};
    clarus_ctl mark = { .kind = CLARUS_C_MARK_INDEX };
    size_t used = 0;

    CHECK_EQ(lg->ops->open(lg, L, NULL, &st), 0);
    CHECK_EQ(clarus_input_create(&in), 0);
    CHECK_EQ(clarus_arena_create(&a, 1u << 16, 1u << 26), 0);
    if (st && in && a) {
        for (int i = 0; i < 24; i++) {
            if (i == 12)
                CHECK_EQ(clarus_input_text(in, L, 0, (const uint8_t *)"TV", 2, 0, 0, &used), 0);
            mark.value = i + 1;
            CHECK_EQ(clarus_input_ctl(in, &mark), 0);
        }
        ui.item = clarus_input_items(in, &ui.nitem, &ui.text, &ui.first_byte);
        ui.complete = true;
        ui.utt = 1;
        CHECK_EQ(lg->ops->next_unit(st, &ui, a, &uo), 1);
        CHECK(uo.stretch != NULL);
        if (uo.stretch) {
            CHECK_EQ(uo.stretch->nctl, 24);
            CHECK_EQ(uo.stretch->ntail_ctl, 12);
            for (uint32_t i = 0; i < uo.stretch->nctl; i++) {
                CHECK_EQ(uo.stretch->ctl[i].kind, CLARUS_C_MARK_INDEX);
                CHECK_EQ(uo.stretch->ctl[i].value, (int)i + 1);
            }
        }
    }
    if (a) clarus_arena_destroy(a);
    if (in) clarus_input_destroy(in);
    if (st) lg->ops->close(st);
}

static void test_zhcn_and_zhtw(void)
{
    const clarus_lang *cn = clarus_lang_find(0x00060000u);
    const clarus_lang *tw = clarus_lang_find(0x00060001u);
    clarus_langdata Lcn, Ltw;

    CHECK(cn != NULL && tw != NULL);
    if (cn == NULL || tw == NULL)
        return;

    CHECK_EQ(clarus_langdata_open(&Lcn, cn->pack, *cn->pack_size, NULL, NULL), CLARUS_E_OK);
    CHECK_EQ(clarus_langdata_open(&Ltw, tw->pack, *tw->pack_size, NULL, NULL), CLARUS_E_OK);
    check_cursor_marks(cn, &Lcn);
    check_cursor_marks(tw, &Ltw);

    /* 1. Code-set acceptance & rejection */
    {
        static const uint8_t ok_ascii[] = "TV.";
        clarus_buf rep = CLARUS_BUF_INIT;
        CHECK_EQ(run_report_full(cn, &Lcn, 0x00060000u, ok_ascii, 3, 0, NULL, 0, false, &rep, NULL, NULL, NULL), 0);
        clarus_buf_free(&rep);
        CHECK_EQ(run_report_full(cn, &Lcn, 0x00060100u, ok_ascii, 3, 0, NULL, 0, false, &rep, NULL, NULL, NULL), 0);
        clarus_buf_free(&rep);
        CHECK_EQ(run_report_full(cn, &Lcn, 0x00060200u, ok_ascii, 3, 0, NULL, 0, false, &rep, NULL, NULL, NULL), 0);
        clarus_buf_free(&rep);
        /* Unsupported zhcn code set 0x00060300 returns CLARUS_E_ARG */
        CHECK_EQ(run_report_full(cn, &Lcn, 0x00060300u, ok_ascii, 3, 0, NULL, 0, false, &rep, NULL, NULL, NULL), CLARUS_E_ARG);
        clarus_buf_free(&rep);

        CHECK_EQ(run_report_full(tw, &Ltw, 0x00060001u, ok_ascii, 3, 0, NULL, 0, false, &rep, NULL, NULL, NULL), 0);
        clarus_buf_free(&rep);
        CHECK_EQ(run_report_full(tw, &Ltw, 0x00060101u, ok_ascii, 3, 0, NULL, 0, false, &rep, NULL, NULL, NULL), 0);
        clarus_buf_free(&rep);
        /* 0x00060201 is refused for zhtw per spec 20 */
        CHECK_EQ(run_report_full(tw, &Ltw, 0x00060201u, ok_ascii, 3, 0, NULL, 0, false, &rep, NULL, NULL, NULL), CLARUS_E_ARG);
        clarus_buf_free(&rep);
    }

    /* 2. UTF-16LE (BOM + BMP Traditional + Surrogate + trailing incomplete byte) on 0x60800 and 0x60801 */
    {
        /* BOM + "花" (U+82B1) + Ext-B Hanzi U+20000 (D840 DC00) + "." (U+002E) */
        static const uint8_t u16_bom[] = {
            0xFF, 0xFE, 0xB1, 0x82, 0x40, 0xD8, 0x00, 0xDC, 0x2E, 0x00
        };
        clarus_buf r_cn = CLARUS_BUF_INIT, r_tw = CLARUS_BUF_INIT;
        CHECK_EQ(run_report_full(cn, &Lcn, 0x00060800u, u16_bom, sizeof u16_bom, 0, NULL, 0, false, &r_cn, NULL, NULL, NULL), 0);
        CHECK_EQ(run_report_full(tw, &Ltw, 0x00060801u, u16_bom, sizeof u16_bom, 0, NULL, 0, false, &r_tw, NULL, NULL, NULL), 0);
        CHECK(r_cn.p != NULL && strstr((const char *)r_cn.p, "hwa") != NULL);
        CHECK(r_tw.p != NULL && strcmp((const char *)r_cn.p, (const char *)r_tw.p) == 0);
        clarus_buf_free(&r_cn);
        clarus_buf_free(&r_tw);
    }

    /* 3. Non-GB2312 trail-byte recovery vs high-trail drop on zhcn 0x60000 */
    {
        /* 0xD4 0x4B -> invalid GB2312 lead + ASCII 'K'; 0x88 0xA1 -> high-trail dropped completely */
        static const uint8_t raw_gbk[] = { 0xD4, 0x4B, 0x2E, 0x88, 0xA1 };
        clarus_buf rep = CLARUS_BUF_INIT;
        CHECK_EQ(run_report_full(cn, &Lcn, 0x00060000u, raw_gbk, sizeof raw_gbk, 0, NULL, 0, false, &rep, NULL, NULL, NULL), 0);
        CHECK_STR(rep.p ? (const char *)rep.p : "", " `2 `[+.41ke].");
        clarus_buf_free(&rep);
    }

    /* 4. Cross-script Big5 via zhcn 0x00060100 matches zhtw 0x00060001 on Traditional characters */
    {
        /* "花朵。" in Big5: AEB4 AFC2 A143 */
        static const uint8_t b5[] = { 0xAE, 0xB4, 0xAF, 0xC2, 0xA1, 0x43 };
        clarus_buf r_cn = CLARUS_BUF_INIT, r_tw = CLARUS_BUF_INIT;
        CHECK_EQ(run_report_full(cn, &Lcn, 0x00060100u, b5, sizeof b5, 0, NULL, 0, false, &r_cn, NULL, NULL, NULL), 0);
        CHECK_EQ(run_report_full(tw, &Ltw, 0x00060001u, b5, sizeof b5, 0, NULL, 0, false, &r_tw, NULL, NULL, NULL), 0);
        CHECK(r_cn.p != NULL && r_tw.p != NULL);
        CHECK_STR((const char *)r_cn.p, (const char *)r_tw.p);
        clarus_buf_free(&r_cn);
        clarus_buf_free(&r_tw);
    }

    /* 5. Typed Pinyin mode (0x60200 zhcn, 0x60101 zhtw): apical, palatals, umlauts, -iu alternation, CP1252 u-umlaut */
    {
        static const char *typed = "zhi1 ci2 shi3 ri4 qiu1 jia1 xian1 nyu3 lyu4 n\xFC" "3 nv xiu3 liu2 you3.";
        clarus_buf r_cn = CLARUS_BUF_INIT, r_tw = CLARUS_BUF_INIT;
        CHECK_EQ(run_report_full(cn, &Lcn, 0x00060200u, (const uint8_t *)typed, strlen(typed), 0,
                                 NULL, 0, false, &r_cn, NULL, NULL, NULL), 0);
        CHECK_EQ(run_report_full(tw, &Ltw, 0x00060101u, (const uint8_t *)typed, strlen(typed), 0,
                                 NULL, 0, false, &r_tw, NULL, NULL, NULL), 0);
        CHECK_STR((const char *)r_cn.p,
                  " `2 `[+.11ZR] `2 `[+.21Tc] `2 `[+.31SR] `2 `[+.41rR]"
                  " `2 `[+.11qyu] `2 `[+.11ja] `2 `[+.11xAn] `2 `[+.31nyY]"
                  " `2 `[+.41lyY] `2 `[+.31nu] `2 `[+.41en] `2 `[+.41vi] `2 `[+.31xyO] `2 `[+.21lyu] `2 `[+.31yO].");
        CHECK_STR((const char *)r_cn.p, (const char *)r_tw.p);
        clarus_buf_free(&r_cn);
        clarus_buf_free(&r_tw);
    }

    /* 6. User dictionaries: `ext` (native Hanzi pre-seg) and `main` (ASCII post-romanization) */
    {
        /* "花朵" in GB2312: BBA8 B6E4 */
        static const uint8_t key_han[] = { 0xBB, 0xA8, 0xB6, 0xE4 };
        static const uint8_t key_lat[] = "acme";
        static const kv_entry dicts[] = {
            { CLARUS_DICT_EXT, key_han, sizeof key_han, "luo4 ye4" },
            { CLARUS_DICT_MAIN, key_lat, 4, "ming2 tian1" },
        };
        static const uint8_t txt_ext[] = { 0xBB, 0xA8, 0xB6, 0xE4, '.' };
        clarus_buf r1 = CLARUS_BUF_INIT, r2 = CLARUS_BUF_INIT;
        CHECK_EQ(run_report_full(cn, &Lcn, 0x00060000u, txt_ext, sizeof txt_ext, 0,
                                 dicts, 2, false, &r1, NULL, NULL, NULL), 0);
        CHECK_STR((const char *)r1.p, " `2 `[+.43lwo.41yE].");
        CHECK_EQ(run_report_full(cn, &Lcn, 0x00060000u, (const uint8_t *)"acme.", 5, 0,
                                 dicts, 2, false, &r2, NULL, NULL, NULL), 0);
        CHECK_STR((const char *)r2.p, " `2 `[+.21mIG] `2 `[+.11tyAn].");
        clarus_buf_free(&r1);
        clarus_buf_free(&r2);
    }

    /* 7. Multi-stretch boundary splitting & prosodic p_type / break ms checks */
    {
        /* ";" (p_type 2, 250ms), "?" (p_type 3, 500ms), "?!" (p_type 4, 500ms), "!" (p_type 5), "!!" (p_type 6) */
        const char *multi = "zhe4;na4?wei4?!ma1!ba4!!";
        clarus_buf rep = CLARUS_BUF_INIT;
        uint32_t ns = 0;
        int32_t pt = -1;
        int16_t bms = -1;
        CHECK_EQ(run_report_full(cn, &Lcn, 0x00060200u, (const uint8_t *)multi, strlen(multi), 0,
                                 NULL, 0, false, &rep, &ns, &pt, &bms), 0);
        CHECK_EQ(ns, 5u);
        CHECK_EQ(pt, 6);
        CHECK_EQ(bms, 500);
        clarus_buf_free(&rep);
    }

    /* 8. Streaming incomplete vs complete utterance buffering & cooperative cancellation */
    {
        clarus_lang_env env = { NULL, NULL, test_cancel_cb };
        test_ctx tc = { NULL, 0, false };
        env.ctx = &tc;
        clarus_lang_state *st = NULL;
        clarus_input *in = NULL;
        clarus_arena *a = NULL;
        clarus_unit_in ui;
        clarus_unit_out uo;
        size_t used = 0;

        CHECK_EQ(cn->ops->open(cn, &Lcn, &env, &st), 0);
        CHECK_EQ(clarus_input_create(&in), 0);
        CHECK_EQ(clarus_arena_create(&a, 1u << 14, 1u << 22), 0);
        CHECK_EQ(clarus_input_text(in, &Lcn, 2u, (const uint8_t *)"ni3 hao3", 8, 0, 0, &used), 0);
        memset(&ui, 0, sizeof ui);
        ui.item = clarus_input_items(in, &ui.nitem, &ui.text, &ui.first_byte);
        ui.complete = false;
        ui.utt = 1;
        memset(&uo, 0, sizeof uo);
        /* Without sentence punctuation or complete=true, wait for more input */
        CHECK_EQ(cn->ops->next_unit(st, &ui, a, &uo), 0);
        CHECK(uo.stretch == NULL);
        /* Now complete=true emits stretch */
        ui.complete = true;
        CHECK_EQ(cn->ops->next_unit(st, &ui, a, &uo), 1);
        CHECK(uo.stretch != NULL && uo.stretch->nsyl == 2);
        /* Cancellation returns CLARUS_E_CANCELLED */
        tc.cancel = true;
        clarus_arena_reset(a);
        CHECK_EQ(cn->ops->next_unit(st, &ui, a, &uo), CLARUS_E_CANCELLED);
        clarus_arena_destroy(a);
        clarus_input_destroy(in);
        cn->ops->close(st);
    }

    /* 9. Run freshly invented ZHCN and ZHTW case suites */
    run_case_file(cn, &Lcn, "lang/zhcn/cases/report.tsv");
    run_case_file(tw, &Ltw, "lang/zhtw/cases/report.tsv");
}

int main(void)
{
    test_zhcn_and_zhtw();
    return clarus_test_end();
}
