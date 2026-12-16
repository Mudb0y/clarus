/*
 * lang/zh/src/norm.c -- Mandarin text normalization: numbers, dates, times, currencies,
 * math/CLDR symbols, Latin/typed-Pinyin handling, punctuation pauses, and phrase boundaries
 * (iso-7098, duanmu-2007).
 */
#include <stdio.h>
#include <string.h>

#include "base/scratch.h"
#include "zh_int.h"

/* Helper to emit a small Hanzi array via zh_emit_han_run (assigning unit byte end to all). The
   characters are made up on the scratch stack (base/scratch.h): 32 of them make a large frame. */
static int emit_synth_han(const zh_state *st, const uint32_t *cps, size_t n,
                          uint32_t byte_end, zh_word_list *wl, bool *pend_p40)
{
    if (n == 0)
        return 0;
    if (n > 32)
        n = 32;
    size_t mark = clarus_scratch_mark();
    zh_cp *tmp = CLARUS_SCRATCH_NEW(zh_cp, 32);
    int rc;
    if (tmp != NULL) {
        for (size_t i = 0; i < n; i++) {
            memset(&tmp[i], 0, sizeof tmp[i]);
            tmp[i].cp = cps[i];
            tmp[i].byte_off = byte_end;
            tmp[i].byte_end = byte_end;
        }
        rc = zh_emit_han_run(st, tmp, (uint32_t)n, NULL, 0, wl, pend_p40, NULL);
    } else {
        rc = CLARUS_E_NOMEM;
    }
    clarus_scratch_release(mark);
    return rc;
}

static const char *const DIG_PY[10] = {
    "ling2", "yi1", "er4", "san1", "si4", "wu3", "liu4", "qi1", "ba1", "jiu3"
};

static bool add_py_syl(zh_word_list *wl, zh_word *w, const char *py_tone, uint8_t stress)
{
    size_t n = strlen(py_tone);
    int tone = py_tone[n - 1] - '0';
    zh_syl sy;
    if (!zh_pinyin_to_syl(py_tone, n - 1, tone, false, &sy))
        return false;
    sy.stress = stress;
    sy.lock_tone = 1u;
    return zh_word_add_syl(wl, w, &sy) != NULL;
}

static zh_word *emit_py_word(zh_word_list *wl, uint32_t chars_end, bool *pend_p40,
                             const char *p1, const char *p2, const char *p3)
{
    zh_word *w = zh_wl_push(wl);
    if (w == NULL)
        return NULL;
    w->accent = 2u;
    w->level = 2;
    w->chars = chars_end;
    if (*pend_p40) { w->pause_before_40 = true; *pend_p40 = false; }
    if (p1) add_py_syl(wl, w, p1, 1u);
    if (p2) add_py_syl(wl, w, p2, 1u);
    if (p3) add_py_syl(wl, w, p3, 1u);
    /* Set stress: 1 -> 1; 2 -> 3-1 (except X-Y-Z); 3 -> 2-0-1 */
    if (w->nsyl == 2) {
        w->syl[0].stress = 3u;
        w->syl[1].stress = 1u;
    } else if (w->nsyl == 3) {
        w->syl[0].stress = 2u;
        w->syl[1].stress = 0u;
        w->syl[2].stress = 1u;
    }
    for (uint16_t y = 0; y + 1 < w->nsyl; y++)
        zh_apply_coda_assim(&w->syl[y], &w->syl[y + 1]);
    return w;
}

static int emit_digit_by_digit(zh_word_list *wl, const char *d, size_t n,
                               uint32_t chars_end, bool *pend_p40, zh_word *append_to)
{
    zh_word *w = append_to ? append_to : zh_wl_push(wl);
    if (w == NULL)
        return CLARUS_E_NOMEM;
    if (append_to == NULL) {
        w->accent = 2u;
        w->level = 2;
        w->chars = chars_end;
        if (*pend_p40) { w->pause_before_40 = true; *pend_p40 = false; }
    }
    for (size_t i = 0; i < n; i++) {
        int dig = d[i] - '0';
        if (dig < 0 || dig > 9) dig = 0;
        if (!add_py_syl(wl, w, DIG_PY[dig], 2u))
            return CLARUS_E_NOMEM;
    }
    if (w->nsyl == 1)
        w->syl[0].stress = 1u;
    else if (w->nsyl >= 2)
        w->syl[w->nsyl - 1u].stress = (n >= 13) ? 0u : 1u;
    return 0;
}

/* Emit a 4-digit Chinese numeral chunk (0..9999). `higher` is true if any higher group existed. */
static int emit_chunk4(zh_word_list *wl, uint32_t val, bool higher, const char *unit_py,
                       uint32_t chars_end, bool *pend_p40)
{
    uint32_t th = (val / 1000u) % 10u;
    uint32_t hu = (val / 100u) % 10u;
    uint32_t te = (val / 10u) % 10u;
    uint32_t on = val % 10u;
    bool need_zero = false;

    if (val == 0)
        return 0;

    if (th > 0) {
        if (!emit_py_word(wl, chars_end, pend_p40, DIG_PY[th], "qian1", NULL))
            return CLARUS_E_NOMEM;
        if (hu == 0 && (te > 0 || on > 0))
            need_zero = true;
    } else if (higher && hu > 0) {
        need_zero = true;
    }

    if (hu > 0) {
        if (need_zero) {
            if (!emit_py_word(wl, chars_end, pend_p40, DIG_PY[0], NULL, NULL))
                return CLARUS_E_NOMEM;
            need_zero = false;
        }
        if (!emit_py_word(wl, chars_end, pend_p40, DIG_PY[hu], "bai3", NULL))
            return CLARUS_E_NOMEM;
        if (te == 0 && on > 0)
            need_zero = true;
    }

    if (te > 0) {
        if (need_zero) {
            if (!emit_py_word(wl, chars_end, pend_p40, DIG_PY[0], NULL, NULL))
                return CLARUS_E_NOMEM;
            need_zero = false;
        }
        bool suppress_one = (!higher && th == 0 && hu == 0 && te == 1);
        if (suppress_one) {
            if (on > 0) {
                zh_word *w = emit_py_word(wl, chars_end, pend_p40, "shi2", DIG_PY[on], NULL);
                if (!w) return CLARUS_E_NOMEM;
            } else {
                if (!emit_py_word(wl, chars_end, pend_p40, "shi2", NULL, NULL))
                    return CLARUS_E_NOMEM;
            }
        } else {
            if (on > 0) {
                zh_word *w = emit_py_word(wl, chars_end, pend_p40, DIG_PY[te], "shi0", DIG_PY[on]);
                if (!w) return CLARUS_E_NOMEM;
            } else {
                zh_word *w = emit_py_word(wl, chars_end, pend_p40, DIG_PY[te], "shi2", NULL);
                if (!w) return CLARUS_E_NOMEM;
            }
        }
    } else if (on > 0) {
        if (need_zero) {
            zh_word *w = emit_py_word(wl, chars_end, pend_p40, DIG_PY[0], DIG_PY[on], NULL);
            if (!w) return CLARUS_E_NOMEM;
        } else {
            if (!emit_py_word(wl, chars_end, pend_p40, DIG_PY[on], NULL, NULL))
                return CLARUS_E_NOMEM;
        }
    }

    if (unit_py != NULL) {
        /* Attach 万/亿 onto last word if it ended cleanly (e.g. 2万 -> 43@r.41wAn) unless 亿 after 1-syl */
        if (wl->n > 0 && strcmp(unit_py, "wan4") == 0 && wl->w[wl->n - 1u].nsyl == 1) {
            zh_word *prev = &wl->w[wl->n - 1u];
            if (!add_py_syl(wl, prev, unit_py, 1u))
                return CLARUS_E_NOMEM;
            prev->syl[0].stress = 3u;
        } else {
            if (!emit_py_word(wl, chars_end, pend_p40, unit_py, NULL, NULL))
                return CLARUS_E_NOMEM;
        }
    }
    return 0;
}

static int emit_cardinal(zh_word_list *wl, const char *d, size_t n, uint32_t chars_end, bool *pend_p40)
{
    if (n == 0)
        return 0;
    if (n >= 13 || (n > 1 && d[0] == '0'))
        return emit_digit_by_digit(wl, d, n, chars_end, pend_p40, NULL);
    uint64_t val = 0;
    for (size_t i = 0; i < n; i++)
        val = val * 10u + (uint64_t)(d[i] - '0');
    if (val == 0)
        return emit_py_word(wl, chars_end, pend_p40, DIG_PY[0], NULL, NULL) ? 0 : CLARUS_E_NOMEM;

    uint32_t yi = (uint32_t)clarus_udiv64(val, 100000000ULL);
    uint32_t wan = (uint32_t)clarus_umod64(clarus_udiv64(val, 10000ULL), 10000ULL);
    uint32_t lo = (uint32_t)clarus_umod64(val, 10000ULL);
    int rc = 0;
    if (yi > 0)
        rc = emit_chunk4(wl, yi, false, "yi4", chars_end, pend_p40);
    if (rc == 0 && wan > 0)
        rc = emit_chunk4(wl, wan, yi > 0, "wan4", chars_end, pend_p40);
    if (rc == 0 && lo > 0)
        rc = emit_chunk4(wl, lo, (yi > 0 || wan > 0), NULL, chars_end, pend_p40);
    return rc;
}

/* Stress numbers uniformly inside decimal words (dot + frac) */
static int emit_decimal(zh_word_list *wl, const char *int_d, size_t int_n,
                        const char *frac_d, size_t frac_n,
                        uint32_t chars_end, bool *pend_p40, zh_word *merge_into)
{
    uint32_t start_w = wl->n;
    int rc;
    if (merge_into != NULL)
        start_w = wl->n - 1u;
    rc = emit_cardinal(wl, int_d, int_n, chars_end, pend_p40);
    if (rc != 0)
        return rc;
    /* Merge all decimal words together cleanly into the first emitted word + `.30dyar` + frac digits */
    zh_word *w = &wl->w[start_w];
    for (uint32_t k = start_w + 1u; k < wl->n; k++) {
        for (uint16_t s = 0; s < wl->w[k].nsyl; s++)
            if (!zh_word_add_syl(wl, w, &wl->w[k].syl[s]))
                return CLARUS_E_NOMEM;
    }
    wl->n = start_w + 1u;
    /* Add point 点儿 `dyar` (tone 3, stress 0) */
    {
        zh_syl sy;
        zh_pinyin_to_syl("dian", 4, 3, false, &sy);
        zh_syl_apply_erhua(&sy);
        sy.stress = 0u;
        if (!zh_word_add_syl(wl, w, &sy))
            return CLARUS_E_NOMEM;
    }
    if (emit_digit_by_digit(wl, frac_d, frac_n, chars_end, pend_p40, w) != 0)
        return CLARUS_E_NOMEM;
    /* Adjust decimal internal stresses cleanly: digits before dot -> 2, dot -> 0, last -> 1 */
    for (uint16_t s = 0; s < w->nsyl; s++) {
        if (w->syl[s].ph[w->syl[s].nph - 1u] == 'r' && w->syl[s].stress == 0u)
            continue;
        w->syl[s].stress = (s + 1u == w->nsyl) ? 1u : 2u;
    }
    return 0;
}

/* The digits from pos, as many as buf holds (cap - 1 and a terminating zero): a longer run stops
   where buf does, *end_pos there too, and the caller reads the rest as the next number. (The count
   once went on to the end of the run while buf stopped, and the readers read past buf.) */
static size_t read_digits(const zh_dec_stream *ds, uint32_t pos, char *buf, size_t cap, uint32_t *end_pos)
{
    size_t n = 0;
    uint32_t i = pos;
    while (i < ds->n && ds->v[i].cp != 0 && zh_is_ascii_digit(ds->v[i].cp) && n + 1 < cap) {
        buf[n] = (char)ds->v[i].cp;
        n++;
        i++;
    }
    buf[n] = '\0';
    *end_pos = i;
    return n;
}

static bool valid_month_day(const char *ms, size_t mn, const char *ds_str, size_t dn)
{
    if (mn == 0 || mn > 2 || dn == 0 || dn > 2) return false;
    int m = 0, d = 0;
    for (size_t i = 0; i < mn; i++) m = m * 10 + (ms[i] - '0');
    for (size_t i = 0; i < dn; i++) d = d * 10 + (ds_str[i] - '0');
    return m >= 1 && m <= 12 && d >= 1 && d <= 31;
}

/* Latin letter pronunciations matching Mandarin letter inventory */
static const char *const LETTER_PY[26][3] = {
    {"e1", NULL, NULL}, {"bi4", NULL, NULL}, {"xi1", NULL, NULL}, {"di4", NULL, NULL},
    {"yi1", NULL, NULL}, {"ef4", NULL, NULL}, {"ji4", NULL, NULL}, {"eC4", NULL, NULL},
    {"B4", NULL, NULL}, {"je4", NULL, NULL}, {"ke4", NULL, NULL}, {"el4", NULL, NULL},
    {"em4", NULL, NULL}, {"en4", NULL, NULL}, {"O4", NULL, NULL}, {"pi1", NULL, NULL},
    {"kyO4", NULL, NULL}, {"ar4", NULL, NULL}, {"es4", NULL, NULL}, {"ti1", NULL, NULL},
    {"yO4", NULL, NULL}, {"vi4", NULL, NULL}, {"da1", "b@0", "lyO4"}, {"eks4", NULL, NULL},
    {"wB4", NULL, NULL}, {"Dyi4", NULL, NULL}
};

static int emit_letter(zh_word_list *wl, uint32_t cp, uint32_t chars_end, bool *pend_p40)
{
    bool upper = (cp >= 'A' && cp <= 'Z');
    int idx = upper ? (int)(cp - 'A') : (int)(cp - 'a');
    if (idx < 0 || idx >= 26)
        return 0;
    zh_word *w = zh_wl_push(wl);
    if (w == NULL)
        return CLARUS_E_NOMEM;
    w->accent = 2u;
    w->level = 2;
    w->chars = chars_end;
    if (*pend_p40) { w->pause_before_40 = true; *pend_p40 = false; }

    /* Uppercase I uses yi1; lowercase i uses B4 (`41B`) */
    if (upper && idx == 8) {
        zh_syl sy;
        zh_pinyin_to_syl("yi", 2, 1, false, &sy);
        return zh_word_add_syl(wl, w, &sy) ? 0 : CLARUS_E_NOMEM;
    }

    for (int k = 0; k < 3 && LETTER_PY[idx][k] != NULL; k++) {
        const char *spec = LETTER_PY[idx][k];
        size_t slen = strlen(spec);
        zh_syl sy;
        memset(&sy, 0, sizeof sy);
        for (size_t j = 0; j + 1 < slen && j < sizeof sy.ph; j++)
            sy.ph[sy.nph++] = spec[j];
        sy.tone = (uint8_t)(spec[slen - 1] - '0');
        sy.lex_tone = sy.tone;
        sy.stress = sy.tone == 0 ? 0u : (k == 0 && LETTER_PY[idx][1] != NULL ? 2u : 1u);
        if (!zh_word_add_syl(wl, w, &sy))
            return CLARUS_E_NOMEM;
    }
    return 0;
}

static bool is_english_vowel(char c)
{
    return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' || c == 'y' ||
           c == 'A' || c == 'E' || c == 'I' || c == 'O' || c == 'U' || c == 'Y';
}

/* Fallback mapping from vowel-bearing Latin tokens to Mandarin phonemes */
static int emit_latin_approx(zh_word_list *wl, const char *s, size_t n, uint32_t chars_end, bool *pend_p40)
{
    zh_word *w = zh_wl_push(wl);
    if (w == NULL)
        return CLARUS_E_NOMEM;
    w->accent = 2u;
    w->level = 2;
    w->chars = chars_end;
    if (*pend_p40) { w->pause_before_40 = true; *pend_p40 = false; }

    size_t i = 0;
    bool first_syl = true;
    while (i < n) {
        zh_syl sy;
        memset(&sy, 0, sizeof sy);
        /* Onset consonants */
        while (i < n && !is_english_vowel(s[i]) && sy.nph < 4) {
            char c = (s[i] >= 'A' && s[i] <= 'Z') ? (char)(s[i] - 'A' + 'a') : s[i];
            if (c == 'c') {
                if (i + 1 < n && (s[i + 1] == 'h' || s[i + 1] == 'H')) { c = 'C'; i++; }
                else if (i + 1 < n && (s[i + 1] == 'e' || s[i + 1] == 'i' || s[i + 1] == 'y')) c = 's';
                else c = 'k';
            } else if (c == 's' && i + 1 < n && (s[i + 1] == 'h' || s[i + 1] == 'H')) {
                c = 'S'; i++;
            } else if (c == 'z') {
                c = 'D';
            } else if (c == 'q') {
                c = 'k';
            }
            if (sy.nph == 0 || sy.ph[sy.nph - 1] != c)
                sy.ph[sy.nph++] = c;
            i++;
        }
        /* Vowel nucleus */
        if (i < n && is_english_vowel(s[i])) {
            char v = (s[i] >= 'A' && s[i] <= 'Z') ? (char)(s[i] - 'A' + 'a') : s[i];
            char nv = '@';
            if (v == 'a') nv = 'a';
            else if (v == 'e') nv = '@';
            else if (v == 'i') nv = (i + 1 < n && !is_english_vowel(s[i + 1])) ? 'I' : 'i';
            else if (v == 'o') nv = (i + 1 < n && (s[i + 1] == 'o' || s[i + 1] == 'u')) ? 'u' : 'o';
            else if (v == 'u') nv = 'u';
            else if (v == 'y') nv = 'i';
            sy.ph[sy.nph++] = nv;
            i++;
            while (i < n && is_english_vowel(s[i]))
                i++;
        } else if (sy.nph > 0) {
            /* Trailing consonant cluster with no vowel: append to previous syllable if possible */
            if (w->nsyl > 0 && w->syl[w->nsyl - 1u].nph + sy.nph <= 7) {
                zh_syl *prev = &w->syl[w->nsyl - 1u];
                for (uint8_t k = 0; k < sy.nph; k++)
                    prev->ph[prev->nph++] = sy.ph[k];
                continue;
            }
            sy.ph[sy.nph++] = '@';
        }
        sy.tone = first_syl ? 1u : 0u;
        sy.lex_tone = sy.tone;
        sy.stress = first_syl ? 1u : 0u;
        first_syl = false;
        if (!zh_word_add_syl(wl, w, &sy))
            return CLARUS_E_NOMEM;
    }
    if (w->nsyl == 0) {
        wl->n--;
        return emit_letter(wl, (uint32_t)(unsigned char)s[0], chars_end, pend_p40);
    }
    return 0;
}

static int emit_latin_run(const zh_state *st, const zh_dec_stream *ds, uint32_t pos, uint32_t *next_pos,
                          bool pinyin_mode, bool after_han, bool before_han,
                          const uint8_t *raw_text, uint32_t raw_len,
                          zh_word_list *wl, bool *pend_p40)
{
    char buf[128];
    size_t n = 0;
    uint32_t i = pos;
    bool all_upper = true;
    bool has_vowel = false;
    while (i < ds->n && ds->v[i].cp != 0 && zh_is_ascii_alpha(ds->v[i].cp)) {
        uint32_t c = ds->v[i].cp;
        if (c >= 'a' && c <= 'z')
            all_upper = false;
        if (is_english_vowel((char)c))
            has_vowel = true;
        if (n + 1 < sizeof buf)
            buf[n++] = (char)c;
        i++;
    }
    buf[n] = '\0';
    uint32_t chars_end = ds->v[i - 1u].byte_end;
    *next_pos = i;

    /* 1. Check `main` user dictionary */
    if (st->env.dict != NULL && raw_text != NULL) {
        clarus_buf tr = CLARUS_BUF_INIT;
        uint32_t boff = ds->v[pos].byte_off;
        uint32_t bend = ds->v[i - 1u].byte_end;
        if (boff < bend && bend <= raw_len &&
            st->env.dict(st->env.ctx, CLARUS_DICT_MAIN, raw_text + boff, bend - boff, &tr) == 1) {
            /* Split `tr` by spaces into Pinyin words (`ping2 guo3` -> `[pIG] [gwo]`) */
            size_t ti = 0;
            bool ok_any = false;
            while (ti < tr.len) {
                while (ti < tr.len && tr.p[ti] == ' ') ti++;
                if (ti >= tr.len) break;
                size_t ts = ti;
                while (ti < tr.len && tr.p[ti] != ' ') ti++;
                zh_word *w = zh_wl_push(wl);
                if (w == NULL) { clarus_buf_free(&tr); return CLARUS_E_NOMEM; }
                if (zh_parse_pinyin_list((const char *)tr.p + ts, ti - ts, true, w, wl->arena)) {
                    w->accent = 2u; w->level = 2; w->chars = chars_end;
                    if (*pend_p40) { w->pause_before_40 = true; *pend_p40 = false; }
                    ok_any = true;
                } else {
                    wl->n--;
                }
            }
            clarus_buf_free(&tr);
            if (ok_any)
                return 0;
        }
        clarus_buf_free(&tr);
    }

    /* 2. Typed Pinyin mode (`0x60200` / `0x60101`) */
    if (pinyin_mode && !(all_upper && n >= 2)) {
        int tone = 1;
        bool had_tone = false;
        if (i < ds->n && ds->v[i].cp >= '0' && ds->v[i].cp <= '4') {
            tone = (int)(ds->v[i].cp - '0');
            had_tone = true;
        }
        zh_syl sy;
        bool matched = zh_pinyin_to_syl(buf, n, tone, true, &sy);
        if (!matched && n >= 3 && (buf[n - 1] == 'r' || buf[n - 1] == 'R') &&
            zh_pinyin_to_syl(buf, n - 1, tone, true, &sy)) {
            if (sy.nph < sizeof sy.ph)
                sy.ph[sy.nph++] = 'r';
            matched = true;
        }
        if (matched && (had_tone || n >= 2)) {
            if (had_tone) {
                chars_end = ds->v[i].byte_end;
                *next_pos = i + 1u;
            }
            zh_word *w = zh_wl_push(wl);
            if (w == NULL) return CLARUS_E_NOMEM;
            w->accent = 2u; w->level = 2; w->chars = chars_end;
            if (*pend_p40) { w->pause_before_40 = true; *pend_p40 = false; }
            return zh_word_add_syl(wl, w, &sy) ? 0 : CLARUS_E_NOMEM;
        }
    }

    if (after_han && !(n == 2 && (buf[0] == 'o' || buf[0] == 'O') && (buf[1] == 'k' || buf[1] == 'K')))
        *pend_p40 = true;

    /* Special high-frequency loanword OK / ok -> [13O.41kB] */
    if (n == 2 && (buf[0] == 'o' || buf[0] == 'O') && (buf[1] == 'k' || buf[1] == 'K')) {
        zh_word *w = zh_wl_push(wl);
        if (w == NULL) return CLARUS_E_NOMEM;
        w->accent = 2u; w->level = 2; w->chars = chars_end;
        if (*pend_p40) { w->pause_before_40 = true; *pend_p40 = false; }
        zh_syl s0 = { .ph = {'O'}, .nph = 1, .tone = 1, .lex_tone = 1, .stress = 3 };
        zh_syl s1 = { .ph = {'k', 'B'}, .nph = 2, .tone = 4, .lex_tone = 4, .stress = 1 };
        if (!zh_word_add_syl(wl, w, &s0) || !zh_word_add_syl(wl, w, &s1))
            return CLARUS_E_NOMEM;
        return 0;
    }

    /* 3. Single letter, ALL-CAPS, or consonant-only -> letter spelling */
    if (n == 1 || all_upper || !has_vowel) {
        for (size_t k = 0; k < n; k++) {
            uint32_t ch_end = ds->v[pos + (uint32_t)k].byte_end;
            if (emit_letter(wl, (uint32_t)(unsigned char)buf[k], ch_end, pend_p40) != 0)
                return CLARUS_E_NOMEM;
        }
        if (before_han)
            *pend_p40 = true;
        return 0;
    }

    /* 4. Mixed/lowercase with vowels -> Mandarin approximate pronunciation */
    {
        int rc = emit_latin_approx(wl, buf, n, chars_end, pend_p40);
        if (rc == 0 && before_han)
            *pend_p40 = true;
        return rc;
    }
}

static bool is_punct_cp(uint32_t cp)
{
    switch (cp) {
    case 0x3001u: case 0xFF0Cu: case ',':
    case 0x2026u: case 0x2014u:
    case 0xFF1Bu: case ';':
    case 0xFF1Au: case ':':
    case 0x3002u: case '.':
    case 0xFF1Fu: case '?':
    case 0xFF01u: case '!':
        return true;
    default:
        return false;
    }
}

static bool is_silent_closing_punct(uint32_t cp)
{
    return cp == 0x300Bu || cp == 0x201Du || cp == 0x2019u ||
           cp == 0x300Du || cp == 0x300Fu || cp == 0x3011u || cp == 0xFF09u ||
           cp == ')' || cp == ']' || cp == '}' || cp == '"' || cp == '\'';
}

static int apply_punct(const zh_state *st, const zh_dec_stream *ds, uint32_t pos, uint32_t *next_pos,
                       zh_word_list *wl, bool *pend_p40, bool *stop_stretch)
{
    uint32_t cp = ds->v[pos].cp;
    uint32_t j = pos + 1u;
    zh_word *w = wl->n > 0 ? &wl->w[wl->n - 1u] : NULL;

    (void)st;
    *stop_stretch = false;
    *pend_p40 = false; /* closing quotes/brackets never carry `p40 across punctuation */

    /* Three ASCII dots `...` or repeated `。。。` -> ellipsis phrase break */
    if ((cp == '.' && j + 1u < ds->n && ds->v[j].cp == '.' && ds->v[j + 1u].cp == '.') ||
        (cp == 0x3002u && j + 1u < ds->n && ds->v[j].cp == 0x3002u && ds->v[j + 1u].cp == 0x3002u)) {
        uint32_t rep_cp = cp;
        j += 2u;
        while (j < ds->n && ds->v[j].cp == rep_cp) j++;
        *next_pos = j;
        if (w) {
            strcpy(w->after, "..."); strcpy(w->brk_text, ".");
            w->brk_pause_kind = CLARUS_PAUSE_BOUNDARY; w->brk_ms = 300; w->brk_in_phrase = 1;
            w->p_type = 1; w->p_break = 1; w->ends_phrase = true;
        }
        return 0;
    }

    if (cp == 0x2026u) {
        while (j < ds->n && ds->v[j].cp == 0x2026u) j++;
        *next_pos = j;
        if (w) {
            strcpy(w->after, "......"); strcpy(w->brk_text, ".");
            w->brk_pause_kind = CLARUS_PAUSE_BOUNDARY; w->brk_ms = 300; w->brk_in_phrase = 1;
            w->p_type = 1; w->p_break = 1; w->ends_phrase = true;
        }
        return 0;
    }

    if (cp == 0x2014u) {
        while (j < ds->n && ds->v[j].cp == 0x2014u) j++;
        *next_pos = j;
        if (w) {
            strcpy(w->brk_text, "--");
            w->brk_pause_kind = CLARUS_PAUSE_BOUNDARY; w->brk_ms = 300; w->brk_in_phrase = 1;
            w->p_type = 1; w->p_break = 1; w->ends_phrase = true;
        }
        *pend_p40 = true;
        return 0;
    }

    if (cp == 0x3001u) {
        *next_pos = j;
        if (w) {
            strcpy(w->after, "`#"); strcpy(w->brk_text, "`#");
            w->brk_pause_kind = CLARUS_PAUSE_BOUNDARY; w->brk_ms = 100; w->brk_in_phrase = 1;
            w->p_type = 8; w->p_break = 1; w->ends_phrase = true;
        }
        return 0;
    }

    if (cp == 0xFF0Cu || cp == ',') {
        *next_pos = j;
        if (w) {
            strcpy(w->after, ","); strcpy(w->brk_text, ",");
            w->brk_pause_kind = CLARUS_PAUSE_BOUNDARY; w->brk_ms = 300; w->brk_in_phrase = 1;
            w->p_type = 1; w->p_break = 1; w->ends_phrase = true;
        }
        return 0;
    }

    if (cp == 0xFF1Bu || cp == ';') {
        *next_pos = j;
        if (w) {
            strcpy(w->after, ";"); strcpy(w->brk_text, ";");
            w->brk_pause_kind = CLARUS_PAUSE_BOUNDARY; w->brk_ms = 250; w->brk_in_phrase = 0;
            w->p_type = 2; w->p_break = 1; w->ends_phrase = true; w->ends_stretch = true;
        }
        *stop_stretch = (w != NULL);
        return 0;
    }

    if (cp == 0xFF1Au || cp == ':') {
        *next_pos = j;
        if (w) {
            strcpy(w->after, ":"); strcpy(w->brk_text, ":");
            w->brk_pause_kind = CLARUS_PAUSE_BOUNDARY; w->brk_ms = 500; w->brk_in_phrase = 0;
            w->p_type = 0; w->p_break = 2; w->ends_phrase = true; w->ends_stretch = true;
        }
        *stop_stretch = (w != NULL);
        return 0;
    }

    if (cp == 0x3002u || cp == '.') {
        *next_pos = j;
        if (w) {
            strcpy(w->after, "."); strcpy(w->brk_text, ".");
            w->brk_pause_kind = CLARUS_PAUSE_BOUNDARY; w->brk_ms = 500; w->brk_in_phrase = 0;
            w->p_type = 0; w->p_break = 2; w->ends_phrase = true; w->ends_stretch = true;
        }
        *stop_stretch = (w != NULL);
        return 0;
    }

    if (cp == 0xFF1Fu || cp == '?') {
        uint32_t nxt = j < ds->n ? ds->v[j].cp : 0u;
        bool dbl_e = (nxt == 0xFF01u || nxt == '!');
        bool dbl_q = (nxt == 0xFF1Fu || nxt == '?');
        if (dbl_e || dbl_q) {
            j++;
            while (j < ds->n && (ds->v[j].cp == 0xFF1Fu || ds->v[j].cp == '?' ||
                                 ds->v[j].cp == 0xFF01u || ds->v[j].cp == '!'))
                j++;
        }
        *next_pos = j;
        if (w) {
            strcpy(w->after, dbl_e ? "?!" : dbl_q ? "??" : "?");
            strcpy(w->brk_text, dbl_e ? "!" : "?");
            w->brk_pause_kind = CLARUS_PAUSE_BOUNDARY; w->brk_ms = 500; w->brk_in_phrase = 0;
            w->p_type = (dbl_e || dbl_q) ? 4 : 3;
            w->p_nuclear = 1; w->p_tone = 1; w->p_boundary = 1; w->p_break = 2;
            w->ends_phrase = true; w->ends_stretch = true;
        }
        *stop_stretch = (w != NULL);
        return 0;
    }

    if (cp == 0xFF01u || cp == '!') {
        uint32_t nxt = j < ds->n ? ds->v[j].cp : 0u;
        bool dbl = (nxt == 0xFF01u || nxt == '!');
        if (dbl) {
            j++;
            while (j < ds->n && (ds->v[j].cp == 0xFF01u || ds->v[j].cp == '!'))
                j++;
        }
        *next_pos = j;
        if (w) {
            strcpy(w->after, dbl ? "!!" : "!");
            strcpy(w->brk_text, "!");
            w->brk_pause_kind = CLARUS_PAUSE_BOUNDARY; w->brk_ms = 500; w->brk_in_phrase = 0;
            w->p_type = dbl ? 6 : 5;
            w->p_nuclear = 3; w->p_tone = 0; w->p_boundary = 0; w->p_break = 2;
            w->ends_phrase = true; w->ends_stretch = true;
        }
        *stop_stretch = (w != NULL);
        return 0;
    }

    *next_pos = j;
    return 0;
}

static int emit_cldr_symbol(const zh_state *st, uint32_t cp, uint32_t chars_end,
                            zh_word_list *wl, bool *pend_p40)
{
    int row = zh_hex_row(st->tab.sym, st->tab.sym_sz, cp, 5);
    size_t len = 0;
    const uint8_t *cell;
    uint32_t cps[32];
    size_t n = 0;

    /* Math/operator context shortcuts */
    if (cp == '+') return emit_py_word(wl, chars_end, pend_p40, "jia1", NULL, NULL) ? 0 : CLARUS_E_NOMEM;
    if (cp == '=') return emit_py_word(wl, chars_end, pend_p40, "deng3", "yu2", NULL) ? 0 : CLARUS_E_NOMEM;
    if (cp == '%') {
        zh_word *w = emit_py_word(wl, chars_end, pend_p40, "bai3", "fen1", "zhi0");
        return w ? 0 : CLARUS_E_NOMEM;
    }
    if (cp == '<' || cp == '`' || cp == '\'' || cp == '"')
        return 0;

    if (row < 0)
        return 0;
    cell = clarus_pk_table_cell(st->tab.sym, st->tab.sym_sz, (uint32_t)row, 1u, &len);
    if (cell == NULL || len == 0)
        return 0;
    /* Decode UTF-8 Hanzi label from table/sym */
    size_t i = 0;
    while (i < len && n < 32) {
        uint8_t b = cell[i];
        uint32_t u = 0;
        if (b < 0x80u) { u = b; i++; }
        else if ((b & 0xE0u) == 0xC0u && i + 1 < len) {
            u = ((uint32_t)(b & 0x1Fu) << 6) | (cell[i + 1] & 0x3Fu); i += 2;
        } else if ((b & 0xF0u) == 0xE0u && i + 2 < len) {
            u = ((uint32_t)(b & 0x0Fu) << 12) | ((uint32_t)(cell[i + 1] & 0x3Fu) << 6) | (cell[i + 2] & 0x3Fu);
            i += 3;
        } else {
            i++;
            continue;
        }
        if (zh_is_han(u))
            cps[n++] = u;
    }
    if (n > 0)
        return emit_synth_han(st, cps, n, chars_end, wl, pend_p40);
    return 0;
}

static bool has_pending_end_punct(const zh_dec_stream *ds, uint32_t from)
{
    for (uint32_t i = from; i < ds->n; i++) {
        uint32_t cp = ds->v[i].cp;
        if (cp == 0xFF1Bu || cp == ';' || cp == 0xFF1Au || cp == ':' ||
            cp == 0x3002u || cp == 0xFF1Fu || cp == '?' || cp == 0xFF01u || cp == '!')
            return true;
        if (cp == '.' && !(i + 1 < ds->n && ds->v[i + 1].cp == '.') &&
            !(i > from && ds->v[i - 1].cp == '.'))
            return true;
    }
    return false;
}

static void set_consumed(const zh_dec_stream *ds, const clarus_unit_in *in, uint32_t last_idx,
                         uint32_t *out_items, uint32_t *out_bytes)
{
    const zh_cp *lc = &ds->v[last_idx];
    const clarus_item *it = &in->item[lc->item_idx];
    *out_bytes = lc->byte_end;
    if (last_idx + 1u < ds->n && ds->v[last_idx + 1u].item_idx == lc->item_idx &&
        !it->is_ctl && lc->byte_end < it->off + it->len) {
        *out_items = lc->item_idx;
    } else {
        *out_items = lc->item_end;
    }
}

int zh_process_stream(const zh_state *st, const zh_dec_stream *ds, const clarus_unit_in *in,
                      zh_word_list *wl, uint32_t *out_items, uint32_t *out_bytes)
{
    uint32_t i = 0;
    bool pend_p40 = false;
    int32_t pending_ctl[8];
    uint8_t n_pend_ctl = 0;

    *out_items = 0;
    *out_bytes = (uint32_t)in->first_byte;

    if (!ds->complete && !has_pending_end_punct(ds, 0) && ds->n < 200)
        return 0; /* wait for complete utterance or sentence boundary */

    while (i < ds->n) {
        if (st->env.cancelled != NULL && st->env.cancelled(st->env.ctx))
            return CLARUS_E_CANCELLED;

        const zh_cp *cur = &ds->v[i];
        uint32_t wl_before = wl->n;

        /* Control items */
        if (cur->ctl_idx >= 0) {
            const clarus_ctl *c = &in->item[cur->ctl_idx].ctl;
            if (c->kind == CLARUS_C_LANGUAGE) {
                *out_items = cur->item_idx;
                *out_bytes = in->item[cur->ctl_idx].off;
                break;
            }
            if (c->kind == CLARUS_C_PRON) {
                clarus_pron pr;
                int prc = clarus_pron_parse(st->L, (const uint8_t *)c->ptr, c->len, &pr, wl->arena);
                zh_word *w = zh_wl_push(wl);
                if (w == NULL) return CLARUS_E_NOMEM;
                w->accent = 1u;
                w->level = 1;
                w->chars = cur->byte_end + c->src_len;
                w->chars_src = 0u;
                if (pend_p40) { w->pause_before_40 = true; pend_p40 = false; }
                for (uint8_t pk = 0; pk < n_pend_ctl && w->nctl < 8; pk++) {
                    const clarus_ctl *pc = &in->item[pending_ctl[pk]].ctl;
                    if (pc->kind == CLARUS_C_EMPHASIS) {
                        w->emph = 1u; w->accent = 4u; w->level = 4;
                    }
                    w->ctl_idx[w->nctl++] = pending_ctl[pk];
                }
                n_pend_ctl = 0;
                if (w->nctl < 8)
                    w->ctl_idx[w->nctl++] = cur->ctl_idx;
                if (prc == 1 && pr.nsyl > 0) {
                    for (uint32_t y = 0; y < pr.nsyl; y++) {
                        zh_syl sy;
                        memset(&sy, 0, sizeof sy);
                        sy.tone = pr.syl[y].tone;
                        sy.lex_tone = sy.tone;
                        sy.stress = pr.syl[y].stress;
                        for (uint32_t p = 0; p < pr.syl[y].nphone && sy.nph < sizeof sy.ph; p++) {
                            const char *sym = st->L->inv.phoneme[pr.phone[pr.syl[y].phone0 + p]].sym;
                            if (sym[0] != '\0')
                                sy.ph[sy.nph++] = sym[0];
                        }
                        if (!zh_word_add_syl(wl, w, &sy)) return CLARUS_E_NOMEM;
                    }
                } else {
                    zh_syl sy;
                    zh_pinyin_to_syl("a", 1, 1, false, &sy);
                    if (!zh_word_add_syl(wl, w, &sy)) return CLARUS_E_NOMEM;
                }
                set_consumed(ds, in, i, out_items, out_bytes);
                i++;
                continue;
            }
            if (n_pend_ctl < 8)
                pending_ctl[n_pend_ctl++] = cur->ctl_idx;
            set_consumed(ds, in, i, out_items, out_bytes);
            i++;
            continue;
        }

        uint32_t cp = cur->cp;
        if (zh_is_space_cp(cp)) {
            set_consumed(ds, in, i, out_items, out_bytes);
            i++;
            continue;
        }

        /* Malformed pronunciation annotation `[...] left in raw text by input lexer */
        if (cp == '`' && i + 1u < ds->n && ds->v[i + 1u].cp == '[') {
            uint32_t end = i + 2u;
            while (end < ds->n && ds->v[end].cp != ']' && ds->v[end].cp != 0)
                end++;
            if (end < ds->n && ds->v[end].cp == ']') {
                zh_word *w = zh_wl_push(wl);
                if (w == NULL) return CLARUS_E_NOMEM;
                w->accent = 1u; w->level = 1;
                w->chars = ds->v[end].byte_end;
                zh_syl sy;
                zh_pinyin_to_syl("a", 1, 1, false, &sy);
                if (!zh_word_add_syl(wl, w, &sy)) return CLARUS_E_NOMEM;
                i = end + 1u;
                goto attach_ctls;
            }
        }

        /* Opening quotes/brackets triggering `p40 pause */
        if (cp == 0x300Au || cp == 0x201Cu || cp == 0xFF08u) {
            if (wl->n > 0)
                pend_p40 = true;
            set_consumed(ds, in, i, out_items, out_bytes);
            i++;
            continue;
        }
        /* Closing brackets/quotes */
        if (is_silent_closing_punct(cp)) {
            if (cp == 0x300Bu || cp == 0xFF09u) {
                if (cp == 0xFF09u && wl->n > 0) {
                    zh_word *pw = &wl->w[wl->n - 1u];
                    if (pw->brk_pause_kind == 0) {
                        strcpy(pw->brk_text, ")");
                        pw->brk_pause_kind = CLARUS_PAUSE_BOUNDARY;
                        pw->brk_ms = 25;
                        pw->brk_in_phrase = 1;
                    }
                }
                pend_p40 = true;
            }
            set_consumed(ds, in, i, out_items, out_bytes);
            i++;
            continue;
        }
        if (cp == 0x00B7u) {
            if (wl->n > 0)
                pend_p40 = true;
            set_consumed(ds, in, i, out_items, out_bytes);
            i++;
            continue;
        }

        /* Clause/stretch punctuation (except '.' if part of decimal/date handled below) */
        if (is_punct_cp(cp)) {
            uint32_t nxt = i + 1u;
            bool stop = false;
            int rc = apply_punct(st, ds, i, &nxt, wl, &pend_p40, &stop);
            if (rc != 0) return rc;
            i = nxt;
            if (stop) {
                while (i < ds->n && is_silent_closing_punct(ds->v[i].cp))
                    i++;
                while (i < ds->n && ds->v[i].cp != 0 && zh_is_space_cp(ds->v[i].cp))
                    i++;
                set_consumed(ds, in, i - 1u, out_items, out_bytes);
                break;
            }
            set_consumed(ds, in, i - 1u, out_items, out_bytes);
            continue;
        }

        /* Currency prefixes US$ / NT$ before digits */
        if (i + 3 < ds->n &&
            ((cp == 'U' && ds->v[i + 1u].cp == 'S') || (cp == 'N' && ds->v[i + 1u].cp == 'T')) &&
            ds->v[i + 2u].cp == '$' && zh_is_ascii_digit(ds->v[i + 3u].cp)) {
            emit_letter(wl, cp, ds->v[i].byte_end, &pend_p40);
            emit_letter(wl, ds->v[i + 1u].cp, ds->v[i + 1u].byte_end, &pend_p40);
            uint32_t p_after = i + 3u;
            char d1[32]; size_t n1 = read_digits(ds, i + 3u, d1, sizeof d1, &p_after);
            emit_cardinal(wl, d1, n1, ds->v[p_after - 1u].byte_end, &pend_p40);
            emit_cldr_symbol(st, '$', ds->v[p_after - 1u].byte_end, wl, &pend_p40);
            i = p_after;
            goto attach_ctls;
        }

        /* Currency symbol prefix ($ / ￥ / € / £ + number) */
        if ((cp == '$' || cp == 0xFFE5u || cp == 0x00A5u || cp == 0x20ACu || cp == 0x00A3u) &&
            i + 1u < ds->n && zh_is_ascii_digit(ds->v[i + 1u].cp)) {
            uint32_t p_after = i + 1u;
            char d1[32]; size_t n1 = read_digits(ds, i + 1u, d1, sizeof d1, &p_after);
            if (p_after + 1u < ds->n && ds->v[p_after].cp == '.' && zh_is_ascii_digit(ds->v[p_after + 1u].cp)) {
                char d2[32]; uint32_t p2 = p_after + 1u;
                size_t n2 = read_digits(ds, p_after + 1u, d2, sizeof d2, &p2);
                emit_decimal(wl, d1, n1, d2, n2, ds->v[p2 - 1u].byte_end, &pend_p40, NULL);
                p_after = p2;
            } else {
                emit_cardinal(wl, d1, n1, ds->v[p_after - 1u].byte_end, &pend_p40);
            }
            emit_cldr_symbol(st, cp, ds->v[p_after - 1u].byte_end, wl, &pend_p40);
            i = p_after;
            goto attach_ctls;
        }

        /* Unary negative sign before digit */
        if (cp == '-' && i + 1u < ds->n && zh_is_ascii_digit(ds->v[i + 1u].cp) &&
            (i == 0 || !zh_is_ascii_digit(ds->v[i - 1u].cp))) {
            emit_py_word(wl, cur->byte_end, &pend_p40, "fu4", NULL, NULL);
            i++;
            cp = ds->v[i].cp;
            cur = &ds->v[i];
        }

        /* Numeric constructs starting at ASCII digit */
        if (zh_is_ascii_digit(cp)) {
            char d1[64];
            uint32_t p1 = i;
            size_t n1 = read_digits(ds, i, d1, sizeof d1, &p1);
            uint32_t sep = p1 < ds->n ? ds->v[p1].cp : 0u;

            /* Time HH:MM */
            if (sep == ':' && n1 <= 2 && p1 + 1u < ds->n && zh_is_ascii_digit(ds->v[p1 + 1u].cp)) {
                char d2[16]; uint32_t p2 = p1 + 1u;
                size_t n2 = read_digits(ds, p1 + 1u, d2, sizeof d2, &p2);
                if (n2 <= 2) {
                    uint32_t hh = 0, mm = 0;
                    for (size_t k = 0; k < n1; k++) hh = hh * 10u + (uint32_t)(d1[k] - '0');
                    for (size_t k = 0; k < n2; k++) mm = mm * 10u + (uint32_t)(d2[k] - '0');
                    if (hh > 0 || n1 == 1) {
                        char hbuf[16]; snprintf(hbuf, sizeof hbuf, "%u", hh % 100u);
                        emit_cardinal(wl, hbuf, strlen(hbuf), ds->v[p1 - 1u].byte_end, &pend_p40);
                    }
                    emit_py_word(wl, ds->v[p1].byte_end, &pend_p40, "dian3", NULL, NULL);
                    if (mm > 0) {
                        char mbuf[16]; snprintf(mbuf, sizeof mbuf, "%u", mm % 100u);
                        emit_cardinal(wl, mbuf, strlen(mbuf), ds->v[p2 - 1u].byte_end, &pend_p40);
                        emit_py_word(wl, ds->v[p2 - 1u].byte_end, &pend_p40, "fen1", NULL, NULL);
                    }
                    i = p2;
                    goto post_num_unit;
                }
            }

            /* Date YYYY.MM.DD */
            if (sep == '.' && n1 == 4 && p1 + 1u < ds->n && zh_is_ascii_digit(ds->v[p1 + 1u].cp)) {
                char d2[16]; uint32_t p2 = p1 + 1u;
                size_t n2 = read_digits(ds, p1 + 1u, d2, sizeof d2, &p2);
                if (p2 + 1u < ds->n && ds->v[p2].cp == '.' && zh_is_ascii_digit(ds->v[p2 + 1u].cp)) {
                    char d3[16]; uint32_t p3 = p2 + 1u;
                    size_t n3 = read_digits(ds, p2 + 1u, d3, sizeof d3, &p3);
                    if (valid_month_day(d2, n2, d3, n3)) {
                        zh_word *yw = zh_wl_push(wl);
                        if (!yw) return CLARUS_E_NOMEM;
                        yw->accent = 2u; yw->level = 2; yw->chars = ds->v[p1].byte_end;
                        if (pend_p40) { yw->pause_before_40 = true; pend_p40 = false; }
                        emit_digit_by_digit(wl, d1, n1, yw->chars, &pend_p40, yw);
                        add_py_syl(wl, yw, "nian2", 1u);
                        char mstr[8]; snprintf(mstr, sizeof mstr, "%d", (d2[0] - '0') * (n2 == 2 ? 10 : 1) + (n2 == 2 ? d2[1] - '0' : 0));
                        emit_cardinal(wl, mstr, strlen(mstr), ds->v[p2].byte_end, &pend_p40);
                        if (wl->n > 0) add_py_syl(wl, &wl->w[wl->n - 1u], "yue4", 1u);
                        char dstr[8]; snprintf(dstr, sizeof dstr, "%d", (d3[0] - '0') * (n3 == 2 ? 10 : 1) + (n3 == 2 ? d3[1] - '0' : 0));
                        emit_cardinal(wl, dstr, strlen(dstr), ds->v[p3 - 1u].byte_end, &pend_p40);
                        if (wl->n > 0) add_py_syl(wl, &wl->w[wl->n - 1u], "hao4", 1u);
                        i = p3;
                        goto post_num_unit;
                    }
                }
            }

            /* Date M/D/YYYY */
            if (sep == '/' && n1 <= 2 && p1 + 1u < ds->n && zh_is_ascii_digit(ds->v[p1 + 1u].cp)) {
                char d2[16]; uint32_t p2 = p1 + 1u;
                size_t n2 = read_digits(ds, p1 + 1u, d2, sizeof d2, &p2);
                if (p2 + 1u < ds->n && ds->v[p2].cp == '/' && zh_is_ascii_digit(ds->v[p2 + 1u].cp)) {
                    char d3[16]; uint32_t p3 = p2 + 1u;
                    size_t n3 = read_digits(ds, p2 + 1u, d3, sizeof d3, &p3);
                    if (n3 == 4 && valid_month_day(d1, n1, d2, n2)) {
                        zh_word *yw = zh_wl_push(wl);
                        if (!yw) return CLARUS_E_NOMEM;
                        yw->accent = 2u; yw->level = 2; yw->chars = ds->v[p3 - 1u].byte_end;
                        if (pend_p40) { yw->pause_before_40 = true; pend_p40 = false; }
                        emit_digit_by_digit(wl, d3, n3, yw->chars, &pend_p40, yw);
                        add_py_syl(wl, yw, "nian2", 1u);
                        char mstr[8]; snprintf(mstr, sizeof mstr, "%d", (d1[0] - '0') * (n1 == 2 ? 10 : 1) + (n1 == 2 ? d1[1] - '0' : 0));
                        emit_cardinal(wl, mstr, strlen(mstr), ds->v[p1].byte_end, &pend_p40);
                        if (wl->n > 0) add_py_syl(wl, &wl->w[wl->n - 1u], "yue4", 1u);
                        char dstr[8]; snprintf(dstr, sizeof dstr, "%d", (d2[0] - '0') * (n2 == 2 ? 10 : 1) + (n2 == 2 ? d2[1] - '0' : 0));
                        emit_cardinal(wl, dstr, strlen(dstr), ds->v[p2].byte_end, &pend_p40);
                        if (wl->n > 0) add_py_syl(wl, &wl->w[wl->n - 1u], "hao4", 1u);
                        i = p3;
                        goto post_num_unit;
                    }
                }
            }

            /* Fraction A/B */
            if (sep == '/' && p1 + 1u < ds->n && zh_is_ascii_digit(ds->v[p1 + 1u].cp)) {
                char d2[32]; uint32_t p2 = p1 + 1u;
                size_t n2 = read_digits(ds, p1 + 1u, d2, sizeof d2, &p2);
                emit_cardinal(wl, d2, n2, ds->v[p2 - 1u].byte_end, &pend_p40);
                zh_word *fw = emit_py_word(wl, ds->v[p2 - 1u].byte_end, &pend_p40, "fen1", "zhi1", NULL);
                if (!fw) return CLARUS_E_NOMEM;
                uint32_t f_start = wl->n - 1u;
                emit_cardinal(wl, d1, n1, ds->v[p1 - 1u].byte_end, &pend_p40);
                for (uint32_t k = f_start + 1u; k < wl->n; k++)
                    for (uint16_t s = 0; s < wl->w[k].nsyl; s++)
                        zh_word_add_syl(wl, fw, &wl->w[k].syl[s]);
                wl->n = f_start + 1u;
                i = p2;
                goto post_num_unit;
            }

            /* Decimal D.F (and optional %) */
            if (sep == '.' && p1 + 1u < ds->n && zh_is_ascii_digit(ds->v[p1 + 1u].cp)) {
                char d2[32]; uint32_t p2 = p1 + 1u;
                size_t n2 = read_digits(ds, p1 + 1u, d2, sizeof d2, &p2);
                if (p2 < ds->n && ds->v[p2].cp == '%') {
                    zh_word *pw = emit_py_word(wl, ds->v[p2].byte_end, &pend_p40, "bai3", "fen1", "zhi1");
                    if (!pw) return CLARUS_E_NOMEM;
                    emit_decimal(wl, d1, n1, d2, n2, ds->v[p2].byte_end, &pend_p40, pw);
                    i = p2 + 1u;
                } else {
                    emit_decimal(wl, d1, n1, d2, n2, ds->v[p2 - 1u].byte_end, &pend_p40, NULL);
                    i = p2;
                }
                goto post_num_unit;
            }

            /* Percent N% */
            if (sep == '%') {
                zh_word *pw = emit_py_word(wl, ds->v[p1].byte_end, &pend_p40, "bai3", "fen1", "zhi1");
                if (!pw) return CLARUS_E_NOMEM;
                uint32_t p_idx = wl->n - 1u;
                emit_cardinal(wl, d1, n1, ds->v[p1].byte_end, &pend_p40);
                for (uint32_t k = p_idx + 1u; k < wl->n; k++)
                    for (uint16_t s = 0; s < wl->w[k].nsyl; s++)
                        zh_word_add_syl(wl, pw, &wl->w[k].syl[s]);
                wl->n = p_idx + 1u;
                i = p1 + 1u;
                goto post_num_unit;
            }

            /* Year XXXX年 -> digit reading */
            if (n1 == 4 && (sep == 0x5E74u)) {
                emit_digit_by_digit(wl, d1, n1, ds->v[p1 - 1u].byte_end, &pend_p40, NULL);
                i = p1;
                goto attach_ctls;
            }

            /* Plain integer */
            emit_cardinal(wl, d1, n1, ds->v[p1 - 1u].byte_end, &pend_p40);
            i = p1;

        post_num_unit:
            /* Range `10-20` -> emit `至` (`41ZR`) unless 3-part ISO date */
            if (i < ds->n && ds->v[i].cp == '-' && i + 1u < ds->n && zh_is_ascii_digit(ds->v[i + 1u].cp)) {
                /* Check if preceded by YYYY-MM-DD pattern (1-2 digits followed by '-' then 1-2 digits) */
                char d_nxt[16]; uint32_t p_nxt = i + 1u;
                size_t n_nxt = read_digits(ds, i + 1u, d_nxt, sizeof d_nxt, &p_nxt);
                bool iso_date = (n1 == 4 && p_nxt < ds->n && ds->v[p_nxt].cp == '-');
                if (!iso_date) {
                    emit_py_word(wl, ds->v[i].byte_end, &pend_p40, "zhi4", NULL, NULL);
                    i++;
                } else {
                    i++;
                }
                (void)n_nxt;
            }
            /* Temperature 25°C / 25℃ */
            if (i + 1u < ds->n && ds->v[i].cp == 0x00B0u && (ds->v[i + 1u].cp == 'C' || ds->v[i + 1u].cp == 'c')) {
                emit_py_word(wl, ds->v[i].byte_end, &pend_p40, "du4", NULL, NULL);
                emit_letter(wl, 'c', ds->v[i + 1u].byte_end, &pend_p40);
                i += 2u;
            } else if (i < ds->n && ds->v[i].cp == 0x2103u) {
                emit_py_word(wl, ds->v[i].byte_end, &pend_p40, "she4", "shi4", "du4");
                i++;
            } else if (i < ds->n && zh_is_ascii_alpha(ds->v[i].cp)) {
                pend_p40 = true; /* p40 between digit and Latin unit (e.g. 5kg) */
            }
            goto attach_ctls;
        }

        /* Latin word */
        if (zh_is_ascii_alpha(cp)) {
            bool after_han = false;
            bool before_han = false;
            if (!ds->pinyin_mode) {
                if (wl->n > 0 && wl->w[wl->n - 1u].brk_pause_kind == 0u &&
                    wl->w[wl->n - 1u].after[0] == '\0') {
                    uint32_t p = i;
                    while (p > 0 && ds->v[p - 1u].cp != 0 && zh_is_space_cp(ds->v[p - 1u].cp))
                        p--;
                    if (p > 0 && ds->v[p - 1u].cp != 0 && zh_is_han(ds->v[p - 1u].cp))
                        after_han = true;
                }
                uint32_t k = i;
                while (k < ds->n && ds->v[k].cp != 0 && zh_is_ascii_alpha(ds->v[k].cp))
                    k++;
                while (k < ds->n && ds->v[k].cp != 0 && zh_is_space_cp(ds->v[k].cp))
                    k++;
                if (k < ds->n && ds->v[k].cp != 0 && zh_is_han(ds->v[k].cp))
                    before_han = true;
            }
            uint32_t nxt = i;
            uint32_t max_b = ds->v[ds->n - 1u].byte_end;
            int rc = emit_latin_run(st, ds, i, &nxt, ds->pinyin_mode, after_han, before_han,
                                    in->text, max_b, wl, &pend_p40);
            if (rc != 0) return rc;
            i = nxt;
            if (i < ds->n && zh_is_ascii_digit(ds->v[i].cp))
                pend_p40 = true;
            goto attach_ctls;
        }

        /* Hanzi run */
        if (zh_is_han(cp)) {
            uint32_t end = i + 1u;
            while (end < ds->n && ds->v[end].cp != 0 && zh_is_han(ds->v[end].cp))
                end++;
            const zh_cp *next_ctx = (end < ds->n && ds->v[end].cp != 0) ? &ds->v[end] : NULL;
            uint32_t raw_max = ds->v[end - 1u].byte_end;
            int rc = zh_emit_han_run(st, &ds->v[i], end - i, in->text, raw_max,
                                     wl, &pend_p40, next_ctx);
            if (rc != 0) return rc;
            i = end;
            goto attach_ctls;
        }

        /* Other symbol (CLDR `table/sym`) */
        {
            int rc = emit_cldr_symbol(st, cp, cur->byte_end, wl, &pend_p40);
            if (rc != 0) return rc;
            i++;
        }

    attach_ctls:
        set_consumed(ds, in, i - 1u, out_items, out_bytes);
        if (n_pend_ctl > 0 && wl->n > wl_before) {
            zh_word *fw = &wl->w[wl_before];
            for (uint8_t k = 0; k < n_pend_ctl && fw->nctl < 8; k++) {
                const clarus_ctl *c = &in->item[pending_ctl[k]].ctl;
                if (c->kind == CLARUS_C_EMPHASIS) {
                    fw->emph = 1u;
                    fw->accent = 4u;
                    fw->level = 4;
                }
                fw->ctl_idx[fw->nctl++] = pending_ctl[k];
            }
            n_pend_ctl = 0;
        }
    }

    while (n_pend_ctl > 0 && wl->ntail_ctl < 8) {
        wl->tail_ctl[wl->ntail_ctl++] = pending_ctl[--n_pend_ctl];
    }
    zh_postprocess_words(st, wl, NULL, 0, NULL);
    return 0;
}
