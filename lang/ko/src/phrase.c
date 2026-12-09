/*
 * lang/ko/src/phrase.c -- Korean word prosodic classification and stretch phrase assignment.
 *
 * Assigns w_accent, w_type, p_type, p_nuclear, p_phrase, p_boundary, p_break, and
 * 30/110/250/600 ms boundary pauses.
 */
#include <string.h>

#include "ko.h"

static bool ends_with_utf8(const uint32_t *cps, size_t n, const char *utf8)
{
    const uint8_t *p = (const uint8_t *)utf8;
    size_t ulen = strlen(utf8), pos = 0;
    uint32_t suf[8];
    size_t slen = 0;

    while (pos < ulen && slen < 8)
        suf[slen++] = ko_utf8_next(p, ulen, &pos);
    if (slen == 0 || n < slen)
        return false;
    for (size_t i = 0; i < slen; i++) {
        if (cps[n - slen + i] != suf[i])
            return false;
    }
    return true;
}

static bool equals_utf8(const uint32_t *cps, size_t n, const char *utf8)
{
    const uint8_t *p = (const uint8_t *)utf8;
    size_t ulen = strlen(utf8), pos = 0, idx = 0;

    while (pos < ulen) {
        uint32_t c = ko_utf8_next(p, ulen, &pos);
        if (idx >= n || cps[idx] != c)
            return false;
        idx++;
    }
    return idx == n;
}

void ko_phrase_classify_word(const uint32_t *word_cps, size_t wn, ko_word_buf *w)
{
    static const char *const ADV_WORDS[] = {
        "참", "매우", "아주", "어제", "열심히", "빨리", "못", "너무", "정말", "진짜",
        "항상", "자주", "이미", "아직", "벌써", "다시", "함께", "같이", "혼자", "방금",
        "내일", "모레", "꼭", "많이", "조금", "더"
    };
    static const char *const ADV_ENDINGS[] = {
        "에서", "에게", "한테", "보다", "처럼", "까지", "부터", "으로", "하고",
        "위해", "대해", "관해", "통해",
        "에", "께", "로", "과", "와",
        "이고", "아서", "어서", "여서", "와서", "으면", "지만", "는데", "니까", "려고", "다가",
        "고", "지", "게", "서", "면"
    };
    static const char *const NON_TOPIC_EUN[] = {
        "작은", "좋은", "많은", "같은", "높은", "넓은", "붉은", "맑은", "젊은", "검은",
        "오랜", "모든", "어떤", "무슨", "어느", "짧은", "깊은", "넓은", "낮은"
    };
    static const char *const COMMA_PRONOUNS[] = {
        "그녀", "자기", "뭐"
    };

    if (wn == 0)
        return;

    for (size_t i = 0; i < sizeof COMMA_PRONOUNS / sizeof COMMA_PRONOUNS[0]; i++) {
        if (equals_utf8(word_cps, wn, COMMA_PRONOUNS[i])) {
            w->obj_comma = 1;
            return;
        }
    }

    /* Object particles -을 / -를 set w_type=comma(4), except plural -들을 and -었/았/겠-을 / verb -을. */
    if (wn >= 2 && word_cps[wn - 1] == 0xB97Cu /* 를 */) {
        w->obj_comma = 1;
        return;
    }
    if (wn >= 2 && word_cps[wn - 1] == 0xC744u /* 을 */) {
        uint32_t prev = word_cps[wn - 2];
        bool is_adn = (prev == 0xB4E4u /* 들 */ || prev == 0xC5C8u /* 었 */ ||
                       prev == 0xC558u /* 았 */ || prev == 0xACA0u /* 겠 */ ||
                       equals_utf8(word_cps, wn, "찾을") || equals_utf8(word_cps, wn, "먹을"));
        if (!is_adn) {
            w->obj_comma = 1;
            return;
        }
    }

    /* Topic marker -은 triggers 30 ms boundary pause (except adjective adnominals). */
    if (wn >= 2 && word_cps[wn - 1] == 0xC740u /* 은 */) {
        bool excl = false;
        for (size_t i = 0; i < sizeof NON_TOPIC_EUN / sizeof NON_TOPIC_EUN[0]; i++) {
            if (equals_utf8(word_cps, wn, NON_TOPIC_EUN[i])) {
                excl = true;
                break;
            }
        }
        if (!excl) {
            w->adv_pause = 1;
            return;
        }
    }

    /* Topic marker -는 triggers 30 ms boundary pause when word has >= 3 syllables (not 나는/너는/그는). */
    if (wn >= 3 && word_cps[wn - 1] == 0xB294u /* 는 */) {
        w->adv_pause = 1;
        return;
    }

    for (size_t i = 0; i < sizeof ADV_WORDS / sizeof ADV_WORDS[0]; i++) {
        if (equals_utf8(word_cps, wn, ADV_WORDS[i])) {
            w->adv_pause = 1;
            return;
        }
    }

    if (wn >= 2) {
        for (size_t i = 0; i < sizeof ADV_ENDINGS / sizeof ADV_ENDINGS[0]; i++) {
            if (ends_with_utf8(word_cps, wn, ADV_ENDINGS[i])) {
                w->adv_pause = 1;
                return;
            }
        }
    }
}

void ko_phrase_assign_stretch(const ko_tables *tb, clarus_stretch *s, const ko_word_buf *wb,
                              bool ended, uint8_t close_bk, const char *close_mark, bool close_ellipsis)
{
    /* Each Korean word forms one prosodic phrase entry (s->phrase) matching Accentual Phrase layout.
       Already created phrase indices word[w].phrase == w when words are emitted one phrase per word,
       or finish phrase properties uniformly over phrase[0..s->nphrase). */
    (void)ended;

    for (uint32_t wi = 0; wi < s->nword; wi++) {
        clarus_word *W = &s->word[wi];
        const ko_word_buf *B = &wb[wi];
        bool is_last_word = (wi + 1 == s->nword);
        uint32_t pi = W->phrase;
        clarus_phrase *P = (pi < s->nphrase) ? &s->phrase[pi] : NULL;

        W->accent = (B->accent_override >= 0) ? B->accent_override : (int16_t)tb->wa_nuclear;
        W->step = (int16_t)tb->ws_none;
        W->emph = (int16_t)tb->we_none;
        W->brk  = (int16_t)tb->wb_none;
        W->level = B->level;

        if (P == NULL)
            continue;

        if (is_last_word) {
            bool q  = close_mark[0] == '?';
            bool qq = q && close_mark[1] == '?';
            bool ex = close_mark[0] == '!';
            bool exx = ex && close_mark[1] == '!';
            bool semi = (close_bk == CLARUS_BK_SEMICOLON);
            bool comma = (close_bk == CLARUS_BK_COMMA);

            if (qq) {
                W->type = (int16_t)tb->wt_rise;
                P->type = (int16_t)tb->pt_qq;
                P->nuclear = (int16_t)tb->pn_q;
                P->tone = (int16_t)tb->pp_high;
                P->boundary = (int16_t)tb->pb_rising;
                P->brk = (int16_t)tb->pk_sentence;
            } else if (q) {
                W->type = (int16_t)tb->wt_rise;
                P->type = (int16_t)tb->pt_q;
                P->nuclear = (int16_t)tb->pn_q;
                P->tone = (int16_t)tb->pp_high;
                P->boundary = (int16_t)tb->pb_rising;
                P->brk = (int16_t)tb->pk_sentence;
            } else if (exx) {
                W->type = (int16_t)tb->wt_fall;
                P->type = (int16_t)tb->pt_exx;
                P->nuclear = (int16_t)tb->pn_ex;
                P->tone = (int16_t)tb->pp_low;
                P->boundary = (int16_t)tb->pb_low;
                P->brk = (int16_t)tb->pk_sentence;
            } else if (ex) {
                W->type = (int16_t)tb->wt_fall;
                P->type = (int16_t)tb->pt_ex;
                P->nuclear = (int16_t)tb->pn_ex;
                P->tone = (int16_t)tb->pp_low;
                P->boundary = (int16_t)tb->pb_low;
                P->brk = (int16_t)tb->pk_sentence;
            } else if (semi) {
                W->type = (int16_t)tb->wt_comma;
                P->type = (int16_t)tb->pt_semi;
                P->nuclear = (int16_t)tb->pn_comma;
                P->tone = (int16_t)tb->pp_low;
                P->boundary = (int16_t)tb->pb_low;
                P->brk = (int16_t)tb->pk_phrase;
            } else if (comma) {
                W->type = (int16_t)tb->wt_comma;
                P->type = (int16_t)tb->pt_comma;
                P->nuclear = (int16_t)tb->pn_comma;
                P->tone = (int16_t)tb->pp_low;
                P->boundary = (int16_t)(close_ellipsis ? tb->pb_rising : tb->pb_low);
                P->brk = (int16_t)tb->pk_phrase;
            } else {
                W->type = (int16_t)tb->wt_final;
                P->type = (int16_t)tb->pt_stmt;
                P->nuclear = (int16_t)tb->pn_stmt;
                P->tone = (int16_t)tb->pp_low;
                P->boundary = (int16_t)tb->pb_low;
                P->brk = (int16_t)tb->pk_sentence;
            }
        } else if (B->punct_bk == CLARUS_BK_COMMA) {
            W->type = (int16_t)tb->wt_comma;
            P->type = (int16_t)tb->pt_comma;
            P->nuclear = (int16_t)tb->pn_comma;
            P->tone = (int16_t)tb->pp_low;
            P->boundary = (int16_t)(B->punct_ellipsis ? tb->pb_rising : tb->pb_low);
            P->brk = (int16_t)tb->pk_phrase;
        } else if (B->obj_comma) {
            W->type = (int16_t)tb->wt_comma;
            P->type = (int16_t)tb->pt_medial;
            P->nuclear = (int16_t)tb->pn_comma;
            P->tone = (int16_t)tb->pp_low;
            P->boundary = (int16_t)tb->pb_low;
            P->brk = (int16_t)tb->pk_phrase;
        } else {
            W->type = (int16_t)tb->wt_plain;
            P->type = (int16_t)tb->pt_medial;
            P->nuclear = (int16_t)tb->pn_medial;
            P->tone = (int16_t)tb->pp_high;
            P->boundary = (int16_t)tb->pb_low;
            P->brk = (int16_t)tb->pk_phrase;
        }
    }
}
