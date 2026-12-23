/*
 * lang/ko/src/phrase.c -- Korean word prosodic classification and stretch phrase assignment.
 *
 * Assigns w_accent, w_type, p_type, p_nuclear, p_phrase, p_boundary, p_break, and
 * 30/110/250/600 ms boundary pauses.
 */
#include <string.h>

#include "ko.h"

/* These cues are all Hangul syllables, one 16-bit unit apiece.
   Match the reader's code points directly without decoding UTF-8. */
static bool word_is(const uint32_t *cps, size_t n, const uint16_t *word)
{
    size_t i = 0;
    while (word[i]) {
        if (i == n || word[i] != cps[i])
            return false;
        i++;
    }
    return i == n;
}

void ko_phrase_classify_word(const uint32_t *word_cps, size_t wn, ko_word_buf *w)
{
    static const uint16_t ADV_WORDS[][4] = {
        u"참", u"매우", u"아주", u"어제", u"열심히", u"빨리", u"못", u"너무", u"정말", u"진짜",
        u"항상", u"자주", u"이미", u"아직", u"벌써", u"다시", u"함께", u"같이", u"혼자", u"방금",
        u"내일", u"모레", u"꼭", u"많이", u"조금", u"더"
    };
    static const uint16_t ADV_ENDINGS[][3] = {
        u"에서", u"에게", u"한테", u"보다", u"처럼", u"까지", u"부터", u"으로", u"하고",
        u"위해", u"대해", u"관해", u"통해",
        u"에", u"께", u"로", u"과", u"와",
        u"이고", u"아서", u"어서", u"여서", u"와서", u"으면", u"지만", u"는데", u"니까", u"려고", u"다가",
        u"고", u"지", u"게", u"서", u"면"
    };
    static const uint16_t NON_TOPIC_EUN[][3] = {
        u"작은", u"좋은", u"많은", u"같은", u"높은", u"넓은", u"붉은", u"맑은", u"젊은", u"검은",
        u"오랜", u"모든", u"어떤", u"무슨", u"어느", u"짧은", u"깊은", u"낮은"
    };
    static const uint16_t COMMA_PRONOUNS[][3] = {
        u"그녀", u"자기", u"뭐"
    };

    if (wn == 0)
        return;

    for (size_t i = 0; i < sizeof COMMA_PRONOUNS / sizeof COMMA_PRONOUNS[0]; i++) {
        if (word_is(word_cps, wn, COMMA_PRONOUNS[i])) {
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
                       word_is(word_cps, wn, u"찾을") || word_is(word_cps, wn, u"먹을"));
        if (!is_adn) {
            w->obj_comma = 1;
            return;
        }
    }

    /* Topic marker -은 triggers 30 ms boundary pause (except adjective adnominals). */
    if (wn >= 2 && word_cps[wn - 1] == 0xC740u /* 은 */) {
        bool excl = false;
        for (size_t i = 0; i < sizeof NON_TOPIC_EUN / sizeof NON_TOPIC_EUN[0]; i++) {
            if (word_is(word_cps, wn, NON_TOPIC_EUN[i])) {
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
        if (word_is(word_cps, wn, ADV_WORDS[i])) {
            w->adv_pause = 1;
            return;
        }
    }

    if (wn >= 2) {
        for (size_t i = 0; i < sizeof ADV_ENDINGS / sizeof ADV_ENDINGS[0]; i++) {
            size_t length = ADV_ENDINGS[i][1] ? 2 : 1;
            if (word_is(word_cps + wn - length, length, ADV_ENDINGS[i])) {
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
