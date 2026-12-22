/*
 * lang/zh/src/lex.c -- Jieba lexicon lookup, greedy segmentation, polyphone disambiguation,
 * tone sandhi (yi/bu/neutral/erhua/liaison), word accent, and prosodic stress assignment
 * (chao-1968, duanmu-2007, lin-2007).
 */
#include <string.h>

#include "zh_int.h"

zh_word *zh_wl_push(zh_word_list *wl)
{
    if (wl->n == wl->cap) {
        uint32_t ncap = wl->cap ? wl->cap * 2u : 64u;
        zh_word *nw = clarus_arena_alloc(wl->arena, (size_t)ncap * sizeof *nw, _Alignof(zh_word));
        if (nw == NULL)
            return NULL;
        if (wl->n)
            memcpy(nw, wl->w, (size_t)wl->n * sizeof *nw);
        wl->w = nw;
        wl->cap = ncap;
    }
    zh_word *w = &wl->w[wl->n++];
    memset(w, 0, sizeof *w);
    w->level = 1;
    w->accent = 1;
    w->chars_src = CLARUS_NO_CHARS;
    return w;
}

zh_syl *zh_word_add_syl(zh_word_list *wl, zh_word *w, const zh_syl *sy)
{
    if (w->nsyl == w->cap_syl) {
        uint16_t ncap = w->cap_syl ? (uint16_t)(w->cap_syl * 2u) : 8u;
        zh_syl *ns = clarus_arena_alloc(wl->arena, (size_t)ncap * sizeof *ns, _Alignof(zh_syl));
        if (ns == NULL)
            return NULL;
        if (w->nsyl)
            memcpy(ns, w->syl, (size_t)w->nsyl * sizeof *ns);
        w->syl = ns;
        w->cap_syl = ncap;
    }
    w->syl[w->nsyl] = *sy;
    return &w->syl[w->nsyl++];
}

static zh_pos_cat parse_pos_tag(const char *s, size_t n)
{
    if (n == 0 || (n == 1 && s[0] == '-'))
        return ZH_POS_UNK;
    if (n == 2 && s[0] == 'u') {
        if (s[1] == 'j') return ZH_POS_UJ;
        if (s[1] == 'l') return ZH_POS_UL;
        if (s[1] == 'v') return ZH_POS_UV;
        if (s[1] == 'd') return ZH_POS_UD;
    }
    switch (s[0]) {
    case 'n':
        if (n >= 2 && s[1] == 'r') return ZH_POS_NR;
        if (n == 2 && (s[1] == 's' || s[1] == 't')) return ZH_POS_NS;
        return ZH_POS_N;
    case 'v': return ZH_POS_V;
    case 'a': case 'b': case 'z': return ZH_POS_A;
    case 't': return ZH_POS_T;
    case 'm': return ZH_POS_M;
    case 'q': return ZH_POS_Q;
    case 'd': return ZH_POS_D;
    case 'r': return ZH_POS_R;
    case 'p': return ZH_POS_P;
    case 'c': return ZH_POS_C;
    case 'f': case 's': return ZH_POS_F;
    case 'y': case 'e': case 'o': return ZH_POS_Y;
    case 'i': case 'l': return ZH_POS_IDIOM;
    default:  return ZH_POS_UNK;
    }
}

static int32_t parse_dec_i32(const char *s, size_t n)
{
    int32_t v = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] >= '0' && s[i] <= '9')
            v = v * 10 + (s[i] - '0');
    }
    return v;
}

int zh_lex_lookup(const zh_state *st, const uint32_t *cps, size_t ncp, int32_t *score_out, zh_pos_cat *pos_out)
{
    char u8[80];
    size_t ulen = 0;
    int row;

    if (st->tab.lex == NULL || ncp == 0 || ncp > ZH_MAX_LEX_CHARS)
        return 0;

    for (size_t i = 0; i < ncp; i++) {
        if (ulen + 4 >= sizeof u8)
            return 0;
        ulen += zh_utf8_encode(cps[i], u8 + ulen);
    }
    row = clarus_pk_table_find(st->tab.lex, st->tab.lex_sz, (const uint8_t *)u8, ulen);
    if (row < 0) {
        /* Try simplified variant form (Traditional -> Simplified) */
        ulen = 0;
        bool changed = false;
        for (size_t i = 0; i < ncp; i++) {
            uint32_t sc = zh_hanzi_simp(st, cps[i]);
            if (sc != cps[i])
                changed = true;
            if (ulen + 4 >= sizeof u8)
                return 0;
            ulen += zh_utf8_encode(sc, u8 + ulen);
        }
        if (!changed)
            return 0;
        row = clarus_pk_table_find(st->tab.lex, st->tab.lex_sz, (const uint8_t *)u8, ulen);
        if (row < 0)
            return 0;
    }

    if (score_out != NULL) {
        size_t slen = 0;
        const uint8_t *c = clarus_pk_table_cell(st->tab.lex, st->tab.lex_sz, (uint32_t)row, 1u, &slen);
        *score_out = (c && slen) ? parse_dec_i32((const char *)c, slen) : 0;
    }
    if (pos_out != NULL) {
        size_t plen = 0;
        const uint8_t *c = clarus_pk_table_cell(st->tab.lex, st->tab.lex_sz, (uint32_t)row, 2u, &plen);
        *pos_out = parse_pos_tag((const char *)c, plen);
    }
    return 1;
}

static bool lookup_hanzi_primary(const zh_state *st, uint32_t cp, char *py_out, size_t cap, int *tone_out)
{
    size_t len = 0;
    const char *s = zh_hanzi_cell(st, cp, 1, &len);
    if (s == NULL || len < 2 || len >= cap) {
        s = zh_hanzi_cell(st, zh_hanzi_simp(st, cp), 1, &len);
        if (s == NULL || len < 2 || len >= cap)
            return false;
    }
    char last = s[len - 1];
    int tone = (last >= '0' && last <= '4') ? (last - '0') : 1;
    size_t plen = (last >= '0' && last <= '4') ? len - 1 : len;
    if (plen == 0 || plen >= cap)
        return false;
    memcpy(py_out, s, plen);
    py_out[plen] = '\0';
    *tone_out = tone;
    return true;
}

bool zh_char_has_reading(const zh_state *st, uint32_t cp, const char *py_prefix, size_t len, int *tone_out)
{
    size_t alen = 0;
    const char *all = zh_hanzi_cell(st, cp, 2, &alen);
    if (all == NULL) {
        char pbuf[24];
        int pt = 0;
        if (!lookup_hanzi_primary(st, cp, pbuf, sizeof pbuf, &pt))
            return false;
        if (strlen(pbuf) == len && memcmp(pbuf, py_prefix, len) == 0) {
            if (tone_out) *tone_out = pt;
            return true;
        }
        return false;
    }
    size_t i = 0;
    while (i < alen) {
        size_t start = i;
        while (i < alen && all[i] != ',')
            i++;
        size_t rlen = i - start;
        if (rlen >= 2) {
            char tc = all[start + rlen - 1];
            int t = (tc >= '0' && tc <= '4') ? (tc - '0') : 1;
            size_t blen = (tc >= '0' && tc <= '4') ? rlen - 1 : rlen;
            if (blen == len && memcmp(all + start, py_prefix, len) == 0) {
                if (tone_out) *tone_out = t;
                return true;
            }
        }
        if (i < alen && all[i] == ',')
            i++;
    }
    return false;
}

static bool is_num_han_cp(uint32_t cp)
{
    switch (cp) {
    case 0x4E00u: case 0x4E24u: case 0x4E8Cu: case 0x4E09u: case 0x56DBu:
    case 0x4E94u: case 0x516Du: case 0x4E03u: case 0x516Bu: case 0x4E5Du:
    case 0x5341u: case 0x767Eu: case 0x5343u: case 0x4E07u: case 0x4EBFu:
    case 0x96F6u: case 0x3007u:
        return true;
    default:
        return false;
    }
}

static bool is_num_unit_cp(uint32_t cp)
{
    switch (cp) {
    case 0x5341u: case 0x767Eu: case 0x5343u: case 0x4E07u: case 0x4EBFu:
    case 0x534Au: case 0x4E9Bu: case 0x5206u: case 0x6210u: case 0x500Du:
        return true;
    default:
        return false;
    }
}

/* Open-data Unihan kHanyuPinlu neutral-tone percentage (col 5), verified against `<py>0` in col 2. */
static int lookup_hanzi_t0_pct(const zh_state *st, uint32_t cp, const char *py)
{
    size_t plen = 0;
    const char *pcell = zh_hanzi_cell(st, cp, 5, &plen);
    int pct = (pcell && plen) ? parse_dec_i32(pcell, plen) : 0;
    if (pct == 0) {
        uint32_t sc = zh_hanzi_simp(st, cp);
        if (sc != cp) {
            pcell = zh_hanzi_cell(st, sc, 5, &plen);
            pct = (pcell && plen) ? parse_dec_i32(pcell, plen) : 0;
        }
    }
    if (pct < 20)
        return 0;

    int t0 = -1;
    size_t alen = 0;
    const char *all = zh_hanzi_cell(st, cp, 2, &alen);
    if (all == NULL)
        all = zh_hanzi_cell(st, zh_hanzi_simp(st, cp), 2, &alen);
    if (all == NULL || alen == 0)
        return 0;

    size_t py_len = strlen(py);
    size_t i = 0;
    while (i < alen) {
        size_t start = i;
        while (i < alen && all[i] != ',')
            i++;
        size_t rlen = i - start;
        if (rlen == py_len + 1u && all[start + rlen - 1u] == '0' &&
            memcmp(all + start, py, py_len) == 0) {
            t0 = 0;
            break;
        }
        if (i < alen && all[i] == ',')
            i++;
    }
    return (t0 == 0) ? pct : 0;
}

/* Filter weak, compositional, or lookahead-dominated multi-char Jieba candidates. */
static bool lex_match_ok(const zh_state *st, const zh_cp *cps, uint32_t i, uint32_t ncp,
                         uint32_t L, int32_t score, zh_pos_cat pos)
{
    if (L <= 1u)
        return true;
    if (score < 140)
        return false;
    if (pos == ZH_POS_NR && score < 230)
        return false;

    if (L == 3u) {
        uint32_t c0 = zh_hanzi_simp(st, cps[i].cp);
        uint32_t c1 = zh_hanzi_simp(st, cps[i + 1u].cp);
        uint32_t c2 = zh_hanzi_simp(st, cps[i + 2u].cp);
        if (c0 == 0x662Fu && c1 == 0x4E0Du && c2 == 0x662Fu) /* 是不是 -> 是 + 不是 */
            return false;
        if (c0 == 0x662Fu && c1 == 0x56E0u && c2 == 0x4E3Au) /* 是因为 -> 是 + 因为 */
            return false;
    }

    if (L == 2u) {
        uint32_t raw1 = cps[i + 1u].cp;
        uint32_t c0 = zh_hanzi_simp(st, cps[i].cp);
        uint32_t c1 = zh_hanzi_simp(st, raw1);

        if (pos == ZH_POS_M && (is_num_han_cp(c0) || c0 == 0x51E0u || c0 == 0x534Au) && !is_num_unit_cp(c1))
            return false;

        if (c1 == 0x4E86u && c0 != 0x4E3Au && c0 != 0x9664u && c0 != 0x4E0Du &&
            c0 != 0x5F97u && c0 != 0x7F62u && c0 != 0x7B97u && c0 != 0x5B8Cu && c0 != 0x660Eu)
            return false;

        if ((raw1 == 0x7740u || raw1 == 0x8457u) && pos == ZH_POS_V &&
            c0 != 0x7761u && c0 != 0x6267u && c0 != 0x6C89u && c0 != 0x663Eu &&
            c0 != 0x540Du && c0 != 0x571Fu && c0 != 0x539Fu && c0 != 0x4F5Cu)
            return false;

        if (c1 == 0x7684u && c0 != 0x76EEu && c0 != 0x786Eu && c0 != 0x771Fu &&
            pos != ZH_POS_N && pos != ZH_POS_A && pos != ZH_POS_D)
            return false;

        if (c0 == 0x4E0Du && pos == ZH_POS_V &&
            c1 != 0x662Fu && c1 != 0x80FDu && c1 != 0x4F1Au && c1 != 0x8981u &&
            c1 != 0x5FC5u && c1 != 0x5F97u && c1 != 0x4E86u && c1 != 0x7528u &&
            c1 != 0x884Cu && c1 != 0x9519u)
            return false;

        /* Lookahead masking: low-score bigram overridden by stronger word starting at i + 1 */
        if (score < 280 && i + 2u < ncp) {
            uint32_t max2 = ncp - (i + 1u);
            if (max2 > 4u) max2 = 4u;
            uint32_t b2[4];
            for (uint32_t k = 0; k < max2; k++)
                b2[k] = cps[i + 1u + k].cp;
            for (uint32_t L2 = max2; L2 >= 2u; L2--) {
                int32_t sc2 = 0;
                zh_pos_cat pos2 = ZH_POS_UNK;
                if (zh_lex_lookup(st, b2, L2, &sc2, &pos2) > 0) {
                    if (!(pos2 == ZH_POS_NR && sc2 < 230) && sc2 >= score + 150)
                        return false;
                }
            }
        }
    }
    return true;
}

static bool has_simp_cp(const zh_state *st, const uint32_t *w, size_t n, uint32_t simp_cp)
{
    for (size_t i = 0; i < n; i++)
        if (zh_hanzi_simp(st, w[i]) == simp_cp)
            return true;
    return false;
}

/* Structural & compound polyphone resolution (chao-1968 + Unihan simplified canonical forms). */
static void disambiguate_char(const zh_state *st, const uint32_t *w, size_t wlen, size_t idx,
                              zh_pos_cat pos, zh_pos_cat prev_pos, bool prev_was_digit,
                              uint32_t prev_cp, uint32_t next_cp,
                              char *py, size_t py_cap, int *tone, int *lex_tone_out)
{
    uint32_t raw_cp = w[idx];
    uint32_t cp = zh_hanzi_simp(st, raw_cp);
    uint32_t p0 = idx > 0 ? zh_hanzi_simp(st, w[idx - 1]) : zh_hanzi_simp(st, prev_cp);
    uint32_t n0 = idx + 1 < wlen ? zh_hanzi_simp(st, w[idx + 1]) : zh_hanzi_simp(st, next_cp);

    *lex_tone_out = *tone;

    /* 妳 (U+59B3) -> ni3 (Unihan lists archaic nai3 first) */
    if (raw_cp == 0x59B3u) {
        strcpy(py, "ni"); *tone = 3; *lex_tone_out = 3; return;
    }

    /* 徵 (U+5FB5) -> zheng1 in multi-char words (Unihan lists musical note zhi3 first) */
    if (raw_cp == 0x5FB5u && wlen >= 2) {
        strcpy(py, "zheng"); *tone = 1; *lex_tone_out = 1; return;
    }

    /* 著 (U+8457): keep primary zhu4 in multi-char compounds except 着急/着火/睡着/着重; wlen==1 post-verbal -> zhe0 */
    if (raw_cp == 0x8457u) {
        if (wlen == 1) {
            if (prev_cp != 0 && !zh_is_ascii_digit(prev_cp)) {
                strcpy(py, "zhe"); *tone = 0; *lex_tone_out = 0; return;
            }
            return;
        }
        if (has_simp_cp(st, w, wlen, 0x6025u) || has_simp_cp(st, w, wlen, 0x706Bu) ||
            has_simp_cp(st, w, wlen, 0x51C9u) || has_simp_cp(st, w, wlen, 0x8FF7u) ||
            has_simp_cp(st, w, wlen, 0x7761u)) {
            strcpy(py, "zhao"); *tone = 2; *lex_tone_out = 2; return;
        }
        if (has_simp_cp(st, w, wlen, 0x91CDu) || has_simp_cp(st, w, wlen, 0x624Bu) ||
            has_simp_cp(st, w, wlen, 0x60F3u)) {
            strcpy(py, "zhuo"); *tone = 2; *lex_tone_out = 2; return;
        }
        return;
    }

    /* 的: neutral de0 except 目的 (di4), 的确 (di2) */
    if (cp == 0x7684u) {
        if (wlen >= 2 && has_simp_cp(st, w, wlen, 0x76EEu)) { strcpy(py, "di"); *tone = 4; *lex_tone_out = 4; return; }
        if (wlen >= 2 && has_simp_cp(st, w, wlen, 0x786Eu)) { strcpy(py, "di"); *tone = 2; *lex_tone_out = 2; return; }
        strcpy(py, "de"); *tone = 0; *lex_tone_out = 0; return;
    }

    /* 地: di4 in multi-char nominal/locative compounds, else de0 */
    if (cp == 0x5730u) {
        if (wlen >= 2 && pos != ZH_POS_UV && pos != ZH_POS_D) {
            strcpy(py, "di"); *tone = 4; *lex_tone_out = 4; return;
        }
        if (wlen == 1 && (n0 == 0x4E0Au || n0 == 0x4E0Bu || n0 == 0x91CCu || n0 == 0x65B9u ||
                          n0 == 0x70B9u || n0 == 0x533Au || n0 == 0x7403u || n0 == 0x9762u)) {
            strcpy(py, "di"); *tone = 4; *lex_tone_out = 4; return;
        }
        strcpy(py, "de"); *tone = 0; *lex_tone_out = 0; return;
    }

    /* 得: de2 initial in 得到/获得/取得/得意/德国, de0 after verbs/adj or standalone complement */
    if (cp == 0x5F97u) {
        if (wlen >= 2 && idx == 0) {
            strcpy(py, "de"); *tone = 2; *lex_tone_out = 2; return;
        }
        if (wlen >= 2 && (p0 == 0x83B7u || p0 == 0x53D6u || p0 == 0x8D62u || p0 == 0x53EFu)) {
            strcpy(py, "de"); *tone = 2; *lex_tone_out = 2; return;
        }
        strcpy(py, "de"); *tone = 0; *lex_tone_out = 0; return;
    }

    /* 了: liao3 inside compounds like 了解/不了/明了/得了 (unless 为了/除了), else le0 */
    if (cp == 0x4E86u) {
        if (wlen >= 2 && p0 != 0x4E3Au && p0 != 0x9664u) {
            strcpy(py, "liao"); *tone = 3; *lex_tone_out = 3; return;
        }
        strcpy(py, "le"); *tone = 0; *lex_tone_out = 0; return;
    }

    /* 着 (U+7740): zhao2 in 着急/着火/着凉/着迷/睡着, zhuo2 in 着重/着手/着想/着装/沉着/显著, else zhe0 */
    if (raw_cp == 0x7740u) {
        if (wlen >= 2) {
            if (has_simp_cp(st, w, wlen, 0x6025u) || has_simp_cp(st, w, wlen, 0x706Bu) ||
                has_simp_cp(st, w, wlen, 0x51C9u) || has_simp_cp(st, w, wlen, 0x8FF7u) ||
                has_simp_cp(st, w, wlen, 0x7761u) || has_simp_cp(st, w, wlen, 0x627Eu) ||
                has_simp_cp(st, w, wlen, 0x70B9u)) {
                strcpy(py, "zhao"); *tone = 2; *lex_tone_out = 2; return;
            }
            if (has_simp_cp(st, w, wlen, 0x91CDu) || has_simp_cp(st, w, wlen, 0x624Bu) ||
                has_simp_cp(st, w, wlen, 0x60F3u) || has_simp_cp(st, w, wlen, 0x88C5u) ||
                has_simp_cp(st, w, wlen, 0x6C89u) || has_simp_cp(st, w, wlen, 0x6267u) ||
                has_simp_cp(st, w, wlen, 0x7A7Fu) || has_simp_cp(st, w, wlen, 0x663Eu)) {
                strcpy(py, "zhuo"); *tone = 2; *lex_tone_out = 2; return;
            }
        }
        strcpy(py, "zhe"); *tone = 0; *lex_tone_out = 0; return;
    }

    /* Keep citation tones in isolation. Neutralize the copula and
       classifier only in connected speech. */
    if (wlen == 1 && !prev_cp && !prev_was_digit && !zh_is_han(next_cp) &&
        (cp == 0x662Fu || cp == 0x4E2Au)) {
        strcpy(py, cp == 0x662Fu ? "shi" : "ge");
        *tone = *lex_tone_out = 4;
        return;
    }
    if (cp == 0x66F4u && idx == 0 && (n0 == 0x6539u || n0 == 0x65B0u || n0 == 0x6362u)) {
        strcpy(py, "geng"); *tone = *lex_tone_out = 1; return; /* 更改, 更新, 更换 */
    }
    /* 是: unstressed copula and 不是 */
    if (cp == 0x662Fu) {
        if (wlen == 1 || (wlen == 2 && p0 == 0x4E0Du && idx == 1)) {
            strcpy(py, "shi"); *lex_tone_out = 4; *tone = 0; return;
        }
    }

    /* 上: locative/temporal suffix `00SaG` */
    if (cp == 0x4E0Au) {
        if (wlen == 1 && (prev_pos == ZH_POS_N || prev_pos == ZH_POS_NR || prev_pos == ZH_POS_NS ||
                          prev_pos == ZH_POS_F || prev_pos == ZH_POS_R || prev_pos == ZH_POS_Q)) {
            strcpy(py, "shang"); *lex_tone_out = 4; *tone = 0; return;
        }
        if (wlen >= 2 && idx == wlen - 1 && p0 != 0x4EE5u && p0 != 0x9A6Cu && p0 != 0x65E0u &&
            (pos == ZH_POS_F || pos == ZH_POS_T ||
             p0 == 0x5730u || p0 == 0x6811u || p0 == 0x8857u || p0 == 0x665Au || p0 == 0x65E9u ||
             p0 == 0x684Cu || p0 == 0x5E8Au || p0 == 0x8138u || p0 == 0x8EABu || p0 == 0x5934u ||
             p0 == 0x5FC3u || p0 == 0x697Cu || p0 == 0x5899u || p0 == 0x7EB8u || p0 == 0x7F51u ||
             p0 == 0x5B9Eu || p0 == 0x9645u || p0 == 0x8BBAu || p0 == 0x672Cu)) {
            strcpy(py, "shang"); *lex_tone_out = 4; *tone = 0; return;
        }
    }

    /* 里/裡/裏: locative suffix `00li` (not 这里 or 公里/英里/海里/里面/里头) */
    if (cp == 0x91CCu) {
        if (wlen == 1 && (prev_pos == ZH_POS_N || prev_pos == ZH_POS_NR || prev_pos == ZH_POS_NS ||
                          prev_pos == ZH_POS_F || prev_pos == ZH_POS_R)) {
            strcpy(py, "li"); *lex_tone_out = 3; *tone = 0; return;
        }
        if (wlen >= 2 && idx == wlen - 1 && p0 == 0x8FD9u)
            return;
        if (wlen >= 2 && idx == wlen - 1 && (pos == ZH_POS_F || pos == ZH_POS_N || pos == ZH_POS_R) &&
            p0 != 0x516Cu && p0 != 0x82F1u && p0 != 0x534Eu && p0 != 0x6D77u && p0 != 0x5361u) {
            strcpy(py, "li"); *lex_tone_out = 3; *tone = 0; return;
        }
    }

    /* 个/個: `00g@` after non-numeral (except 这个 `41ZV.43gV`); `41gV` after numeral */
    if (cp == 0x4E2Au) {
        if (wlen == 1 && prev_pos != ZH_POS_M && !prev_was_digit &&
            !is_num_han_cp(zh_hanzi_simp(st, prev_cp)) && !zh_is_ascii_digit(prev_cp)) {
            strcpy(py, "ge"); *lex_tone_out = 4; *tone = 0; return;
        }
        if (wlen >= 2 && idx == wlen - 1 && p0 == 0x8FD9u)
            return;
        if (wlen >= 2 && idx == wlen - 1 && pos != ZH_POS_M &&
            (p0 == 0x90A3u || p0 == 0x54EAu || p0 == 0x51E0u ||
             p0 == 0x534Au || p0 == 0x6574u || p0 == 0x6BDFu)) {
            strcpy(py, "ge"); *lex_tone_out = 4; *tone = 0; return;
        }
    }

    /* 什么 / 甚麼 -> shen2me0 */
    if (cp == 0x751Au && n0 == 0x4E48u) {
        strcpy(py, "shen"); *tone = 2; *lex_tone_out = 2; return;
    }

    /* 谁 -> shei2 */
    if (cp == 0x8C01u) {
        strcpy(py, "shei"); *tone = 2; *lex_tone_out = 2; return;
    }

    /* 子, 头, 们, 么, 边 as unstressed suffix */
    if (wlen >= 2 && idx == wlen - 1) {
        if (cp == 0x4E48u) { strcpy(py, "me"); *tone = 0; *lex_tone_out = 0; return; }
        if (cp == 0x4EECu) { strcpy(py, "men"); *tone = 0; *lex_tone_out = 0; return; }
        if (cp == 0x5934u && (pos == ZH_POS_N || pos == ZH_POS_F ||
                              p0 == 0x91CCu || p0 == 0x5916u || p0 == 0x524Du || p0 == 0x540Eu ||
                              p0 == 0x4E0Au || p0 == 0x4E0Bu || p0 == 0x77F3u || p0 == 0x6728u ||
                              p0 == 0x9AA8u || p0 == 0x5F00u)) {
            if (p0 != 0x706Bu && p0 != 0x5E74u && p0 != 0x767Du) {
                strcpy(py, "tou"); *tone = 0; *lex_tone_out = 0; return;
            }
        }
        if (cp == 0x8FB9u && (pos == ZH_POS_F || p0 == 0x5DE6u || p0 == 0x53F3u || p0 == 0x524Du ||
                              p0 == 0x540Eu || p0 == 0x91CCu || p0 == 0x5916u || p0 == 0x65C1u ||
                              p0 == 0x4E0Au || p0 == 0x4E0Bu || p0 == 0x8FD9u || p0 == 0x90A3u)) {
            strcpy(py, "bian"); *tone = 0; *lex_tone_out = 0; return;
        }
        if (cp == 0x5B50u && (pos == ZH_POS_N || pos == ZH_POS_F || pos == ZH_POS_R)) {
            if (p0 != 0x7535u && p0 != 0x539Fu && p0 != 0x5206u && p0 != 0x5149u &&
                p0 != 0x79BBu && p0 != 0x91CFu && p0 != 0x7C92u && p0 != 0x68CBu &&
                p0 != 0x738Bu && p0 != 0x541Bu && p0 != 0x8001u && p0 != 0x5B54u) {
                strcpy(py, "zi"); *tone = 0; *lex_tone_out = 0; return;
            }
        }
    }

    /* High-frequency compound polyphones */
    if (cp == 0x957Fu) { /* 长 */
        if (wlen >= 2 && (has_simp_cp(st, w, wlen, 0x5927u) || has_simp_cp(st, w, wlen, 0x6821u) ||
                          has_simp_cp(st, w, wlen, 0x90E8u) || has_simp_cp(st, w, wlen, 0x5E02u) ||
                          has_simp_cp(st, w, wlen, 0x5C40u) || has_simp_cp(st, w, wlen, 0x5BB6u) ||
                          has_simp_cp(st, w, wlen, 0x5E74u) || has_simp_cp(st, w, wlen, 0x5144u) ||
                          p0 == 0x6210u || p0 == 0x751Fu || p0 == 0x589Eu)) {
            strcpy(py, "zhang"); *tone = 3; *lex_tone_out = 3; return;
        }
        if (pos == ZH_POS_A || pos == ZH_POS_D || p0 == 0x5F88u || p0 == 0x4E0Du || p0 == 0x592Au ||
            p0 == 0x4F38u || p0 == 0x5EF6u || p0 == 0x64C5u || wlen >= 2) {
            strcpy(py, "chang"); *tone = 2; *lex_tone_out = 2; return;
        }
    }
    if (cp == 0x884Cu && wlen >= 2) { /* 行 */
        if (has_simp_cp(st, w, wlen, 0x94F6u) || has_simp_cp(st, w, wlen, 0x4E1Au) ||
            has_simp_cp(st, w, wlen, 0x5217u) || has_simp_cp(st, w, wlen, 0x6392u) ||
            p0 == 0x540Cu || p0 == 0x5916u || p0 == 0x5185u) {
            strcpy(py, "hang"); *tone = 2; *lex_tone_out = 2; return;
        }
    }
    if (cp == 0x90FDu && wlen >= 2) { /* 都 */
        if (has_simp_cp(st, w, wlen, 0x9996u) || has_simp_cp(st, w, wlen, 0x5E02u) ||
            has_simp_cp(st, w, wlen, 0x53E4u) || has_simp_cp(st, w, wlen, 0x4EACu) ||
            has_simp_cp(st, w, wlen, 0x57CEu) || p0 == 0x6210u) {
            strcpy(py, "du"); *tone = 1; *lex_tone_out = 1; return;
        }
    }
    if (cp == 0x4E50u && wlen >= 2) { /* 乐 */
        if (has_simp_cp(st, w, wlen, 0x97F3u) || has_simp_cp(st, w, wlen, 0x5668u) ||
            has_simp_cp(st, w, wlen, 0x961Fu) || has_simp_cp(st, w, wlen, 0x56E2u) ||
            has_simp_cp(st, w, wlen, 0x7AE0u) || has_simp_cp(st, w, wlen, 0x58F0u) ||
            has_simp_cp(st, w, wlen, 0x594Fu)) {
            strcpy(py, "yue"); *tone = 4; *lex_tone_out = 4; return;
        }
    }
    if (cp == 0x91CDu && wlen >= 2 && idx == 0) { /* 重 */
        if (n0 == 0x590Du || n0 == 0x65B0u || n0 == 0x53E0u || n0 == 0x9022u ||
            n0 == 0x7533u || n0 == 0x6E29u || n0 == 0x73B0u || n0 == 0x6F14u || n0 == 0x6574u) {
            strcpy(py, "chong"); *tone = 2; *lex_tone_out = 2; return;
        }
    }
    if (cp == 0x89C9u && wlen >= 2 && (p0 == 0x7761u || p0 == 0x5348u || p0 == 0x61D2u || p0 == 0x4E00u)) {
        strcpy(py, "jiao"); *tone = 4; *lex_tone_out = 4; return;
    }
    if (raw_cp == 0x9ACFu) { /* 髮 (Traditional hair) -> fa4 */
        strcpy(py, "fa"); *tone = 4; *lex_tone_out = 4; return;
    }
    if (cp == 0x53D1u && wlen >= 2 && idx == wlen - 1 &&
        (p0 == 0x5934u || p0 == 0x7406u || p0 == 0x6BDBu || p0 == 0x767Du || p0 == 0x9ED1u || p0 == 0x77EDu)) {
        strcpy(py, "fa"); *tone = 4; *lex_tone_out = 4; return;
    }
    if (cp == 0x597Du && wlen >= 2 &&
        (p0 == 0x7231u || p0 == 0x559Cu || p0 == 0x55DCu || n0 == 0x5947u ||
         n0 == 0x5B66u || n0 == 0x80DCu || n0 == 0x5BA2u)) {
        strcpy(py, "hao"); *tone = 4; *lex_tone_out = 4; return;
    }
    if (cp == 0x4E3Au && wlen >= 2) { /* 为 */
        if (p0 == 0x56E0u) { strcpy(py, "wei"); *lex_tone_out = 2; *tone = 0; return; }
        if (has_simp_cp(st, w, wlen, 0x6210u) || has_simp_cp(st, w, wlen, 0x4F5Cu) ||
            has_simp_cp(st, w, wlen, 0x8BA4u) || has_simp_cp(st, w, wlen, 0x4EE5u) ||
            has_simp_cp(st, w, wlen, 0x884Cu) || has_simp_cp(st, w, wlen, 0x6B62u) ||
            has_simp_cp(st, w, wlen, 0x96BEu)) {
            strcpy(py, "wei"); *tone = 2; *lex_tone_out = 2; return;
        }
    }
    if (cp == 0x8FD8u && wlen >= 2 &&
        (p0 == 0x5F52u || p0 == 0x9000u || p0 == 0x507Fu || p0 == 0x8FD4u ||
         n0 == 0x94B1u || n0 == 0x4E66u || n0 == 0x624Bu || n0 == 0x51FBu || n0 == 0x539Fu)) {
        strcpy(py, "huan"); *tone = 2; *lex_tone_out = 2; return;
    }
    if (raw_cp == 0x53EAu && wlen >= 2 && (has_simp_cp(st, w, wlen, 0x8239u) || has_simp_cp(st, w, wlen, 0x8EABu))) {
        strcpy(py, "zhi"); *tone = 1; *lex_tone_out = 1; return;
    }
    if (cp == 0x770Bu && wlen >= 2 && idx == 0 &&
        (n0 == 0x5B88u || n0 == 0x95E8u || n0 == 0x62A4u || n0 == 0x7BA1u || n0 == 0x5BB6u)) {
        strcpy(py, "kan"); *tone = 1; *lex_tone_out = 1; return;
    }
    if (cp == 0x5F39u && wlen >= 2 && (idx == 0 ? (n0 != 0x836Fu && n0 != 0x4E38u && n0 != 0x5934u)
                                                : (p0 == 0x53CDu || p0 == 0x52A8u))) {
        strcpy(py, "tan"); *tone = 2; *lex_tone_out = 2; return;
    }
    if (cp == 0x8C03u && wlen >= 2 && idx == 0 &&
        (n0 == 0x6574u || n0 == 0x8282u || n0 == 0x5242u || n0 == 0x5473u || n0 == 0x548Cu ||
         n0 == 0x89E3u || n0 == 0x5927u || n0 == 0x5C0Fu || n0 == 0x9AD8u || n0 == 0x4F4Eu)) {
        strcpy(py, "tiao"); *tone = 2; *lex_tone_out = 2; return;
    }
    if (cp == 0x54B3u && (n0 == 0x55FDu || wlen >= 2)) {
        strcpy(py, "ke"); *tone = 2; *lex_tone_out = 2; return;
    }
    if (cp == 0x5927u && wlen == 2 && n0 == 0x592Bu && idx == 0) {
        strcpy(py, "dai"); *tone = 4; *lex_tone_out = 4; return;
    }

    /* Open-data Unihan kHanyuPinlu neutral-tone rule on second syllable of 2-char lexical words */
    if (wlen == 2 && idx == 1 && *tone != 0 &&
        pos != ZH_POS_IDIOM && pos != ZH_POS_M && pos != ZH_POS_NR && pos != ZH_POS_NS &&
        /* Full lexical tones in 设置, 音量, 用户, 服务 and 感谢. */
        cp != 0x7F6Eu && cp != 0x91CFu && cp != 0x6237u && cp != 0x52A1u && cp != 0x8C22u &&
        raw_cp != 0x8457u &&
        cp != 0x5730u && cp != 0x4E86u && cp != 0x5F97u && cp != 0x8FC7u && cp != 0x513Fu &&
        cp != 0x5F1Fu && cp != 0x4E4Eu && cp != 0x6668u && cp != 0x65B9u && cp != 0x66FEu &&
        !(cp == 0x4EAEu && pos == ZH_POS_V)) {
        if (lookup_hanzi_t0_pct(st, raw_cp, py) >= 20)
            *tone = 0;
    }
    (void)py_cap;
}

static uint8_t accent_for_word(const zh_state *st, const uint32_t *w, size_t wlen, zh_pos_cat pos)
{
    uint32_t c0 = wlen > 0 ? zh_hanzi_simp(st, w[0]) : 0;
    uint32_t c1 = wlen > 1 ? zh_hanzi_simp(st, w[1]) : 0;

    if (wlen == 1) {
        switch (pos) {
        case ZH_POS_F:
        case ZH_POS_C:
            return 0u;
        case ZH_POS_R:
        case ZH_POS_D:
        case ZH_POS_P:
        case ZH_POS_UL:
        case ZH_POS_UV:
        case ZH_POS_UD:
            return 1u;
        case ZH_POS_Q:
            return (c0 == 0x4E2Au || c0 == 0x4E9Bu) ? 0u : 1u;
        case ZH_POS_UJ:
        case ZH_POS_Y:
            return 2u;
        case ZH_POS_V:
            /* Copula 是, locative/prepositional verbs, and 没 */
            if (c0 == 0x662Fu || c0 == 0x5728u || c0 == 0x628Au ||
                c0 == 0x88ABu || c0 == 0x7ED9u || c0 == 0x5BF9u || c0 == 0x6CA1u)
                return 1u;
            return 2u;
        default:
            /* 1-char localizers/classifiers fallback */
            if (c0 == 0x4E0Au || c0 == 0x4E0Bu || c0 == 0x91CCu || c0 == 0x4E2Du || c0 == 0x5916u)
                return 0u;
            if (c0 == 0x4E0Du || c0 == 0x6CA1u || c0 == 0x5F88u || c0 == 0x90FDu || c0 == 0x4E5Fu || c0 == 0x5C31u)
                return 1u;
            return 2u;
        }
    }

    if (wlen == 2) {
        if (c0 == 0x4EC0u && c1 == 0x4E48u) /* 什么 -> 0 */
            return 0u;
        if (c0 == 0x56E0u && c1 == 0x4E3Au) /* 因为 -> 0 */
            return 0u;
        if (c0 == 0x4E0Du && c1 == 0x662Fu) /* 不是 -> 1 */
            return 1u;
    }

    switch (pos) {
    case ZH_POS_C:
        return 0u;
    case ZH_POS_R:
    case ZH_POS_D:
    case ZH_POS_P:
        return 1u;
    case ZH_POS_V:
        if (wlen == 2 && c0 == 0x53EFu && c1 == 0x4EE5u)
            return 0u;
        return 2u;
    default:
        return 2u;
    }
}

static bool is_literary_er(const zh_state *st, const uint32_t *w, size_t n)
{
    uint32_t p0 = n >= 2 ? zh_hanzi_simp(st, w[n - 2]) : 0;
    if (n >= 2 && zh_hanzi_simp(st, w[0]) == 0x513Fu)
        return true;
    return p0 == 0x5973u || p0 == 0x5A74u || p0 == 0x5E7Cu || p0 == 0x5B64u ||
           p0 == 0x5C11u || p0 == 0x80CEu || p0 == 0x4EA7u || p0 == 0x7537u ||
           p0 == 0x5065u || p0 == 0x9A84u || p0 == 0x5B59u;
}

/* Lexical exceptions to the normal right-strong pattern. Compare
   simplified scalars so the two scripts receive the same accents. */
static bool initial_stress(uint32_t a, uint32_t b)
{
    static const uint16_t words[][2] = {
        { 0x4E2D, 0x56FD }, /* 中国 */
        { 0x53EF, 0x4EE5 }, /* 可以 */
        { 0x8BBE, 0x7F6E }, /* 设置 */
        { 0x5E2E, 0x52A9 }, /* 帮助 */
        { 0x7535, 0x8111 }, /* 电脑 */
        { 0x7CFB, 0x7EDF }, /* 系统 */
        { 0x4F60, 0x597D }, /* 你好 */
        { 0x5DE5, 0x4F5C }, /* 工作 */
        { 0x65F6, 0x95F4 }, /* 时间 */
        { 0x6B22, 0x8FCE }, /* 欢迎 */
        { 0x7ED3, 0x679C }, /* 结果 */
        { 0x56DE, 0x8F66 }, /* 回车 */
        { 0x7EE7, 0x7EED }, /* 继续 */
        { 0x8001, 0x4EBA }, /* 老人 */
        { 0x611F, 0x8C22 }, /* 感谢 */
    };
    for (size_t i = 0; i < sizeof words / sizeof words[0]; i++)
        if (words[i][0] == a && words[i][1] == b)
            return true;
    return false;
}

static void assign_word_stress(zh_word *w, zh_pos_cat pos, bool initial)
{
    uint16_t non_zero[16];
    uint16_t nz = 0;

    for (uint16_t i = 0; i < w->nsyl; i++) {
        if (w->syl[i].tone == 0u || w->syl[i].stress == 0u) {
            w->syl[i].stress = 0u;
        } else if (nz < 16u) {
            non_zero[nz++] = i;
        }
    }
    if (nz == 0)
        return;
    if (nz == 1) {
        w->syl[non_zero[0]].stress = 1u;
        return;
    }
    if (nz == 2) {
        bool left_strong = initial || (pos == ZH_POS_P || pos == ZH_POS_T || pos == ZH_POS_R || pos == ZH_POS_D);
        w->syl[non_zero[0]].stress = left_strong ? 1u : 3u;
        w->syl[non_zero[1]].stress = left_strong ? 3u : 1u;
        return;
    }
    /* Alternating right-anchored pattern: ... 2-3-2-1 */
    w->syl[non_zero[nz - 1]].stress = 1u;
    w->syl[non_zero[nz - 2]].stress = 3u;
    for (int i = (int)nz - 3, step = 0; i >= 0; i--, step++)
        w->syl[non_zero[i]].stress = (step % 2 == 0) ? 2u : 3u;
}

int zh_emit_han_run(const zh_state *st, const zh_cp *cps, uint32_t ncp,
                    const uint8_t *raw_text, uint32_t raw_len,
                    zh_word_list *wl, bool *pend_p40,
                    const zh_cp *next_ctx)
{
    uint32_t i = 0;
    clarus_buf dict_tr = CLARUS_BUF_INIT;
    uint32_t word_orig_cp[64];
    zh_pos_cat word_pos[64];
    uint32_t nw_start = wl->n;

    (void)word_orig_cp;
    while (i < ncp) {
        /* 1. Pre-segmentation user `ext` dict check in original byte encoding */
        bool used_ext = false;
        if (st->env.dict != NULL && raw_text != NULL) {
            uint32_t maxl = ncp - i;
            if (maxl > ZH_MAX_LEX_CHARS) maxl = ZH_MAX_LEX_CHARS;
            for (uint32_t L = maxl; L >= 1; L--) {
                uint32_t boff = cps[i].byte_off;
                uint32_t bend = cps[i + L - 1u].byte_end;
                if (boff < bend && bend <= raw_len) {
                    clarus_buf_clear(&dict_tr);
                    if (st->env.dict(st->env.ctx, CLARUS_DICT_EXT, raw_text + boff, bend - boff, &dict_tr) == 1) {
                        zh_word *w = zh_wl_push(wl);
                        if (w == NULL) { clarus_buf_free(&dict_tr); return CLARUS_E_NOMEM; }
                        if (zh_parse_pinyin_list((const char *)dict_tr.p, dict_tr.len, true, w, wl->arena)) {
                            w->accent = 2u;
                            w->level = 2;
                            w->chars = bend;
                            w->chars_src = 0u;
                            if (*pend_p40) { w->pause_before_40 = true; *pend_p40 = false; }
                            for (uint16_t y = 0; y + 1 < w->nsyl; y++)
                                zh_apply_coda_assim(&w->syl[y], &w->syl[y + 1]);
                            assign_word_stress(w, ZH_POS_N, false);
                            i += L;
                            used_ext = true;
                            break;
                        }
                        wl->n--;
                    }
                }
            }
        }
        if (used_ext)
            continue;

        /* 2. A-不-A / V-一-V morphological merging */
        uint32_t c0 = zh_hanzi_simp(st, cps[i].cp);
        uint32_t wlen = 1;
        zh_pos_cat pos = ZH_POS_UNK;
        bool morph_a_not_a = false;
        bool morph_v_one_v = false;
        bool morph_aabb = false;
        bool morph_redup = false;

        if (i + 2 < ncp && c0 == zh_hanzi_simp(st, cps[i + 2].cp) && c0 != 0x662Fu) {
            uint32_t mid = zh_hanzi_simp(st, cps[i + 1].cp);
            if (mid == 0x4E0Du) { wlen = 3; morph_a_not_a = true; pos = ZH_POS_V; }
            else if (mid == 0x4E00u) { wlen = 3; morph_v_one_v = true; pos = ZH_POS_V; }
        }
        if (wlen == 1 && i + 3 < ncp &&
            c0 == zh_hanzi_simp(st, cps[i + 1].cp) &&
            zh_hanzi_simp(st, cps[i + 2].cp) == zh_hanzi_simp(st, cps[i + 3].cp)) {
            uint32_t pair[2] = { cps[i].cp, cps[i + 2].cp };
            int32_t sc_ab = 0;
            if (zh_lex_lookup(st, pair, 2, &sc_ab, &pos) > 0 && sc_ab >= 140) {
                wlen = 4;
                morph_aabb = true;
            }
        }

        if (wlen == 1) {
            /* 3. Greedy left-to-right longest match in Jieba `lex` */
            uint32_t maxl = ncp - i;
            if (maxl > ZH_MAX_LEX_CHARS) maxl = ZH_MAX_LEX_CHARS;
            uint32_t buf[ZH_MAX_LEX_CHARS];
            for (uint32_t k = 0; k < maxl; k++)
                buf[k] = cps[i + k].cp;
            for (uint32_t L = maxl; L >= 1; L--) {
                int32_t sc = 0;
                zh_pos_cat cand_pos = ZH_POS_UNK;
                if (zh_lex_lookup(st, buf, L, &sc, &cand_pos) > 0) {
                    if (L >= 2u && !lex_match_ok(st, cps, i, ncp, L, sc, cand_pos))
                        continue;
                    pos = cand_pos;
                    wlen = L;
                    break;
                }
            }
            if (wlen == 1 && i + 1 < ncp && c0 == zh_hanzi_simp(st, cps[i + 1].cp) &&
                (pos == ZH_POS_V || pos == ZH_POS_A || pos == ZH_POS_N || pos == ZH_POS_UNK)) {
                wlen = 2;
                morph_redup = true;
            }
        }

        uint32_t w_cps[ZH_MAX_LEX_CHARS];
        for (uint32_t k = 0; k < wlen; k++)
            w_cps[k] = cps[i + k].cp;

        /* Check if trailing 儿/兒 fuses via erhua */
        bool has_erhua = false;
        if (wlen >= 2 && zh_hanzi_simp(st, w_cps[wlen - 1]) == 0x513Fu && !is_literary_er(st, w_cps, wlen)) {
            has_erhua = true;
        } else if (i + wlen < ncp && zh_hanzi_simp(st, cps[i + wlen].cp) == 0x513Fu) {
            /* Standalone suffix 儿 after noun/word unless forming 儿X compound */
            uint32_t er_pair[2] = { cps[i + wlen].cp, (i + wlen + 1 < ncp) ? cps[i + wlen + 1].cp : 0 };
            zh_pos_cat er_pos = ZH_POS_UNK;
            if (i + wlen + 1 >= ncp || zh_lex_lookup(st, er_pair, 2, NULL, &er_pos) == 0) {
                if (wlen + 1 <= ZH_MAX_LEX_CHARS && !is_literary_er(st, w_cps, wlen)) {
                    w_cps[wlen] = cps[i + wlen].cp;
                    wlen++;
                    has_erhua = true;
                }
            }
        }

        zh_pos_cat prev_pos = (wl->n > nw_start && wl->n - 1u - nw_start < 64u)
                              ? word_pos[wl->n - 1u - nw_start] : ZH_POS_UNK;
        bool prev_was_digit = (i == 0 && wl->n > 0 && wl->w[wl->n - 1u].brk_pause_kind == 0u &&
                               wl->w[wl->n - 1u].nsyl > 0 && wl->w[wl->n - 1u].syl[0].lock_tone != 0u);

        zh_word *w = zh_wl_push(wl);
        if (w == NULL) { clarus_buf_free(&dict_tr); return CLARUS_E_NOMEM; }
        if (*pend_p40) { w->pause_before_40 = true; *pend_p40 = false; }
        w->chars = cps[i + wlen - 1u].byte_end;
        w->chars_src = 0u;
        w->accent = accent_for_word(st, w_cps, wlen, pos);
        w->level = (int8_t)w->accent;
        if (wl->n - 1u - nw_start < 64u)
            word_pos[wl->n - 1u - nw_start] = pos;

        uint32_t prev_cp = (i > 0) ? cps[i - 1u].cp : 0u;
        uint32_t next_cp = (i + wlen < ncp) ? cps[i + wlen].cp : (next_ctx ? next_ctx->cp : 0u);
        uint32_t emit_len = has_erhua ? wlen - 1u : wlen;

        for (uint32_t k = 0; k < emit_len; k++) {
            char py[24];
            int tone = 1;
            if (!lookup_hanzi_primary(st, w_cps[k], py, sizeof py, &tone)) {
                strcpy(py, "a");
                tone = 1;
            }
            int lex_tone = tone;
            if (!morph_a_not_a && !morph_v_one_v)
                disambiguate_char(st, w_cps, emit_len, k, pos, prev_pos, prev_was_digit,
                                  prev_cp, next_cp, py, sizeof py, &tone, &lex_tone);
            if ((morph_a_not_a || morph_v_one_v) && k == 1)
                tone = 0;
            if (wlen == 2 && k == 1 && zh_hanzi_simp(st, w_cps[0]) == zh_hanzi_simp(st, w_cps[1]) &&
                (morph_redup || pos == ZH_POS_V || pos == ZH_POS_A || pos == ZH_POS_N ||
                 (pos == ZH_POS_NR && zh_hanzi_simp(st, w_cps[0]) == 0x8C22u)))
                tone = 0;

            zh_syl sy;
            if (!zh_pinyin_to_syl_ex(py, strlen(py), tone, lex_tone, false, &sy)) {
                zh_pinyin_to_syl_ex("a", 1, tone, lex_tone, false, &sy);
            }
            sy.is_yi = (w_cps[k] == 0x4E00u) ? 1u : 0u;
            sy.is_bu = (w_cps[k] == 0x4E0Du) ? 1u : 0u;
            /* Keep T1 on calendar 一月 and ordinal/compound 第/初/十 + 一 */
            if (sy.is_yi && wlen == 2 && k == 0 && pos == ZH_POS_T &&
                zh_hanzi_simp(st, w_cps[1]) == 0x6708u)
                sy.lock_tone = 1u;
            if (sy.is_yi && k > 0) {
                uint32_t pk = zh_hanzi_simp(st, w_cps[k - 1u]);
                if (pk == 0x7B2Cu || pk == 0x521Du || pk == 0x5341u)
                    sy.lock_tone = 1u;
            }
            if (zh_word_add_syl(wl, w, &sy) == NULL) { clarus_buf_free(&dict_tr); return CLARUS_E_NOMEM; }
        }

        if (has_erhua && w->nsyl > 0)
            zh_syl_apply_erhua(&w->syl[w->nsyl - 1u]);
        if (morph_aabb && w->nsyl == 4) {
            w->syl[0].stress = 1u; w->syl[1].stress = 1u;
            w->syl[2].stress = 1u; w->syl[3].stress = 1u;
        }
        /* Post-verbal 过 (40gwo) when 1-char particle after verb/adj word */
        if (wlen == 1 && (zh_hanzi_simp(st, w_cps[0]) == 0x8FC7u) && wl->n >= 2) {
            if (prev_pos == ZH_POS_V || prev_pos == ZH_POS_A) {
                w->syl[0].tone = 4u;
                w->syl[0].stress = 0u;
                w->accent = 1u;
                w->level = 1;
            }
        }

        for (uint16_t y = 0; y + 1 < w->nsyl; y++)
            zh_apply_coda_assim(&w->syl[y], &w->syl[y + 1]);
        assign_word_stress(w, pos, wlen == 2 && initial_stress(c0, zh_hanzi_simp(st, w_cps[1])));

        /* Neutral copula 是 keeps syllable stress 1; 不是 gets 23bu.01SR; standalone & post-verbal pronouns */
        for (uint16_t s = 0; s < w->nsyl && s < emit_len; s++) {
            if (zh_hanzi_simp(st, w_cps[s]) == 0x662Fu && w->syl[s].tone == 0u)
                w->syl[s].stress = 1u;
        }
        if (wlen == 2 && w->nsyl == 2 &&
            zh_hanzi_simp(st, w_cps[0]) == 0x4E0Du && zh_hanzi_simp(st, w_cps[1]) == 0x662Fu) {
            w->syl[0].stress = 3u;
            w->syl[1].stress = 1u;
        }
        if ((prev_pos == ZH_POS_V || prev_pos == ZH_POS_UL) && wl->n > nw_start + 1u &&
            zh_hanzi_simp(st, next_cp) != 0x7684u) {
            uint32_t sc0 = zh_hanzi_simp(st, w_cps[0]);
            bool is_pers_pro = (sc0 == 0x6211u || sc0 == 0x4F60u || sc0 == 0x4ED6u || sc0 == 0x5979u || sc0 == 0x5B83u) &&
                               (wlen == 1 || (wlen == 2 && zh_hanzi_simp(st, w_cps[1]) == 0x4EECu));
            if (is_pers_pro) {
                w->accent = 0u;
                w->level = 0;
            }
        }
        if (wlen == 1 && w->nsyl == 1) {
            uint32_t sc = zh_hanzi_simp(st, w_cps[0]);
            if (sc == 0x662Fu || sc == 0x4E2Au) {
                w->accent = (w->syl[0].tone == 0u && sc == 0x4E2Au) ? 0u : 1u;
                w->level = (int8_t)w->accent;
            } else if (sc == 0x4E0Au || sc == 0x91CCu) {
                w->accent = (w->syl[0].tone == 0u) ? 0u : 2u;
                w->level = (int8_t)w->accent;
            }
        }
        i += wlen;
    }

    clarus_buf_free(&dict_tr);
    return 0;
}

void zh_postprocess_words(const zh_state *st, zh_word_list *wl,
                          const uint32_t *orig_cps, uint32_t norig,
                          const zh_pos_cat *word_pos)
{
    (void)st; (void)orig_cps; (void)norig; (void)word_pos;
    /* Stretch-level yi/bu sandhi, clause-final object pronoun `0`, and `a` liaison */
    for (uint32_t w = 0; w < wl->n; w++) {
        zh_word *cur = &wl->w[w];
        bool has_pause_after = cur->brk_pause_kind != 0u || cur->after[0] != '\0';
        zh_syl *next_sy = (!has_pause_after && w + 1u < wl->n && wl->w[w + 1u].nsyl > 0)
                          ? &wl->w[w + 1u].syl[0] : NULL;

        for (uint16_t s = 0; s < cur->nsyl; s++) {
            zh_syl *sy = &cur->syl[s];
            zh_syl *fol = (s + 1u < cur->nsyl) ? &cur->syl[s + 1u] : next_sy;

            /* 一 (U+4E00) -> yi2 before T4, yi4 before T1/2/3 when not locked/ordinal/final/V-yi-V */
            if (sy->is_yi && !sy->lock_tone && sy->tone == 1u) {
                const zh_syl *prev_ord = (s > 0) ? &cur->syl[s - 1u]
                                                 : (w > 0 && wl->w[w - 1u].nsyl > 0
                                                    ? &wl->w[w - 1u].syl[wl->w[w - 1u].nsyl - 1u]
                                                    : NULL);
                bool is_ord = (prev_ord != NULL && prev_ord->nph == 2 &&
                               prev_ord->ph[0] == 'd' && prev_ord->ph[1] == 'i');
                bool prev_shi_wan_wei = (s > 0 && cur->nsyl == 2 && sy->tone == 1u); /* 万一/唯一/十一 */
                if (!is_ord && !prev_shi_wan_wei && fol != NULL && fol->tone >= 1u && fol->tone <= 4u)
                    sy->tone = (fol->tone == 4u) ? 2u : 4u;
            }
            /* 不 (U+4E0D) -> bu2 before T4 (or neutral copula 是 whose lex_tone is 4) */
            if (sy->is_bu && !sy->lock_tone && sy->tone == 4u) {
                if (fol != NULL && (fol->tone == 4u ||
                                    (fol->nph == 2 && fol->ph[0] == 'S' && fol->ph[1] == 'R' && fol->lex_tone == 4u)))
                    sy->tone = 2u;
            }
        }

        /* Sentence/phrase-final object pronoun `0 (wo3/ni3/ta1) when immediately after non-`0 word */
        if (cur->nsyl == 1 && has_pause_after && w > 0 && cur->accent == 1u && cur->syl[0].tone != 0u) {
            const zh_syl *sy = &cur->syl[0];
            bool is_pro1 = (sy->nph == 2 && ((sy->ph[0] == 'w' && sy->ph[1] == 'o' && sy->tone == 3u) ||
                                             (sy->ph[0] == 'n' && sy->ph[1] == 'i' && sy->tone == 3u) ||
                                             (sy->ph[0] == 't' && sy->ph[1] == 'a' && sy->tone == 1u)));
            if (is_pro1) {
                cur->accent = 0u;
                cur->level = 0;
            }
        }

        /* `啊` sentence-final liaison (chao-1968) */
        if (cur->nsyl == 1 && cur->syl[0].nph == 1 && cur->syl[0].ph[0] == 'a' && cur->syl[0].tone == 0u &&
            w > 0 && wl->w[w - 1u].nsyl > 0 && !wl->w[w - 1u].brk_pause_kind) {
            const zh_syl *prev = &wl->w[w - 1u].syl[wl->w[w - 1u].nsyl - 1u];
            char lc = prev->nph > 0 ? prev->ph[prev->nph - 1u] : 0;
            if (lc == 'n') {
                cur->syl[0].ph[0] = 'n'; cur->syl[0].ph[1] = 'a'; cur->syl[0].nph = 2;
            } else if (lc == 'u' || lc == 'W' || lc == 'O') {
                cur->syl[0].ph[0] = 'w'; cur->syl[0].ph[1] = 'a'; cur->syl[0].nph = 2;
            } else if (lc != 'G' && lc != 'r') {
                cur->syl[0].ph[0] = 'y'; cur->syl[0].ph[1] = 'a'; cur->syl[0].nph = 2;
            }
        }
    }
}
