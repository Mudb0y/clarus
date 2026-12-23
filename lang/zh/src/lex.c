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
    char u8[4 * ZH_MAX_LEX_CHARS] = { 0 };
    size_t ulen = 0;
    int row;

    if (st->tab.lex == NULL || ncp == 0 || ncp > ZH_MAX_LEX_CHARS)
        return 0;

    for (size_t i = 0; i < ncp; i++)
        ulen += zh_utf8_encode(cps[i], u8 + ulen);
    row = clarus_pk_table_find(st->tab.lex, st->tab.lex_sz, (const uint8_t *)u8, ulen);
    if (row < 0) {
        /* Try simplified variant form (Traditional -> Simplified) */
        ulen = 0;
        bool changed = false;
        for (size_t i = 0; i < ncp; i++) {
            uint32_t sc = zh_hanzi_simp(st, cps[i]);
            if (sc != cps[i])
                changed = true;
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

/* All cues here are single BMP characters. Match the full input
   code point so a supplementary character cannot alias a cue. */
static bool in_group(uint32_t cp, const uint16_t *group)
{
    while (*group)
        if (cp == *group++)
            return true;
    return false;
}

static bool is_num_han_cp(uint32_t cp)
{
    return in_group(cp, u"一两二三四五六七八九十百千万亿零〇");
}

static bool is_num_unit_cp(uint32_t cp)
{
    return in_group(cp, u"十百千万亿半些分成倍");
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
        if (c0 == u'是' && c1 == u'不' && c2 == u'是') /* 是不是 -> 是 + 不是 */
            return false;
        if (c0 == u'是' && c1 == u'因' && c2 == u'为') /* 是因为 -> 是 + 因为 */
            return false;
    }

    if (L == 2u) {
        uint32_t raw1 = cps[i + 1u].cp;
        uint32_t c0 = zh_hanzi_simp(st, cps[i].cp);
        uint32_t c1 = zh_hanzi_simp(st, raw1);

        if (pos == ZH_POS_M && (is_num_han_cp(c0) || in_group(c0, u"几半")) && !is_num_unit_cp(c1))
            return false;

        if (c1 == u'了' && !in_group(c0, u"为除不得罢算完明"))
            return false;

        if (in_group(raw1, u"着著") && pos == ZH_POS_V &&
            !in_group(c0, u"睡执沉显名土原作"))
            return false;

        if (c1 == u'的' && !in_group(c0, u"目确真") &&
            pos != ZH_POS_N && pos != ZH_POS_A && pos != ZH_POS_D)
            return false;

        if (c0 == u'不' && pos == ZH_POS_V &&
            !in_group(c1, u"是能会要必得了用行错"))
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

static bool word_contains(const zh_state *st, const uint32_t *w, size_t n, const uint16_t *group)
{
    for (size_t i = 0; i < n; i++)
        if (in_group(zh_hanzi_simp(st, w[i]), group))
            return true;
    return false;
}

/* A compound can change a reading through an adjacent character or
   through another character anywhere in the word. Word boundaries do
   not hide a preceding or following character. */
static const char *compound_reading(const zh_state *st, const uint32_t *w, size_t n, size_t i,
                                    uint32_t cp, uint32_t before, uint32_t after, bool *soft)
{
    enum cue_position {
        IN_WORD, AFTER, BEFORE, INITIAL_BEFORE, FINAL_AFTER, SOFT_AFTER, ORIGINAL, ORIGINAL_IN_WORD
    };
    static const struct {
        uint16_t cp;
        uint8_t where;
        char reading[7];
        uint16_t group[11];
    } rules[] = {
        { u'行', AFTER,            "hang2",  u"同外内" },
        { u'行', IN_WORD,          "hang2",  u"银业列排" },
        { u'都', AFTER,            "du1",    u"成" },
        { u'都', IN_WORD,          "du1",    u"首市古京城" },
        { u'乐', IN_WORD,          "yue4",   u"音器队团章声奏" },
        { u'重', INITIAL_BEFORE,   "chong2", u"复新叠逢申温现演整" },
        { u'觉', AFTER,            "jiao4",  u"睡午懒一" },
        /* Historical match U+9ACF (髏). The old comment referred to U+9AEE (髮). */
        { u'髏', ORIGINAL,         "fa4",    u"" },
        { u'发', FINAL_AFTER,      "fa4",    u"头理毛白黑短" },
        { u'好', AFTER,            "hao4",   u"爱喜嗜" },
        { u'好', BEFORE,           "hao4",   u"奇学胜客" },
        { u'为', SOFT_AFTER,       "wei2",   u"因" },
        { u'为', IN_WORD,          "wei2",   u"成作认以行止难" },
        { u'还', AFTER,            "huan2",  u"归退偿返" },
        { u'还', BEFORE,           "huan2",  u"钱书手击原" },
        { u'只', ORIGINAL_IN_WORD, "zhi1",   u"船身" },
        { u'看', INITIAL_BEFORE,   "kan1",   u"守门护管家" },
        { u'调', INITIAL_BEFORE,   "tiao2",  u"整节剂味和解大小高低" }
    };
    for (size_t j = 0; j < sizeof rules / sizeof rules[0]; j++) {
        unsigned where = rules[j].where;
        bool original = where == ORIGINAL || where == ORIGINAL_IN_WORD;
        if (rules[j].cp != (original ? w[i] : cp))
            continue;
        const uint16_t *group = rules[j].group;
        if (where == ORIGINAL)
            return rules[j].reading;
        if (where == IN_WORD || where == ORIGINAL_IN_WORD) {
            if (word_contains(st, w, n, group))
                return rules[j].reading;
            continue;
        }
        if ((where == INITIAL_BEFORE && i) || (where == FINAL_AFTER && i != n - 1))
            continue;
        bool follows = where == AFTER || where == FINAL_AFTER || where == SOFT_AFTER;
        uint32_t other = follows ? before : after;
        if (in_group(other, group)) {
            *soft = where == SOFT_AFTER;
            return rules[j].reading;
        }
    }
    return NULL;
}

/* A context can select a spelling in dictionary notation (e.g. di4),
   protect the primary reading, or leave neutralization to the ordinary
   two-syllable rule. Soft syllables keep their lexical tone for sandhi. */
static const char keep_primary[] = "";

static const char *context_reading(const zh_state *st, const uint32_t *w, size_t wlen, size_t idx,
                                   uint32_t cp, zh_pos_cat pos, zh_pos_cat prev_pos, bool prev_was_digit,
                                   uint32_t prev_cp, uint32_t next_cp, bool *soft)
{
    uint32_t raw = w[idx];
    uint32_t before = zh_hanzi_simp(st, idx ? w[idx - 1] : prev_cp);
    uint32_t after = zh_hanzi_simp(st, idx + 1 < wlen ? w[idx + 1] : next_cp);
    bool compound = wlen >= 2;
    bool final = compound && idx == wlen - 1;

    /* Some traditional spellings have a different primary reading. */
    if (raw == u'妳')
        return "ni3";
    if (raw == u'徵' && compound)
        return "zheng1";
    if (raw == u'著') {
        if (!compound)
            return prev_cp && !zh_is_ascii_digit(prev_cp) ? "zhe0" : keep_primary;
        if (word_contains(st, w, wlen, u"急火凉迷睡"))
            return "zhao2";
        if (word_contains(st, w, wlen, u"重手想"))
            return "zhuo2";
        return keep_primary;
    }

    /* Particles and their lexical readings in compounds. */
    if (cp == u'的') {
        if (compound && word_contains(st, w, wlen, u"目"))
            return "di4";
        if (compound && word_contains(st, w, wlen, u"确"))
            return "di2";
        return "de0";
    }
    if (cp == u'地') {
        bool place = compound ? pos != ZH_POS_UV && pos != ZH_POS_D : in_group(after, u"上下里方点区球面");
        return place ? "di4" : "de0";
    }
    if (cp == u'得')
        return compound && (!idx || in_group(before, u"获取赢可")) ? "de2" : "de0";
    if (cp == u'了')
        return compound && !in_group(before, u"为除") ? "liao3" : "le0";
    if (raw == u'着') {
        if (compound && word_contains(st, w, wlen, u"急火凉迷睡找点"))
            return "zhao2";
        if (compound && word_contains(st, w, wlen, u"重手想装沉执穿显"))
            return "zhuo2";
        return "zhe0";
    }

    /* Keep citation tones in isolation. Neutralize the copula and
       classifier only in connected speech. */
    if (!compound && !prev_cp && !prev_was_digit && !zh_is_han(next_cp) && in_group(cp, u"是个"))
        return cp == u'是' ? "shi4" : "ge4";
    if (cp == u'更' && !idx && in_group(after, u"改新换"))
        return "geng1";
    if (cp == u'是' && (!compound || (wlen == 2 && idx == 1 && before == u'不'))) {
        *soft = true;
        return "shi4";
    }

    /* Locative suffixes 上 and 里 attach to similar nominal phrases. */
    if (cp == u'上' || cp == u'里') {
        bool nominal = prev_pos == ZH_POS_N || prev_pos == ZH_POS_NR || prev_pos == ZH_POS_NS ||
                       prev_pos == ZH_POS_F || prev_pos == ZH_POS_R;
        if (cp == u'上') {
            if ((!compound && (nominal || prev_pos == ZH_POS_Q)) ||
                (final && !in_group(before, u"以马无") &&
                 (pos == ZH_POS_F || pos == ZH_POS_T || in_group(before, u"地树街晚早桌床脸身头心楼墙纸网实际论本")))) {
                *soft = true;
                return "shang4";
            }
        } else {
            if (final && before == u'这')
                return keep_primary;
            if ((!compound && nominal) ||
                (final && (pos == ZH_POS_F || pos == ZH_POS_N || pos == ZH_POS_R) &&
                 !in_group(before, u"公英华海卡"))) {
                *soft = true;
                return "li3";
            }
        }
    }
    if (cp == u'个') {
        if (final && before == u'这')
            return keep_primary;
        if ((!compound && prev_pos != ZH_POS_M && !prev_was_digit &&
             !is_num_han_cp(before) && !zh_is_ascii_digit(prev_cp)) ||
            (final && pos != ZH_POS_M && in_group(before, u"那哪几半整毟"))) {
            *soft = true;
            return "ge4";
        }
    }
    if (cp == u'甚' && after == u'么')
        return "shen2";
    if (cp == u'谁')
        return "shei2";

    /* Neutral suffixes and their full-tone exceptions. */
    if (final) {
        if (cp == u'么')
            return "me0";
        if (cp == u'们')
            return "men0";
        if (cp == u'头' && !in_group(before, u"火年白") &&
            (pos == ZH_POS_N || pos == ZH_POS_F || in_group(before, u"里外前后上下石木骨开")))
            return "tou0";
        if (cp == u'边' && (pos == ZH_POS_F || in_group(before, u"左右前后里外旁上下这那")))
            return "bian0";
        if (cp == u'子' && (pos == ZH_POS_N || pos == ZH_POS_F || pos == ZH_POS_R) &&
            !in_group(before, u"电原分光离量粒棋王君老孔"))
            return "zi0";
    }

    /* High-frequency compound polyphones. Cues can be adjacent or
       anywhere in the same word. */
    if (cp == u'长') {
        if (compound && (in_group(before, u"成生增") || word_contains(st, w, wlen, u"大校部市局家年兄")))
            return "zhang3";
        if (compound || pos == ZH_POS_A || pos == ZH_POS_D || in_group(before, u"很不太伸延擅"))
            return "chang2";
    }
    if (compound) {
        const char *match = compound_reading(st, w, wlen, idx, cp, before, after, soft);
        if (match)
            return match;
        if (cp == u'弹' && (!idx ? !in_group(after, u"药丸头") : in_group(before, u"反动")))
            return "tan2";
    } else if (raw == u'髏') {
        return "fa4";
    }
    if (cp == u'咳' && (compound || after == u'嗽'))
        return "ke2";
    if (cp == u'大' && wlen == 2 && !idx && after == u'夫')
        return "dai4";
    return NULL;
}

static void disambiguate_char(const zh_state *st, const uint32_t *w, size_t wlen, size_t idx,
                              zh_pos_cat pos, zh_pos_cat prev_pos, bool prev_was_digit,
                              uint32_t prev_cp, uint32_t next_cp,
                              char *py, size_t py_cap, int *tone, int *lex_tone_out)
{
    uint32_t raw_cp = w[idx];
    uint32_t cp = zh_hanzi_simp(st, raw_cp);
    bool soft = false;
    const char *reading = context_reading(st, w, wlen, idx, cp, pos, prev_pos, prev_was_digit,
                                          prev_cp, next_cp, &soft);
    *lex_tone_out = *tone;
    if (reading == keep_primary)
        return;
    if (reading) {
        size_t len = strlen(reading) - 1;
        if (len < py_cap) {
            memcpy(py, reading, len);
            py[len] = '\0';
            *lex_tone_out = reading[len] - '0';
            *tone = soft ? 0 : *lex_tone_out;
        }
        return;
    }

    /* Open-data Unihan kHanyuPinlu neutral-tone rule on second syllable of 2-char lexical words */
    if (wlen == 2 && idx == 1 && *tone != 0 &&
        pos != ZH_POS_IDIOM && pos != ZH_POS_M && pos != ZH_POS_NR && pos != ZH_POS_NS &&
        /* Full lexical tones in 设置, 音量, 用户, 服务 and 感谢. */
        raw_cp != u'著' && !in_group(cp, u"置量户务谢地了得过儿弟乎晨方曾") &&
        !(cp == u'亮' && pos == ZH_POS_V)) {
        if (lookup_hanzi_t0_pct(st, raw_cp, py) >= 20)
            *tone = 0;
    }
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
            return in_group(c0, u"个些") ? 0u : 1u;
        case ZH_POS_UJ:
        case ZH_POS_Y:
            return 2u;
        case ZH_POS_V:
            /* Copula 是, locative/prepositional verbs, and 没 */
            if (in_group(c0, u"是在把被给对没"))
                return 1u;
            return 2u;
        default:
            /* 1-char localizers/classifiers fallback */
            if (in_group(c0, u"上下里中外"))
                return 0u;
            if (in_group(c0, u"不没很都也就"))
                return 1u;
            return 2u;
        }
    }

    if (wlen == 2) {
        if (c0 == u'什' && c1 == u'么') /* 什么 -> 0 */
            return 0u;
        if (c0 == u'因' && c1 == u'为') /* 因为 -> 0 */
            return 0u;
        if (c0 == u'不' && c1 == u'是') /* 不是 -> 1 */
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
        if (wlen == 2 && c0 == u'可' && c1 == u'以')
            return 0u;
        return 2u;
    default:
        return 2u;
    }
}

static bool is_literary_er(const zh_state *st, const uint32_t *w, size_t n)
{
    uint32_t p0 = n >= 2 ? zh_hanzi_simp(st, w[n - 2]) : 0;
    if (n >= 2 && zh_hanzi_simp(st, w[0]) == u'儿')
        return true;
    return in_group(p0, u"女婴幼孤少胎产男健骄孙");
}

/* Lexical exceptions to the normal right-strong pattern. Compare
   simplified scalars so the two scripts receive the same accents. */
static bool initial_stress(uint32_t a, uint32_t b)
{
    static const uint16_t words[][3] = {
        u"中国", u"可以", u"设置", u"帮助", u"电脑",
        u"系统", u"你好", u"工作", u"时间", u"欢迎",
        u"结果", u"回车", u"继续", u"老人", u"感谢"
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

        if (i + 2 < ncp && c0 == zh_hanzi_simp(st, cps[i + 2].cp) && c0 != u'是') {
            uint32_t mid = zh_hanzi_simp(st, cps[i + 1].cp);
            if (mid == u'不') { wlen = 3; morph_a_not_a = true; pos = ZH_POS_V; }
            else if (mid == u'一') { wlen = 3; morph_v_one_v = true; pos = ZH_POS_V; }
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
        if (wlen >= 2 && zh_hanzi_simp(st, w_cps[wlen - 1]) == u'儿' && !is_literary_er(st, w_cps, wlen)) {
            has_erhua = true;
        } else if (i + wlen < ncp && zh_hanzi_simp(st, cps[i + wlen].cp) == u'儿') {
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
                 (pos == ZH_POS_NR && zh_hanzi_simp(st, w_cps[0]) == u'谢')))
                tone = 0;

            zh_syl sy;
            if (!zh_pinyin_to_syl_ex(py, strlen(py), tone, lex_tone, false, &sy)) {
                zh_pinyin_to_syl_ex("a", 1, tone, lex_tone, false, &sy);
            }
            sy.is_yi = (w_cps[k] == u'一') ? 1u : 0u;
            sy.is_bu = (w_cps[k] == u'不') ? 1u : 0u;
            /* Keep T1 on calendar 一月 and ordinal/compound 第/初/十 + 一 */
            if (sy.is_yi && wlen == 2 && k == 0 && pos == ZH_POS_T &&
                zh_hanzi_simp(st, w_cps[1]) == u'月')
                sy.lock_tone = 1u;
            if (sy.is_yi && k > 0) {
                uint32_t pk = zh_hanzi_simp(st, w_cps[k - 1u]);
                if (in_group(pk, u"第初十"))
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
        if (wlen == 1 && (zh_hanzi_simp(st, w_cps[0]) == u'过') && wl->n >= 2) {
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
            if (zh_hanzi_simp(st, w_cps[s]) == u'是' && w->syl[s].tone == 0u)
                w->syl[s].stress = 1u;
        }
        if (wlen == 2 && w->nsyl == 2 &&
            zh_hanzi_simp(st, w_cps[0]) == u'不' && zh_hanzi_simp(st, w_cps[1]) == u'是') {
            w->syl[0].stress = 3u;
            w->syl[1].stress = 1u;
        }
        if ((prev_pos == ZH_POS_V || prev_pos == ZH_POS_UL) && wl->n > nw_start + 1u &&
            zh_hanzi_simp(st, next_cp) != u'的') {
            uint32_t sc0 = zh_hanzi_simp(st, w_cps[0]);
            bool is_pers_pro = in_group(sc0, u"我你他她它") &&
                               (wlen == 1 || (wlen == 2 && zh_hanzi_simp(st, w_cps[1]) == u'们'));
            if (is_pers_pro) {
                w->accent = 0u;
                w->level = 0;
            }
        }
        if (wlen == 1 && w->nsyl == 1) {
            uint32_t sc = zh_hanzi_simp(st, w_cps[0]);
            if (in_group(sc, u"是个")) {
                w->accent = (w->syl[0].tone == 0u && sc == u'个') ? 0u : 1u;
                w->level = (int8_t)w->accent;
            } else if (in_group(sc, u"上里")) {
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
