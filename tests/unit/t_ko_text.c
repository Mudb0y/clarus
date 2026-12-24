/*
 * tests/unit/t_ko_text.c -- unit tests for Korean (kokr) text analysis.
 *
 * Exercises encodings (CP949/UHC code_set 0 & UTF-16LE code_set 8), Jamo decomposition,
 * ordered phonology (coda neutralization, cluster reduction, liaison, palatalization,
 * h-aspiration/deletion, nasalization, liquidization, tensification, allophony, clean hye),
 * Unihan Hanja + dueum-beopchik, numerals/counters/dates/times/currency, Latin Condition A/B,
 * prosodic word stress/phrases/breaks, user dicts (ext/main), and forced stretch splits.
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
#include "../../lang/ko/src/ko.h"

static bool never_cancel(void *ctx)
{
    (void)ctx;
    return false;
}

typedef struct mock_dict {
    const char *ext_key;
    const char *ext_val;
    const char *main_key;
    const char *main_val;
} mock_dict;

static int mock_dict_fn(void *ctx, int volume, const uint8_t *key, size_t n, clarus_buf *out)
{
    const mock_dict *d = ctx;
    if (d == NULL)
        return 0;
    if (volume == CLARUS_DICT_EXT && d->ext_key != NULL &&
        strlen(d->ext_key) == n && memcmp(d->ext_key, key, n) == 0) {
        clarus_buf_append(out, d->ext_val, strlen(d->ext_val));
        return 1;
    }
    if (volume == CLARUS_DICT_MAIN && d->main_key != NULL &&
        strlen(d->main_key) == n && memcmp(d->main_key, key, n) == 0) {
        clarus_buf_append(out, d->main_val, strlen(d->main_val));
        return 1;
    }
    return 0;
}

static size_t append_u16le(uint8_t *dst, size_t pos, uint16_t u)
{
    dst[pos] = (uint8_t)(u & 0xFFu);
    dst[pos + 1] = (uint8_t)((u >> 8) & 0xFFu);
    return pos + 2;
}

static size_t str_to_u16le(const uint32_t *cps, size_t n, bool with_bom, uint8_t *dst)
{
    size_t pos = 0;
    if (with_bom)
        pos = append_u16le(dst, pos, 0xFEFFu);
    for (size_t i = 0; i < n; i++) {
        uint32_t c = cps[i];
        if (c > 0xFFFFu) {
            uint32_t u = c - 0x10000u;
            pos = append_u16le(dst, pos, (uint16_t)(0xD800u + (u >> 10)));
            pos = append_u16le(dst, pos, (uint16_t)(0xDC00u + (u & 0x3FFu)));
        } else {
            pos = append_u16le(dst, pos, (uint16_t)c);
        }
    }
    return pos;
}

static int run_bytes(const clarus_lang *lg, const clarus_langdata *L, int code_set,
                     const uint8_t *bytes, size_t len, unsigned flags,
                     const mock_dict *dict, clarus_buf *rep_out,
                     uint8_t *stresses, size_t *nstress_out,
                     int *first_wt_out, int *brk_ms_count_30)
{
    clarus_lang_env env = { (void *)dict, mock_dict_fn, never_cancel };
    clarus_lang_state *st = NULL;
    clarus_input *in = NULL;
    clarus_arena *a = NULL;
    clarus_text_state ts;
    size_t consumed = 0, used_total = 0;
    uint32_t u_idx = 0;
    int units = 0, rc = 0;

    memset(&ts, 0, sizeof ts);
    ts.pause_mode = CLARUS_DEF_PAUSE_MODE;
    CHECK_EQ(lg->ops->open(lg, L, &env, &st), 0);
    CHECK_EQ(clarus_input_create(&in), 0);
    CHECK_EQ(clarus_arena_create(&a, 1u << 15, 1u << 24), 0);

    if (code_set == 8) {
        /* Feed raw UTF-16LE directly as an clarus_item when testing code_set 8 unit interface. */
        clarus_item item;
        memset(&item, 0, sizeof item);
        item.off = 0;
        item.len = (uint32_t)len;
        item.code_set = 8;

        clarus_unit_in ui;
        clarus_unit_out uo;
        size_t item_off = 0;
        while (item_off < len && units < 32) {
            memset(&ui, 0, sizeof ui);
            ui.item = &item;
            ui.nitem = 1;
            ui.text = bytes;
            ui.first_byte = item_off;
            ui.complete = true;
            ui.ts = ts;
            ui.utt = 1;
            ui.index = u_idx++;
            clarus_arena_reset(a);
            memset(&uo, 0, sizeof uo);
            rc = lg->ops->next_unit(st, &ui, a, &uo);
            CHECK(rc >= 0);
            if (rc == 1 && uo.stretch != NULL) {
                units++;
                if (rep_out != NULL)
                    CHECK(clarus_report_write(L, uo.stretch, rep_out) >= 0);
            }
            ts = uo.ts;
            if (uo.items > 0)
                break;
            if (uo.bytes <= item_off)
                break;
            item_off = uo.bytes;
        }
        clarus_input_destroy(in);
        clarus_arena_destroy(a);
        lg->ops->close(st);
        return units;
    }

    CHECK_EQ(clarus_input_text(in, L, (unsigned)code_set, bytes, len, flags, 0, &consumed), 0);
    while (!clarus_input_empty(in) && units < 64) {
        clarus_unit_in ui;
        clarus_unit_out uo;
        memset(&ui, 0, sizeof ui);
        ui.item = clarus_input_items(in, &ui.nitem, &ui.text, &ui.first_byte);
        ui.complete = true;
        ui.ts = ts;
        ui.utt = 1;
        ui.index = u_idx++;
        if (ui.nitem == 0)
            break;
        clarus_arena_reset(a);
        memset(&uo, 0, sizeof uo);
        rc = lg->ops->next_unit(st, &ui, a, &uo);
        CHECK(rc >= 0);
        if (rc == 1 && uo.stretch != NULL) {
            const clarus_stretch *s = uo.stretch;
            units++;
            if (rep_out != NULL)
                CHECK(clarus_report_write(L, s, rep_out) >= 0);
            if (stresses != NULL && nstress_out != NULL && s->nword > 0) {
                size_t k = s->word[0].nsyl;
                if (k > 16)
                    k = 16;
                for (size_t i = 0; i < k; i++)
                    stresses[i] = s->syl[s->word[0].syl0 + i].stress;
                *nstress_out = k;
            }
            if (first_wt_out != NULL && s->nword > 0)
                *first_wt_out = s->word[0].type;
            if (brk_ms_count_30 != NULL) {
                for (uint32_t b = 0; b < s->nbrk; b++) {
                    if (s->brk[b].kind == CLARUS_BK_PREDICTED)
                        (*brk_ms_count_30)++;
                }
            }
        }
        ts = uo.ts;
        used_total += uo.items;
        (void)used_total;
        if (uo.items == 0 && uo.bytes <= ui.first_byte)
            break;
        clarus_input_consume(in, uo.items, uo.bytes);
    }

    clarus_input_destroy(in);
    clarus_arena_destroy(a);
    lg->ops->close(st);
    return units;
}

static int run_u16_words(const clarus_lang *lg, const clarus_langdata *L,
                         const uint32_t *cps, size_t n, bool with_bom,
                         clarus_buf *rep_out, uint8_t *stresses, size_t *nstress_out,
                         int *first_wt_out, int *brk_count_out)
{
    uint8_t buf[512];
    size_t blen = str_to_u16le(cps, n, with_bom, buf);
    (void)stresses;
    (void)nstress_out;
    (void)first_wt_out;
    (void)brk_count_out;
    return run_bytes(lg, L, 8, buf, blen, 0, NULL, rep_out, NULL, NULL, NULL, NULL);
}

static void check_cp949_and_utf16(const clarus_lang *lg, const clarus_langdata *L)
{
    /* CP949 invented phrase "모래 바람." + stray lead 0x81 before space ignored cleanly. */
    static const uint8_t cp949_in[] = {
        0xB8, 0xF0, 0xB7, 0xA1, 0x20, /* 모래  */
        0x81, 0x20,                   /* invalid CP949 lead 0x81 + space */
        0xB9, 0xD9, 0xB6, 0xF7, 0x2E  /* 바람. */
    };
    clarus_buf rep = CLARUS_BUF_INIT;
    CHECK_EQ(run_bytes(lg, L, 0, cp949_in, sizeof cp949_in, 0, NULL, &rep, NULL, NULL, NULL, NULL), 1);
    CHECK_STR((const char *)rep.p, " `[.mo.rA] `[.pa.ram].");
    clarus_buf_free(&rep);

    /* UTF-16LE with BOM, without BOM, and with 4-byte non-BMP emoji skipped cleanly. */
    static const uint32_t u_cps[] = { 0xBAA8, 0xB798, 0x20, 0x1F600u, 0xBC14, 0xB78C, 0x2E };
    clarus_buf rep_bom = CLARUS_BUF_INIT, rep_nobom = CLARUS_BUF_INIT;
    CHECK_EQ(run_u16_words(lg, L, u_cps, sizeof u_cps / sizeof u_cps[0], true, &rep_bom, NULL, NULL, NULL, NULL), 1);
    CHECK_EQ(run_u16_words(lg, L, u_cps, sizeof u_cps / sizeof u_cps[0], false, &rep_nobom, NULL, NULL, NULL, NULL), 1);
    CHECK_STR((const char *)rep_bom.p, " `[.mo.rA.ba.ram].");
    CHECK_STR((const char *)rep_nobom.p, " `[.mo.rA.ba.ram].");
    clarus_buf_free(&rep_bom);
    clarus_buf_free(&rep_nobom);

    /* Truncated trailing CP949 high byte is dropped without failure. */
    static const uint8_t trunc_in[] = { 0xB8, 0xF0, 0x81 };
    rep = (clarus_buf)CLARUS_BUF_INIT;
    CHECK_EQ(run_bytes(lg, L, 0, trunc_in, sizeof trunc_in, 0, NULL, &rep, NULL, NULL, NULL, NULL), 1);
    CHECK_STR((const char *)rep.p, " `[.mo]");
    clarus_buf_free(&rep);
}

static void check_phonology_classes(const clarus_lang *lg, const clarus_langdata *L)
{
    struct {
        const uint8_t cp949[32];
        size_t        len;
        const char   *want;
    } cases[] = {
        /* 설정 */
        { { 0xBC, 0xB3, 0xC1, 0xA4 }, 4, " `[.sEl.'cc'E'ng']" },
        /* 필요 */
        { { 0xC7, 0xCA, 0xBF, 0xE4 }, 4, " `[.'ph'il.lyo]" },
        /* 문자 메시지 */
        { { 0xB9, 0xAE, 0xC0, 0xDA, 0x20, 0xB8, 0xDE, 0xBD, 0xC3, 0xC1, 0xF6 }, 11, " `[.mun.'cc'a.me.Si.Ji]" },
        /* 파일 열기 */
        { { 0xC6, 0xC4, 0xC0, 0xCF, 0x20, 0xBF, 0xAD, 0xB1, 0xE2 }, 9, " `[.'ph'a.il.lyEl.gi]" },
        /* 파일  열기 */
        { { 0xC6, 0xC4, 0xC0, 0xCF, 0x20, 0x20, 0xBF, 0xAD, 0xB1, 0xE2 }, 10, " `[.'ph'a.il] `[.yEl.gi]" },
        /* 새 메시지 */
        { { 0xBB, 0xF5, 0x20, 0xB8, 0xDE, 0xBD, 0xC3, 0xC1, 0xF6 }, 9, " `[.sA.me.Si.Ji]" },
        /* 7-coda neutralization: 밭 -> [.pat] */
        { { 0xB9, 0xE7 }, 2, " `[.pat]" },
        /* Liaison + intervocalic voicing + palatalization: 밭이 -> [.pa.'ch'i] */
        { { 0xB9, 0xE7, 0xC0, 0xCC }, 4, " `[.pa.'ch'i]" },
        /* Coda cluster ㄺ before ㄱ vs ㄷ: 붉고 -> [.pul.'kk'o], 붉다 -> [.puk.'tt'a] */
        { { 0xBA, 0xD3, 0xB0, 0xED }, 4, " `[.pul.'kk'o]" },
        { { 0xBA, 0xD3, 0xB4, 0xD9 }, 4, " `[.puk.'tt'a]" },
        /* ㄺ liaison before vowel: 붉어 -> [.pul.gE] */
        { { 0xBA, 0xD3, 0xBE, 0xEE }, 4, " `[.pul.gE]" },
        /* ㄻ verb stem liaison vs consonant reduction: 굶어 -> [.kul.mE], 굶다 -> [.kum.'tt'a] */
        { { 0xB1, 0xBE, 0xBE, 0xEE }, 4, " `[.kul.mE]" },
        { { 0xB1, 0xBE, 0xB4, 0xD9 }, 4, " `[.kum.'tt'a]" },
        /* ㄼ exception 밟다 vs 넓다: 밟다 -> [.pap.'tt'a], 넓다 -> [.nEl.'tt'a] */
        { { 0xB9, 0xE2, 0xB4, 0xD9 }, 4, " `[.pap.'tt'a]" },
        { { 0xB3, 0xD0, 0xB4, 0xD9 }, 4, " `[.nEl.'tt'a]" },
        /* ㅎ coalescence & ㅎ/ㄶ/ㅀ + ㅂ bilabial deletion */
        { { 0xB3, 0xF5, 0xB0, 0xED }, 4, " `[.no.'kh'o]" },           /* 놓고 */
        { { 0xB3, 0xF5, 0xBA, 0xB8, 0xC0, 0xDA }, 6, " `[.no.o.Ja]" },/* 놓보자 */
        { { 0xBE, 0xCA, 0xB9, 0xD9 }, 4, " `[.a.na]" },              /* 않바 */
        { { 0xBE, 0xCE, 0xB9, 0xD9 }, 4, " `[.a.la]" },              /* 앓바 */
        /* Obstruent nasalization: 국물 -> [.ku'ng'.mul], 밥물 -> [.pam.mul] */
        { { 0xB1, 0xB9, 0xB9, 0xB0 }, 4, " `[.ku'ng'.mul]" },
        { { 0xB9, 0xE4, 0xB9, 0xB0 }, 4, " `[.pam.mul]" },
        /* Liquidization + place assimilation: 한라 -> [.hal.la], 안개 -> [.a'ng'.gA] */
        { { 0xC7, 0xD1, 0xB6, 0xF3 }, 4, " `[.hal.la]" },
        { { 0xBE, 0xC8, 0xB0, 0xB3 }, 4, " `[.a'ng'.gA]" },
        /* Sonorant + ㅎ shift: 문화 -> [.mu.nhwa] */
        { { 0xB9, 0xAE, 0xC8, 0xAD }, 4, " `[.mu.nhwa]" },
        /* Vowel allophony & clean 혜/햬 delimiter preservation */
        { { 0xC1, 0xF6, 0xC7, 0xFD }, 4, " `[.ci.hye]" },             /* 지혜 -> clean .hye */
        { { 0xC3, 0xBC, 0xB0, 0xE8 }, 4, " `[.'ch'e.ge]" },           /* 체계 -> ch'e.ge */
        { { 0xC8, 0xF1, 0xB8, 0xC1 }, 4, " `[.hi.ma'ng']" },          /* 희망 -> hi.mang */
        { { 0xB3, 0xAA, 0xC0, 0xC7 }, 4, " `[.na.I]" },               /* 나의 -> na.I */
        /* Palatal s/ss & 싀 preservation */
        { { 0xBD, 0xC3, 0xB8, 0xA7 }, 4, " `[.Si.rUm]" }              /* 시름 -> Si.rUm */
    };

    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        clarus_buf rep = CLARUS_BUF_INIT;
        CHECK_EQ(run_bytes(lg, L, 0, cases[i].cp949, cases[i].len, 0, NULL, &rep, NULL, NULL, NULL, NULL), 1);
        CHECK_STR((const char *)rep.p, cases[i].want);
        clarus_buf_free(&rep);
    }
}

static void check_hanja_and_numbers(const clarus_lang *lg, const clarus_langdata *L)
{
    clarus_buf rep = CLARUS_BUF_INIT;

    /* Hanja 두음법칙 via UTF-16LE: 柳樹(류수->유수) vs 河流(하류), 不動(부동) vs 不可(불가) */
    static const uint32_t hanja_init[] = { 0x67F3u, 0x6A39u }; /* 柳樹 -> 유수 */
    CHECK_EQ(run_u16_words(lg, L, hanja_init, 2, false, &rep, NULL, NULL, NULL, NULL), 1);
    CHECK_STR((const char *)rep.p, " `[.yu.su]");
    clarus_buf_free(&rep);

    static const uint32_t hanja_med[] = { 0x6CB3u, 0x6D41u }; /* 河流 -> 하류 */
    rep = (clarus_buf)CLARUS_BUF_INIT;
    CHECK_EQ(run_u16_words(lg, L, hanja_med, 2, false, &rep, NULL, NULL, NULL, NULL), 1);
    CHECK_STR((const char *)rep.p, " `[.ha.ryu]");
    clarus_buf_free(&rep);

    static const uint32_t hanja_bu[] = { 0x4E0Du, 0x52D5u }; /* 不動 -> 부동 */
    rep = (clarus_buf)CLARUS_BUF_INIT;
    CHECK_EQ(run_u16_words(lg, L, hanja_bu, 2, false, &rep, NULL, NULL, NULL, NULL), 1);
    CHECK_STR((const char *)rep.p, " `[.pu.do'ng']");
    clarus_buf_free(&rep);

    static const uint32_t hanja_bul[] = { 0x4E0Du, 0x53EFu }; /* 不可 -> 불가 */
    rep = (clarus_buf)CLARUS_BUF_INIT;
    CHECK_EQ(run_u16_words(lg, L, hanja_bul, 2, false, &rep, NULL, NULL, NULL, NULL), 1);
    CHECK_STR((const char *)rep.p, " `[.pul.ga]");
    clarus_buf_free(&rep);

    /* Numerals, native counters, 13..19시 mixed rule, dates, colon times, currency, %, ℃ */
    /* 17시 -> [.Si.bil.gop] [.Si] */
    static const uint8_t h17[] = { '1', '7', 0xBD, 0xC3 }; /* 17시 */
    rep = (clarus_buf)CLARUS_BUF_INIT;
    CHECK_EQ(run_bytes(lg, L, 0, h17, sizeof h17, 0, NULL, &rep, NULL, NULL, NULL, NULL), 1);
    CHECK_STR((const char *)rep.p, " `[.Si.bil.gop] `[.Si]");
    clarus_buf_free(&rep);

    /* 2027-06-15 -> [.i.'ch'E.ni.Sip.'ch'il.lyEn] [.yu.wEl] [.Si.bo.il] */
    rep = (clarus_buf)CLARUS_BUF_INIT;
    CHECK_EQ(run_bytes(lg, L, 0, (const uint8_t *)"2027-06-15", 10, 0, NULL, &rep, NULL, NULL, NULL, NULL), 1);
    CHECK_STR((const char *)rep.p, " `[.i.'ch'E.ni.Sip.'ch'il.lyEn] `[.yu.wEl] `[.Si.bo.il]");
    clarus_buf_free(&rep);

    /* 09:05 -> [.a.hop.'SS'i] [.o.bun] */
    rep = (clarus_buf)CLARUS_BUF_INIT;
    CHECK_EQ(run_bytes(lg, L, 0, (const uint8_t *)"09:05", 5, 0, NULL, &rep, NULL, NULL, NULL, NULL), 1);
    CHECK_STR((const char *)rep.p, " `[.a.hop.'SS'i] `[.o.bun]");
    clarus_buf_free(&rep);

    /* $73.45 -> [.ch'il.'SS'ip.'ss'am] [.tal.lE] [.sa.Si.bo] [.sen.'th'U] */
    rep = (clarus_buf)CLARUS_BUF_INIT;
    CHECK_EQ(run_bytes(lg, L, 0, (const uint8_t *)"$73.45", 6, 0, NULL, &rep, NULL, NULL, NULL, NULL), 1);
    CHECK_STR((const char *)rep.p, " `[.'ch'il.'SS'ip.'ss'am] `[.tal.lE] `[.sa.Si.bo] `[.sen.'th'U]");
    clarus_buf_free(&rep);

    /* 38% and 19℃ and 15kg */
    static const uint8_t pct_temp[] = { '3', '8', '%' };
    rep = (clarus_buf)CLARUS_BUF_INIT;
    CHECK_EQ(run_bytes(lg, L, 0, pct_temp, sizeof pct_temp, 0, NULL, &rep, NULL, NULL, NULL, NULL), 1);
    CHECK_STR((const char *)rep.p, " `[.sam.Sip.'ph'al] `[.'ph'E.sen.'th'U]");
    clarus_buf_free(&rep);

    static const uint32_t temp_u16[] = { '1', '9', 0x2103u };
    rep = (clarus_buf)CLARUS_BUF_INIT;
    CHECK_EQ(run_u16_words(lg, L, temp_u16, 3, false, &rep, NULL, NULL, NULL, NULL), 1);
    CHECK_STR((const char *)rep.p, " `[.Sip.'kk'u] `[.to.'SS'i]");
    clarus_buf_free(&rep);

    /* Compatibility Jamo ㄱ (U+3131) -> [.ki.yEk] */
    static const uint32_t jamo_u16[] = { 0x3131u };
    rep = (clarus_buf)CLARUS_BUF_INIT;
    CHECK_EQ(run_u16_words(lg, L, jamo_u16, 1, false, &rep, NULL, NULL, NULL, NULL), 1);
    CHECK_STR((const char *)rep.p, " `[.ki.yEk]");
    clarus_buf_free(&rep);
}

static void check_latin_stress_prosody_dicts_forced(const clarus_lang *lg, const clarus_langdata *L)
{
    clarus_buf rep = CLARUS_BUF_INIT;
    uint8_t st[16];
    size_t nst = 0;

    /* Latin Condition A (spelled): CPU -> MBC (different token) -> [.em] [.pi] [.SS'i] */
    CHECK_EQ(run_bytes(lg, L, 0, (const uint8_t *)"MBC", 3, 0, NULL, &rep, NULL, NULL, NULL, NULL), 1);
    CHECK_STR((const char *)rep.p, " `[.em] `[.pi] `[.'SS'i]");
    clarus_buf_free(&rep);

    /* Latin Condition B (direct, always valid `[...] framing cleanly!): melon? ends in n -> A; tomato ends in o -> B */
    rep = (clarus_buf)CLARUS_BUF_INIT;
    CHECK_EQ(run_bytes(lg, L, 0, (const uint8_t *)"tomato", 6, 0, NULL, &rep, NULL, NULL, NULL, NULL), 1);
    CHECK(rep.len >= 4 && rep.p[1] == '`' && rep.p[2] == '[' && rep.p[rep.len - 1] == ']');
    clarus_buf_free(&rep);

    /* Universal word stress patterns: 1, 2, 3, 5 syllables:
       달 (1), 하늘 (2,1), 무지개 (2,1,1), 대한민국 (2,1,0,1) */
    static const uint8_t s1[] = { 0xB4, 0xDE }; /* 달 */
    CHECK_EQ(run_bytes(lg, L, 0, s1, 2, 0, NULL, NULL, st, &nst, NULL, NULL), 1);
    CHECK_EQ(nst, 1u); CHECK_EQ(st[0], 1);

    static const uint8_t s2[] = { 0xC7, 0xCF, 0xB4, 0xC3 }; /* 하늘 */
    CHECK_EQ(run_bytes(lg, L, 0, s2, 4, 0, NULL, NULL, st, &nst, NULL, NULL), 1);
    CHECK_EQ(nst, 2u); CHECK_EQ(st[0], 2); CHECK_EQ(st[1], 1);

    static const uint8_t s3[] = { 0xB9, 0xAB, 0xC1, 0xF6, 0xB0, 0xB3 }; /* 무지개 */
    CHECK_EQ(run_bytes(lg, L, 0, s3, 6, 0, NULL, NULL, st, &nst, NULL, NULL), 1);
    CHECK_EQ(nst, 3u); CHECK_EQ(st[0], 2); CHECK_EQ(st[1], 1); CHECK_EQ(st[2], 1);

    static const uint8_t s4[] = { 0xB4, 0xEB, 0xC7, 0xD1, 0xB9, 0xCE, 0xB1, 0xB9 }; /* 대한민국 */
    CHECK_EQ(run_bytes(lg, L, 0, s4, 8, 0, NULL, NULL, st, &nst, NULL, NULL), 1);
    CHECK_EQ(nst, 4u); CHECK_EQ(st[0], 2); CHECK_EQ(st[1], 1); CHECK_EQ(st[2], 0); CHECK_EQ(st[3], 1);

    /* A single space joins the words. A wider separator retains
       object and location boundaries and their predicted pauses. */
    static const uint8_t joined[] = { 0xB9, 0xD9, 0xB4, 0xD9, 0xBF, 0xA1, 0x20, 0xB0, 0xA1, 0xB4, 0xD9 }; /* 바다에 가다 */
    int wt = -1, p30 = 0;
    CHECK_EQ(run_bytes(lg, L, 0, joined, sizeof joined, 0, NULL, NULL, st, &nst, &wt, &p30), 1);
    CHECK_EQ(wt, 1);
    CHECK_EQ(nst, 5u);
    CHECK_EQ(st[0], 2);
    CHECK_EQ(st[2], 0);
    CHECK_EQ(st[4], 1);
    CHECK_EQ(p30, 0);

    /* Object -를 sets w_type=4; -에 triggers 30ms CLARUS_BK_PREDICTED before next word */
    static const uint8_t obj[] = { 0xB1, 0xB8, 0xB8, 0xA7, 0xC0, 0xBB, 0x20, 0x20, 0xBA, 0xB8, 0xB4, 0xD9 }; /* 구름을  보다 */
    wt = -1; p30 = 0;
    CHECK_EQ(run_bytes(lg, L, 0, obj, sizeof obj, 0, NULL, NULL, NULL, NULL, &wt, &p30), 1);
    CHECK_EQ(wt, 4);
    CHECK_EQ(p30, 0);

    static const uint8_t loc[] = { 0xB9, 0xD9, 0xB4, 0xD9, 0xBF, 0xA1, 0x20, 0x20, 0xB0, 0xA1, 0xB4, 0xD9 }; /* 바다에  가다 */
    wt = -1; p30 = 0;
    CHECK_EQ(run_bytes(lg, L, 0, loc, sizeof loc, 0, NULL, NULL, NULL, NULL, &wt, &p30), 1);
    CHECK_EQ(wt, 0);
    CHECK_EQ(p30, 1);

    /* User dictionaries: ext overrides main and text; main overrides rules */
    mock_dict md = { "KTX", "`[.'th'Uk.'kk'Up]", "SRT", "`[.su.sE]" };
    rep = (clarus_buf)CLARUS_BUF_INIT;
    CHECK_EQ(run_bytes(lg, L, 0, (const uint8_t *)"KTX SRT", 7, 0, &md, &rep, NULL, NULL, NULL, NULL), 1);
    CHECK_STR((const char *)rep.p, " `[.'th'Uk.'kk'Up] `[.su.sE]");
    clarus_buf_free(&rep);

    /* Forced stretch break on > 123 1-syllable words */
    uint8_t long_in[512];
    size_t lpos = 0;
    for (int i = 0; i < 140; i++) {
        if (i > 0)
            long_in[lpos++] = ' ';
        long_in[lpos++] = 0xB4;
        long_in[lpos++] = 0xDE; /* 달 */
    }
    CHECK(run_bytes(lg, L, 0, long_in, lpos, 0, NULL, NULL, NULL, NULL, NULL, NULL) >= 2);
}

static void check_phrase_cues(void)
{
    static const struct { uint32_t word[3]; unsigned len, pause, comma; } cases[] = {
        { { 0xb113, 0xc740 }, 2, 0, 0 },         /* 넓은 */
        { { 0xcc45, 0xc740 }, 2, 1, 0 },         /* 책은 */
        { { 0xc5f4, 0xc2ec, 0xd788 }, 3, 1, 0 }, /* 열심히 */
        { { 0xadf8, 0xb140 }, 2, 0, 1 },         /* 그녀 */
        { { 0x1adf8, 0xb140 }, 2, 0, 0 },        /* high bits differ */
        { { 0xba39, 0xc744 }, 2, 0, 0 },         /* 먹을 */
        { { 0xcc45, 0xc744 }, 2, 0, 1 },         /* 책을 */
        { { 0xb098, 0xc5d0, 0xac8c }, 3, 1, 0 }, /* 나에게 */
        { { 0xcc98, 0xc74c, 0xc5d0 }, 3, 1, 0 }  /* 처음에 */
    };
    for (size_t i = 0; i < CLARUS_COUNT(cases); i++) {
        ko_word_buf w = { 0 };
        ko_phrase_classify_word(cases[i].word, cases[i].len, &w);
        CHECK_EQ(w.adv_pause, cases[i].pause);
        CHECK_EQ(w.obj_comma, cases[i].comma);
    }
}

static void check_counting(void)
{
    ko_syl buf[24];
    ko_syl_vec v = { .v = buf, .cap = CLARUS_COUNT(buf) };
    CHECK_EQ(ko_num_sino_word(10000, &v), 0);
    CHECK(v.n == 1 && buf[0].raw_cp == u'만');

    /* A later group keeps 일 before 만. Six starts a new word here. */
    v.n = 0;
    CHECK_EQ(ko_num_sino_word(100010006, &v), 0);
    CHECK(v.n == 5 && buf[0].raw_cp == u'일' && buf[1].raw_cp == u'억' &&
          buf[2].raw_cp == u'일' && buf[3].raw_cp == u'만' && buf[4].raw_cp == u'육');
    CHECK(v.n == 5 && (buf[2].flags & KO_SYL_WORD_SPLIT) && (buf[4].flags & KO_SYL_WORD_SPLIT));
    v.n = 0;
    CHECK_EQ(ko_num_sino_word(16, &v), 0);
    CHECK(v.n == 2 && buf[0].raw_cp == u'십' && buf[1].raw_cp == u'뉵');

    /* A grouped trillion is still thirteen digits. Leave 원 for the counter. */
    const uint32_t won[] = U"1,000,000,000,000원";
    bool split;
    v.n = 0;
    CHECK_EQ(ko_try_number_span(NULL, won, CLARUS_COUNT(won) - 1, &v, &split),
             CLARUS_COUNT(won) - 2);
    CHECK(split && v.n == 2 && buf[0].raw_cp == u'일' && buf[1].raw_cp == u'조');

    /* At the upper limit use the scale. One more falls back to individual
       digits, preserving the decimal point and both fractional digits. */
    const uint32_t limit[] = U"1,000,000,000,000,000";
    v.n = 0;
    CHECK_EQ(ko_try_number_span(NULL, limit, CLARUS_COUNT(limit) - 1, &v, &split),
             CLARUS_COUNT(limit) - 1);
    CHECK(v.n == 2 && buf[0].raw_cp == u'천' && buf[1].raw_cp == u'조');
    const uint32_t large[] = U"1,000,000,000,000,001.23";
    v.n = 0;
    CHECK_EQ(ko_try_number_span(NULL, large, CLARUS_COUNT(large) - 1, &v, &split),
             CLARUS_COUNT(large) - 1);
    CHECK_EQ(v.n, 19);
    for (size_t i = 0; i < 16 && i < v.n; i++) {
        CHECK_EQ(buf[i].raw_cp, i == 0 || i == 15 ? u'일' : u'공');
        CHECK_EQ(!!(buf[i].flags & KO_SYL_WORD_SPLIT), i != 0);
    }
    CHECK(v.n == 19 && buf[16].raw_cp == u'점' && buf[17].raw_cp == u'이' &&
          buf[18].raw_cp == u'삼' && (buf[17].flags & KO_SYL_WORD_SPLIT));

    v.n = 0;
    CHECK_EQ(ko_num_native_attr(20, &v), 0);
    CHECK(v.n == 2 && buf[1].raw_cp == u'무');
    v.n = 0;
    CHECK_EQ(ko_num_native_noun(20, &v), 0);
    CHECK(v.n == 2 && buf[1].raw_cp == u'물');

    /* A counter permits a particle and then punctuation. The splitter
       takes just the unit and its particle, with no trailing text. */
    const uint32_t item[] = { u'개', u'입', u'니', u'다', '!' };
    CHECK(ko_is_native_counter(item, 1));
    CHECK(ko_is_native_counter(item, 5));
    CHECK(!ko_is_native_counter(item, 3));
    CHECK_EQ(ko_split_unit_particle(item, 1), 0);
    CHECK_EQ(ko_split_unit_particle(item, 4), 1);
    CHECK_EQ(ko_split_unit_particle(item, 5), 0);
    const uint32_t length[] = { u'미', u'터', u'로' };
    CHECK_EQ(ko_split_unit_particle(length, 3), 2);
}

int main(void)
{
    const clarus_lang *lg = clarus_lang_find(0x000A0000u);
    clarus_langdata L;

    CHECK(lg != NULL);
    if (lg == NULL)
        return clarus_test_end();
    CHECK_EQ(clarus_langdata_open(&L, lg->pack, *lg->pack_size, NULL, NULL), CLARUS_E_OK);

    check_cp949_and_utf16(lg, &L);
    check_phonology_classes(lg, &L);
    check_hanja_and_numbers(lg, &L);
    check_counting();
    check_phrase_cues();
    check_latin_stress_prosody_dicts_forced(lg, &L);

    return clarus_test_end();
}
