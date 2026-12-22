/*
 * lang/ko/src/phon.c -- Korean phonological rules, surface allophony lowering, and word stress.
 *
 * Implements ordered Korean phonology (Standard Korean Pronunciation Rules, 표준 발음법,
 * NIKL; Shin et al. 2012; Sohn 1999) and Korean word-stress patterns:
 *   1 syl:  (1)
 *   2 syl:  (2, 1)
 *   3 syl:  (2, 1, 1)
 *   4+ syl: (2, 1, 0, ..., 0, 1)
 */
#include <string.h>

#include "ko.h"

/* Extra internal syllable flags (upper bits of ko_syl.flags; bit 4 is KO_SYL_NUM in ko.h). */
enum {
    PH_F_TENSIFY_SRC  = 1u << 5, /* coda originated from an obstruent or ㄼ/ㄵ/ㄻ cluster */
    PH_F_FORCE_LAT    = 1u << 6, /* onset ㄹ realized as lateral l (ㅀ+ㅂ -> l) */
    PH_F_KEEP_UI      = 1u << 7  /* syllable was originally ㅇ+ㅢ (의): keeps I even after liaison */
};

/* Jamo index helpers:
   Choseong L: 0:ㄱ 1:ㄲ 2:ㄴ 3:ㄷ 4:ㄸ 5:ㄹ 6:ㅁ 7:ㅂ 8:ㅃ 9:ㅅ 10:ㅆ 11:ㅇ 12:ㅈ 13:ㅉ 14:ㅊ 15:ㅋ 16:ㅌ 17:ㅍ 18:ㅎ
   Jongseong T: 0:- 1:ㄱ 2:ㄲ 3:ㄳ 4:ㄴ 5:ㄵ 6:ㄶ 7:ㄷ 8:ㄹ 9:ㄺ 10:ㄻ 11:ㄼ 12:ㄽ 13:ㄾ 14:ㄿ 15:ㅀ
                16:ㅁ 17:ㅂ 18:ㅄ 19:ㅅ 20:ㅆ 21:ㅇ 22:ㅈ 23:ㅊ 24:ㅋ 25:ㅌ 26:ㅍ 27:ㅎ */

static uint8_t tensify_L(uint8_t L)
{
    switch (L) {
    case 0:  return 1;  /* ㄱ -> ㄲ */
    case 3:  return 4;  /* ㄷ -> ㄸ */
    case 7:  return 8;  /* ㅂ -> ㅃ */
    case 9:  return 10; /* ㅅ -> ㅆ */
    case 12: return 13; /* ㅈ -> ㅉ */
    default: return L;
    }
}

static bool is_plain_obs_L(uint8_t L)
{
    return L == 0 || L == 3 || L == 7 || L == 9 || L == 12;
}

static uint8_t aspirate_L(uint8_t L)
{
    switch (L) {
    case 0:  return 15; /* ㄱ -> ㅋ */
    case 3:  return 16; /* ㄷ -> ㅌ */
    case 7:  return 17; /* ㅂ -> ㅍ */
    case 12: return 14; /* ㅈ -> ㅊ */
    default: return L;
    }
}

static uint8_t single_coda_to_onset(uint8_t T)
{
    switch (T) {
    case 1:  return 0;  /* ㄱ */
    case 2:  return 1;  /* ㄲ */
    case 4:  return 2;  /* ㄴ */
    case 7:  return 3;  /* ㄷ */
    case 8:  return 5;  /* ㄹ */
    case 16: return 6;  /* ㅁ */
    case 17: return 7;  /* ㅂ */
    case 19: return 9;  /* ㅅ */
    case 20: return 10; /* ㅆ */
    case 22: return 12; /* ㅈ */
    case 23: return 14; /* ㅊ */
    case 24: return 15; /* ㅋ */
    case 25: return 16; /* ㅌ */
    case 26: return 17; /* ㅍ */
    default: return 11; /* ㅇ */
    }
}

static bool is_palatal_v(uint8_t V)
{
    return V == 2 || V == 3 || V == 6 || V == 7 || V == 12 || V == 16 || V == 17 || V == 20;
}

static bool is_voiced_sonorant_T(uint8_t T)
{
    return T == 0 || T == 4 || T == 8 || T == 16 || T == 21;
}

static uint8_t drop_y_vowel(uint8_t V)
{
    switch (V) {
    case 2:  return 0;  /* ㅑ -> ㅏ */
    case 3:  return 1;  /* ㅒ -> ㅐ */
    case 6:  return 4;  /* ㅕ -> ㅓ */
    case 7:  return 5;  /* ㅖ -> ㅔ */
    case 12: return 8;  /* ㅛ -> ㅗ */
    case 17: return 13; /* ㅠ -> ㅜ */
    default: return V;
    }
}

static uint16_t coda_to_ph(const ko_ph *ph, uint8_t T)
{
    switch (T) {
    case 1:  return ph->k;
    case 4:  return ph->n;
    case 7:  return ph->t;
    case 8:  return ph->l;
    case 16: return ph->m;
    case 17: return ph->p;
    case 19: return ph->s;
    case 21: return ph->ng;
    default: return 0xFFFFu;
    }
}

static uint16_t onset_to_ph(const ko_ph *ph, uint8_t L, uint8_t V, bool after_voiced,
                            bool palatal_s, bool force_lat)
{
    switch (L) {
    case 0:  return after_voiced ? ph->g : ph->k;
    case 1:  return ph->kk;
    case 2:  return ph->n;
    case 3:  return after_voiced ? ph->d : ph->t;
    case 4:  return ph->tt;
    case 5:  return force_lat ? ph->l : ph->r;
    case 6:  return ph->m;
    case 7:  return after_voiced ? ph->b : ph->p;
    case 8:  return ph->pp;
    case 9:  return (palatal_s && is_palatal_v(V)) ? ph->S : ph->s;
    case 10: return (palatal_s && is_palatal_v(V)) ? ph->SS : ph->ss;
    case 11: return 0xFFFFu;
    case 12: return after_voiced ? ph->J : ph->c;
    case 13: return ph->cc;
    case 14: return ph->ch;
    case 15: return ph->kh;
    case 16: return ph->th;
    case 17: return ph->ph;
    case 18: return ph->h;
    default: return 0xFFFFu;
    }
}

static uint8_t neut_coda(uint8_t T)
{
    switch (T) {
    case 1: case 2: case 3: case 9: case 24:
        return 1; /* ㄱ */
    case 4: case 5: case 6:
        return 4; /* ㄴ */
    case 8: case 11: case 12: case 13: case 15:
        return 8; /* ㄹ */
    case 10: case 16:
        return 16; /* ㅁ */
    case 14: case 17: case 18:
        return 17; /* ㅂ */
    case 21:
        return 21; /* ㅇ */
    case 7: case 19: case 20: case 22: case 23: case 25: case 27:
        return 7; /* ㄷ */
    case 26:
        return 17; /* ㅍ -> ㅂ */
    default:
        return 0;
    }
}

/* Verbal endings -고, -다, -지, -게 trigger tensification after stem codas ㄴ/ㅁ/ㄻ/ㄵ. */
static bool is_verbal_tense_ending(const ko_syl *next, bool at_end)
{
    uint16_t cp = next->raw_cp;
    if (!at_end)
        return false;
    return cp == 0xACE0u /* 고 */ || cp == 0xB2E4u /* 다 */ ||
           cp == 0xC9C0u /* 지 */ || cp == 0xAC8Cu /* 게 */ ||
           cp == 0xC18Cu /* 소 */;
}

static bool is_past_tense_verb_stem_coda(const ko_syl *prev, const ko_syl *next, bool next_at_end)
{
    if (!is_verbal_tense_ending(next, next_at_end))
        return false;
    if (prev->T == 4) /* ㄴ */
        return next->L == 0; /* 안고/신고, not -는지/-은지/단지 */
    if (prev->T == 16 && prev->raw_cp != 0xAE08u) /* ㅁ, except 금 in 금지 */
        return next->L == 0 || next->L == 3 || next->L == 12; /* 감다/남고/삶다/젊고 */
    return false;
}

/* Hangul does not mark the Sino-Korean origin of a stem. Limit lexical
   tensification to the start of the written word, before any particles. */
static bool tense_stem(uint16_t first, uint16_t second)
{
    static const uint16_t stems[][2] = {
        { 0xC124, 0xC815 }, /* 설정 */
        { 0xACB0, 0xC815 }, /* 결정 */
        { 0xC77C, 0xC815 }, /* 일정 */
        { 0xC5F4, 0xC815 }, /* 열정 */
        { 0xC2E4, 0xC815 }, /* 실정 */
        { 0xACB0, 0xC81C }, /* 결제 */
        { 0xC2E4, 0xC81C }, /* 실제 */
        { 0xC131, 0xC801 }, /* 성적 */
        { 0xBB38, 0xC790 }, /* 문자 */
        { 0xD55C, 0xC790 }, /* 한자 */
        { 0xB0A8, 0xC790 }, /* 남자 */
        { 0xC2E4, 0xC2DC }, /* 실시 */
        { 0xC2E4, 0xC218 }, /* 실수 */
        { 0xC77C, 0xC0C1 }, /* 일상 */
        { 0xC77C, 0xC885 }, /* 일종 */
        { 0xD544, 0xC218 }, /* 필수 */
        { 0xBC1C, 0xC0DD }, /* 발생 */
        { 0xBC1C, 0xB2EC }, /* 발달 */
        { 0xAC08, 0xB4F1 }, /* 갈등 */
        { 0xCD9C, 0xC804 }, /* 출전 */
        { 0xAE00, 0xC790 }, /* 글자 */
    };
    for (size_t j = 0; j < sizeof stems / sizeof stems[0]; j++)
        if (stems[j][0] == first && stems[j][1] == second)
            return true;
    return false;
}

void ko_phon_apply(ko_syl *s, size_t n)
{
    if (n == 0)
        return;

    for (size_t i = 0; i < n; i++) {
        if (s[i].L == 11 && s[i].V == 19)
            s[i].flags |= PH_F_KEEP_UI;
    }

    /* Pass 1: Cross-syllable palatalization, ㅎ coalescence/deletion, and liaison. */
    for (size_t i = 0; i + 1 < n; i++) {
        bool split = (s[i + 1].flags & KO_SYL_WORD_SPLIT) != 0;
        uint8_t T = s[i].T;
        uint8_t L = s[i + 1].L;
        uint8_t V2 = s[i + 1].V;

        if (T == 0)
            continue;

        /* Insert ㄴ before a y-glide at a word boundary (파일 열기)
           and in 필요. The liquid assimilation pass turns ㄹ + ㄴ into ㄹㄹ. */
        if (!split && T == 8 && L == 11 &&
            (((s[i + 1].flags & KO_SYL_TOKEN) && (V2 == 2 || V2 == 6 || V2 == 12 || V2 == 17)) ||
             (s[i].raw_cp == 0xD544 && s[i + 1].raw_cp == 0xC694))) {
            s[i + 1].L = 2;
            continue;
        }

        /* 1a. Palatalization ㄷ/ㅌ/ㄾ + 이/히 -> ㅈ/ㅊ (same word only). */
        if (!split && V2 == 20 && (L == 11 || L == 18)) {
            if (T == 7 && L == 11) {
                s[i].T = 0;
                s[i + 1].L = 12;
                continue;
            }
            if (T == 25 && L == 11) {
                s[i].T = 0;
                s[i + 1].L = 14;
                continue;
            }
            if ((T == 7 || T == 25 || T == 22) && L == 18) {
                s[i].T = 7; /* retain neutralized coda t before palatalized ch */
                s[i + 1].L = 14;
                continue;
            }
            if (T == 13 && (L == 11 || L == 18)) {
                s[i].T = 8;
                s[i + 1].L = 14;
                continue;
            }
        }

        /* 1b. ㅎ / ㄶ / ㅀ codas before vowels or obstruents/nasals. */
        if (T == 27 || T == 6 || T == 15) {
            if (!split && L == 11) {
                s[i].T = 0;
                if (T == 6)
                    s[i + 1].L = 2; /* 많아 -> 마나 */
                else if (T == 15)
                    s[i + 1].L = 5; /* 싫어 -> 시러 */
                continue;
            }
            if (L == 7) { /* ㅎ/ㄶ/ㅀ + ㅂ: bilabial stop deletion */
                s[i].T = 0;
                if (T == 27) {
                    s[i + 1].L = 11;
                } else if (T == 6) {
                    s[i + 1].L = 2;
                } else {
                    s[i + 1].L = 5;
                    s[i + 1].flags |= PH_F_FORCE_LAT;
                }
                continue;
            }
            if (L == 0 || L == 3 || L == 12) { /* ㄱ, ㄷ, ㅈ -> aspiration */
                s[i].T = (T == 6) ? 4 : (T == 15 ? 8 : 0);
                s[i + 1].L = aspirate_L(L);
                continue;
            }
            if (L == 9) { /* ㅅ -> ㅆ */
                s[i].T = (T == 6) ? 4 : (T == 15 ? 8 : 19);
                s[i + 1].L = 10;
                continue;
            }
            if (L == 2) { /* ㄴ */
                s[i].T = (T == 15) ? 8 : 4;
                if (T == 15)
                    s[i + 1].L = 5; /* ㅀ + ㄴ -> ㄹ.ㄹ */
                continue;
            }
            if (L == 18) { /* ㅎ + ㅎ -> ㄷ.'th', ㄶ+ㅎ -> ㄴ+ㅎ, ㅀ+ㅎ -> ㄹ+ㅎ */
                if (T == 27) {
                    s[i].T = 7;
                    s[i + 1].L = 16;
                } else {
                    s[i].T = (T == 6) ? 4 : 8;
                }
                continue;
            }
        }

        /* 1c. Simple liaison across vowel onset ㅇ (same word only, not coda ㅇ). */
        if (!split && L == 11 && T != 21) {
            switch (T) {
            case 3:  s[i].T = 1;  s[i + 1].L = 10; break; /* ㄳ -> ㄱ.ㅆ */
            case 5:  s[i].T = 4;  s[i + 1].L = 12; break; /* ㄵ -> ㄴ.ㅈ */
            case 9:  s[i].T = 8;  s[i + 1].L = 0;  break; /* ㄺ -> ㄹ.ㄱ */
            case 10: s[i].T = 8;  s[i + 1].L = 6;  break; /* ㄻ -> ㄹ.ㅁ */
            case 11: s[i].T = 8;  s[i + 1].L = 7;  break; /* ㄼ -> ㄹ.ㅂ */
            case 12: s[i].T = 8;  s[i + 1].L = 10; break; /* ㄽ -> ㄹ.ㅆ */
            case 13: s[i].T = 8;  s[i + 1].L = 16; break; /* ㄾ -> ㄹ.ㅌ */
            case 14: s[i].T = 8;  s[i + 1].L = 17; break; /* ㄿ -> ㄹ.ㅍ */
            case 18: s[i].T = 17; s[i + 1].L = 10; break; /* ㅄ -> ㅂ.ㅆ */
            default:
                s[i + 1].L = single_coda_to_onset(T);
                s[i].T = 0;
                break;
            }
            continue;
        }

        /* 1d. Obstruents & clusters + onset ㅎ -> keeps coda + aspirates ㅎ. */
        if (L == 18) {
            if (T == 1 || T == 2 || T == 3 || T == 24) {
                s[i].T = 1;
                s[i + 1].L = 15; /* ㅋ */
                continue;
            }
            if (T == 9) { /* ㄺ + ㅎ -> ㄹ.ㅋ */
                s[i].T = 8;
                s[i + 1].L = 15;
                continue;
            }
            if (T == 11) { /* ㄼ + ㅎ -> ㄹ.ㅍ */
                s[i].T = 8;
                s[i + 1].L = 17;
                continue;
            }
            if (T == 7 || T == 19 || T == 20 || T == 22 || T == 23 || T == 25 || T == 13) {
                s[i].T = (T == 13) ? 8 : 7;
                s[i + 1].L = (T == 13) ? 18 : 16; /* ㅌ */
                continue;
            }
            if (T == 14 || T == 17 || T == 18 || T == 26) {
                s[i].T = 17;
                s[i + 1].L = 17; /* ㅍ */
                continue;
            }
        }
    }

    /* Pass 2: Cluster reduction before consonant or word end, plus neutralization and sandhi. */
    for (size_t i = 0; i < n; i++) {
        uint8_t T = s[i].T;
        bool has_next = (i + 1 < n);
        uint8_t L = has_next ? s[i + 1].L : 11;

        if (T == 0)
            continue;

        /* Special cluster behavior before consonant/end. */
        if (T == 9) { /* ㄺ */
            if (has_next && L == 0) { /* ㄺ + ㄱ -> ㄹ.ㄲ */
                s[i].T = 8;
                s[i + 1].L = 1;
            } else {
                s[i].T = 1;
                s[i].flags |= PH_F_TENSIFY_SRC;
            }
        } else if (T == 11) { /* ㄼ */
            if (has_next && (L == 2 || L == 5)) { /* ㄼ + ㄴ/ㄹ -> ㅁ.ㄴ */
                s[i].T = 16;
                s[i + 1].L = 2;
            } else if (s[i].raw_cp == 0xBC1Fu /* 밟 */) {
                s[i].T = 17;
                s[i].flags |= PH_F_TENSIFY_SRC;
            } else {
                s[i].T = 8;
                s[i].flags |= PH_F_TENSIFY_SRC; /* ㄼ tensifies following obstruent (넓다/여덟개) */
            }
        } else if (T == 10) { /* ㄻ */
            s[i].T = 16;
            s[i].flags |= PH_F_TENSIFY_SRC;
        } else if (T == 5) { /* ㄵ */
            s[i].T = 4;
            s[i].flags |= PH_F_TENSIFY_SRC;
        } else if (T == 12) { /* ㄽ */
            if (has_next && (L == 2 || L == 5 || L == 6)) {
                s[i].T = 4; /* ㄽ + ㄴ/ㄹ/ㅁ -> ㄴ.ㄴ / ㄴ.ㅁ */
                if (L == 5)
                    s[i + 1].L = 2;
            } else {
                s[i].T = 8;
            }
        } else if (T == 13) { /* ㄾ */
            s[i].T = 8;
            s[i].flags |= PH_F_TENSIFY_SRC;
        } else if (T == 3 || T == 14 || T == 18 || T == 24 || T == 26 ||
                   T == 2 || T == 7 || T == 19 || T == 20 || T == 22 || T == 23 || T == 25 || T == 27 ||
                   T == 6 || T == 15) {
            s[i].T = neut_coda(T);
            if (s[i].T == 1 || s[i].T == 7 || s[i].T == 17)
                s[i].flags |= PH_F_TENSIFY_SRC;
        } else if (T == 1 || T == 17) {
            s[i].flags |= PH_F_TENSIFY_SRC;
        }
    }

    /* Pass 3: Obstruent nasalization, liquidization, place assimilation, and tensification. */
    for (size_t i = 0; i + 1 < n; i++) {
        uint8_t T = s[i].T;
        uint8_t L = s[i + 1].L;
        bool split = (s[i + 1].flags & KO_SYL_WORD_SPLIT) != 0;
        bool both_hanja = !split && ((s[i].flags & KO_SYL_HANJA) != 0) && ((s[i + 1].flags & KO_SYL_HANJA) != 0);
        bool next_at_end = (i + 2 == n) || (s[i + 2].flags & (KO_SYL_WORD_SPLIT | KO_SYL_TOKEN));

        if (T == 0)
            continue;

        /* 3a. Tensification BEFORE nasalization check does not apply if L is nasal; only on plain obstruents. */
        if (is_plain_obs_L(L)) {
            bool do_tensify = false;
            if (!split && (T == 1 || T == 7 || T == 17 || (s[i].flags & PH_F_TENSIFY_SRC) != 0))
                do_tensify = true;
            else if (split && (s[i].flags & PH_F_TENSIFY_SRC) != 0 && s[i].T == 8)
                do_tensify = true; /* ㄼ -> ㄹ across WORD_SPLIT (여덟개) */
            else if (!split && (i == 0 || (s[i].flags & KO_SYL_TOKEN)) &&
                     !(s[i + 1].flags & KO_SYL_TOKEN) && tense_stem(s[i].raw_cp, s[i + 1].raw_cp))
                do_tensify = true;
            else if (both_hanja && T == 8 && (L == 3 || L == 9 || L == 12))
                do_tensify = true;
            else if (!split && T == 8 && next_at_end &&
                     (s[i + 1].raw_cp == 0xC9C0u /* 지 */ ||
                      s[i + 1].raw_cp == 0xAC78u /* 걸 */ ||
                      s[i + 1].raw_cp == 0xAC8Cu /* 게 */))
                do_tensify = true; /* adnominal -ㄹ지 / -ㄹ걸 / -ㄹ게 */
            else if (!split && !(s[i + 1].flags & KO_SYL_TOKEN) &&
                     is_past_tense_verb_stem_coda(&s[i], &s[i + 1], next_at_end))
                do_tensify = true;

            if (do_tensify) {
                s[i + 1].L = tensify_L(L);
                L = s[i + 1].L;
                /* ㄷ + ㅆ -> ㅅ + ㅆ */
                if (T == 7 && L == 10)
                    s[i].T = 19;
                T = s[i].T;
            }
        }

        /* 3b. Nasalization & ㄹ -> ㄴ after non-coronal / obstruents. */
        if (L == 5 && (T == 1 || T == 7 || T == 17 || T == 16 || T == 21)) {
            s[i + 1].L = 2; /* ㄹ -> ㄴ */
            L = 2;
        }
        if ((L == 2 || L == 6) && (T == 1 || T == 7 || T == 17)) {
            s[i].T = (T == 1) ? 21 : (T == 7 ? 4 : 16);
            T = s[i].T;
        }

        /* 3c. Liquidization: ㄹ + ㄴ -> ㄹ.ㄹ (same word only); ㄴ + ㄹ -> ㄹ.ㄹ (same word only). */
        if (T == 8 && L == 2) {
            if (!split) {
                s[i + 1].L = 5;
                L = 5;
            }
        } else if (T == 4 && L == 5) {
            /* Standard ㄴ+ㄹ -> ㄹ.ㄹ inside morpheme/word, except explicit word split */
            if (!split) {
                s[i].T = 8;
                T = 8;
            } else {
                s[i + 1].L = 2;
                L = 2;
            }
        }

        /* 3d. Place assimilation: ㄴ + ㄱ/ㄲ/ㅋ -> ㅇ (standard Seoul surface assimilation). */
        if (T == 4 && (L == 0 || L == 1 || L == 15))
            s[i].T = 21;
    }
}

static void emit_vowel_nucleus(const ko_ph *ph, uint8_t L, uint8_t V, bool keep_ui, ko_surf_syl *out)
{
    uint8_t eff_V = V;

    /* Drop y-glide after affricates ㅈ/ㅉ/ㅊ (L == 12, 13, 14). */
    if (L == 12 || L == 13 || L == 14)
        eff_V = drop_y_vowel(eff_V);
    /* Drop y-glide in ㅒ after any consonant onset (L != 11). */
    else if (L != 11 && eff_V == 3)
        eff_V = 1;
    /* Drop y-glide in ㅖ after consonants except ㅇ (11) and ㄹ (5); keep 례 and clean 혜. */
    else if (L != 11 && L != 5 && L != 18 && eff_V == 7)
        eff_V = 5;

    /* ㅢ: originally ㅇ+ㅢ (의, even after liaison like 당신의) -> I; consonant+ㅢ -> i. */
    if (eff_V == 19) {
        out->ph[out->nph++] = (L == 11 || keep_ui) ? ph->I : ph->i;
        return;
    }

    switch (eff_V) {
    case 0:  out->ph[out->nph++] = ph->a; break;
    case 1:  out->ph[out->nph++] = ph->A; break;
    case 2:  out->ph[out->nph++] = ph->y; out->ph[out->nph++] = ph->a; break;
    case 3:  out->ph[out->nph++] = ph->y; out->ph[out->nph++] = ph->A; break;
    case 4:  out->ph[out->nph++] = ph->E; break;
    case 5:  out->ph[out->nph++] = ph->e; break;
    case 6:  out->ph[out->nph++] = ph->y; out->ph[out->nph++] = ph->E; break;
    case 7:  out->ph[out->nph++] = ph->y; out->ph[out->nph++] = ph->e; break;
    case 8:  out->ph[out->nph++] = ph->o; break;
    case 9:  out->ph[out->nph++] = ph->w; out->ph[out->nph++] = ph->a; break;
    case 10: out->ph[out->nph++] = ph->w; out->ph[out->nph++] = ph->A; break;
    case 11: out->ph[out->nph++] = ph->w; out->ph[out->nph++] = ph->e; break;
    case 12: out->ph[out->nph++] = ph->y; out->ph[out->nph++] = ph->o; break;
    case 13: out->ph[out->nph++] = ph->u; break;
    case 14: out->ph[out->nph++] = ph->w; out->ph[out->nph++] = ph->E; break;
    case 15: out->ph[out->nph++] = ph->w; out->ph[out->nph++] = ph->e; break;
    case 16: out->ph[out->nph++] = ph->w; out->ph[out->nph++] = ph->i; break;
    case 17: out->ph[out->nph++] = ph->y; out->ph[out->nph++] = ph->u; break;
    case 18: out->ph[out->nph++] = ph->U; break;
    case 20: out->ph[out->nph++] = ph->i; break;
    default: out->ph[out->nph++] = ph->a; break;
    }
}

void ko_phon_realise(const ko_ph *ph, const ko_syl *s, size_t n,
                     ko_surf_syl *out, bool stress_word_boundaries)
{
    uint16_t carried_sonorant = 0xFFFFu;

    for (size_t i = 0; i < n; i++) {
        bool word_start = (i == 0) || ((s[i].flags & KO_SYL_WORD_SPLIT) != 0);
        bool after_voiced = !word_start && is_voiced_sonorant_T(s[i - 1].T);
        bool after_l = !word_start && s[i - 1].T == 8;
        bool palatal_s = (s[i].V != 19); /* 싀 stays alveolar s, 시/샤/셔/쇼/슈/쉬 palatalize */
        bool shift_to_h = (i + 1 < n) && ((s[i + 1].flags & KO_SYL_WORD_SPLIT) == 0) &&
                          s[i + 1].L == 18 &&
                          (s[i].T == 4 || s[i].T == 8 || s[i].T == 16 || s[i].T == 21);
        bool shift_ng_to_vowel = (i + 1 < n) && ((s[i + 1].flags & KO_SYL_WORD_SPLIT) == 0) &&
                                 s[i + 1].L == 11 && s[i].T == 21;

        memset(&out[i], 0, sizeof out[i]);

        if (carried_sonorant != 0xFFFFu) {
            out[i].ph[out[i].nph++] = carried_sonorant;
            carried_sonorant = 0xFFFFu;
        }

        /* Onset */
        if (s[i].L != 11) {
            uint16_t on = onset_to_ph(ph, s[i].L, s[i].V, after_voiced, palatal_s,
                                      after_l || (s[i].flags & PH_F_FORCE_LAT) != 0);
            if (on != 0xFFFFu)
                out[i].ph[out[i].nph++] = on;
        }

        /* Vowel / glide */
        emit_vowel_nucleus(ph, s[i].L, s[i].V, (s[i].flags & PH_F_KEEP_UI) != 0, &out[i]);

        /* Coda (or carry sonorant forward before ㅎ, or carry 'ng' forward before ㅇV) */
        if (s[i].T != 0) {
            uint16_t cd = coda_to_ph(ph, s[i].T);
            if ((shift_to_h || shift_ng_to_vowel) && cd != 0xFFFFu) {
                carried_sonorant = (s[i].T == 8) ? ph->r : cd;
            } else if (cd != 0xFFFFu && out[i].nph < KO_MAX_SYL_PH) {
                out[i].ph[out[i].nph++] = cd;
            }
        }
    }

    if (stress_word_boundaries) {
        size_t w0 = 0;
        while (w0 < n) {
            size_t w1 = w0 + 1;
            while (w1 < n && (s[w1].flags & KO_SYL_WORD_SPLIT) == 0)
                w1++;
            ko_stress_word(out + w0, w1 - w0);
            w0 = w1;
        }
    }
}

void ko_stress_word(ko_surf_syl *syls, size_t n)
{
    if (n == 0)
        return;
    if (n == 1) {
        syls[0].stress = 1;
        return;
    }
    if (n == 2) {
        syls[0].stress = 2;
        syls[1].stress = 1;
        return;
    }
    if (n == 3) {
        syls[0].stress = 2;
        syls[1].stress = 1;
        syls[2].stress = 1;
        return;
    }
    syls[0].stress = 2;
    syls[1].stress = 1;
    for (size_t i = 2; i + 1 < n; i++)
        syls[i].stress = 0;
    syls[n - 1].stress = 1;
}
