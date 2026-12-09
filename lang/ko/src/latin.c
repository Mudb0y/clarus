/*
 * lang/ko/src/latin.c -- Latin token letter-spelling vs. direct reading, Compatibility Jamo
 * names, and Korean symbol callouts (CLDR + standard Korean orthography), emitting `[...]` frames.
 */
#include <string.h>

#include "ko.h"

/* Standard Korean names of the 26 English letters (UTF-8 Hangul). */
static const char *const LETTER_NAMES[26] = {
    "에이",     /* A */
    "비",       /* B */
    "씨",       /* C */
    "디",       /* D */
    "이",       /* E */
    "에프",     /* F */
    "쥐",       /* G */
    "에이취",   /* H */
    "아이",     /* I */
    "제이",     /* J */
    "케이",     /* K */
    "엘",       /* L */
    "엠",       /* M */
    "엔",       /* N */
    "오",       /* O */
    "피",       /* P */
    "큐",       /* Q */
    "알",       /* R */
    "에쓰",     /* S */
    "티",       /* T */
    "유",       /* U */
    "부이",     /* V */
    "떠블류",   /* W */
    "엑쓰",     /* X */
    "와이",     /* Y */
    "제트"      /* Z */
};

/* Compatibility Jamo U+3131..U+3163 (51 entries) per 한글 맞춤법 §4 (nikl-orthography). */
static const char *const JAMO_NAMES[51] = {
    /* Consonants U+3131..U+314E (30) */
    "기역",         /* ㄱ */
    "쌍기역",       /* ㄲ */
    "기역시옷",     /* ㄳ */
    "니은",         /* ㄴ */
    "니은지읒",     /* ㄵ */
    "니은히읗",     /* ㄶ */
    "디귿",         /* ㄷ */
    "쌍디귿",       /* ㄸ */
    "리을",         /* ㄹ */
    "리을기역",     /* ㄺ */
    "리을미음",     /* ㄻ */
    "리을비읍",     /* ㄼ */
    "리을시옷",     /* ㄽ */
    "리을티읕",     /* ㄾ */
    "리을피읖",     /* ㄿ */
    "리을히읗",     /* ㅀ */
    "미음",         /* ㅁ */
    "비읍",         /* ㅂ */
    "쌍비읍",       /* ㅃ */
    "비읍시옷",     /* ㅄ */
    "시옷",         /* ㅅ */
    "쌍시옷",       /* ㅆ */
    "이응",         /* ㅇ */
    "지읒",         /* ㅈ */
    "쌍지읒",       /* ㅉ */
    "치읓",         /* ㅊ */
    "키읔",         /* ㅋ */
    "티읕",         /* ㅌ */
    "피읖",         /* ㅍ */
    "히읗",         /* ㅎ */
    /* Vowels U+314F..U+3163 (21) */
    "아", "애", "야", "얘", "어", "에", "여", "예", "오", "와", "왜",
    "외", "요", "우", "워", "웨", "위", "유", "으", "의", "이"
};

static bool is_upper(uint32_t c) { return c >= 'A' && c <= 'Z'; }
static bool is_lower(uint32_t c) { return c >= 'a' && c <= 'z'; }

static bool is_vowel_upper(uint32_t c)
{
    return c == 'A' || c == 'E' || c == 'I' || c == 'O' || c == 'U';
}

static bool is_vowel_lower(uint32_t c)
{
    return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u';
}

static bool use_condition_b(const uint32_t *cps, size_t n)
{
    bool all_upper = true;

    if (n == 0)
        return false;
    if (n == 1)
        return is_vowel_upper(cps[0]) || is_vowel_lower(cps[0]);
    for (size_t i = 0; i < n; i++) {
        if (!is_upper(cps[i]))
            all_upper = false;
    }
    if (all_upper)
        return is_vowel_upper(cps[0]);
    /* Starts with lowercase or uppercase vowel, and ends in lowercase vowel. */
    if ((is_lower(cps[0]) || is_vowel_upper(cps[0])) && is_vowel_lower(cps[n - 1]))
        return true;
    return false;
}

static uint16_t map_vowel_upper(const ko_ph *ph, uint32_t c, bool *add_w)
{
    *add_w = false;
    switch (c) {
    case 'A': return ph->A;
    case 'E': return ph->E;
    case 'I': return ph->I;
    case 'O': *add_w = true; return ph->e;
    case 'U': return ph->U;
    default:  return ph->a;
    }
}

static uint16_t map_vowel_lower(const ko_ph *ph, uint32_t c)
{
    switch (c) {
    case 'a': return ph->a;
    case 'e': return ph->e;
    case 'i': return ph->i;
    case 'o': return ph->o;
    case 'u': return ph->u;
    default:  return ph->a;
    }
}

static uint16_t map_onset_lower(const ko_ph *ph, uint32_t c, uint32_t next)
{
    switch (c) {
    case 'k': case 'c': return ph->k;
    case 't':           return ph->t;
    case 'p':           return ph->p;
    case 's':           return (next == 'i' || next == 'y') ? ph->S : ph->s;
    case 'n':           return ph->n;
    case 'm':           return ph->m;
    case 'h':           return ph->h;
    case 'r':           return ph->r;
    case 'b':           return ph->b;
    case 'd':           return ph->d;
    case 'g':           return ph->g;
    case 'j':           return ph->J;
    case 'l':           return ph->l;
    case 'f':           return ph->ph;
    case 'v':           return ph->b;
    case 'z':           return ph->c;
    case 'q':           return ph->kh;
    case 'x':           return ph->s;
    default:            return 0xFFFFu;
    }
}

static uint16_t map_coda_ascii(const ko_ph *ph, uint32_t c)
{
    switch (c | 0x20u) {
    case 'k': case 'c': case 'q': case 'x': return ph->k;
    case 'l':                               return ph->l;
    case 'm':                               return ph->m;
    case 'n':                               return ph->n;
    case 'p':                               return ph->p;
    case 'b':                               return ph->p;
    case 'd': case 't': case 's': case 'z': return ph->t;
    default:                                return 0xFFFFu;
    }
}

static int parse_condition_b(const ko_ph *ph, const uint32_t *cps, size_t n,
                             ko_surf_syl *out_syls, size_t *out_nsyl)
{
    size_t i = 0, ns = 0;

    while (i < n && ns < 64) {
        ko_surf_syl *sy = &out_syls[ns];
        memset(sy, 0, sizeof *sy);

        if (is_vowel_upper(cps[i])) {
            bool add_w = false;
            uint16_t vph = map_vowel_upper(ph, cps[i], &add_w);
            if (add_w)
                sy->ph[sy->nph++] = ph->w;
            sy->ph[sy->nph++] = vph;
            i++;
            if (i < n && !is_vowel_upper(cps[i]) && !is_vowel_lower(cps[i]) &&
                (i + 1 >= n || (!is_vowel_upper(cps[i + 1]) && !is_vowel_lower(cps[i + 1])))) {
                uint16_t cd = map_coda_ascii(ph, cps[i]);
                if (cd != 0xFFFFu && sy->nph < KO_MAX_SYL_PH)
                    sy->ph[sy->nph++] = cd;
                i++;
            }
            ns++;
            continue;
        }
        if (is_vowel_lower(cps[i])) {
            sy->ph[sy->nph++] = map_vowel_lower(ph, cps[i]);
            i++;
            /* Double consonant before vowel (e.g. apple -> .a.'pp'e) or single coda */
            if (i + 1 < n && cps[i] == cps[i + 1] && is_lower(cps[i]) && !is_vowel_lower(cps[i])) {
                i++; /* doubled onset handled on next syllable */
            } else if (i < n && !is_vowel_lower(cps[i]) && !is_vowel_upper(cps[i]) &&
                       (i + 1 >= n || (!is_vowel_lower(cps[i + 1]) && !is_vowel_upper(cps[i + 1])))) {
                uint16_t cd = map_coda_ascii(ph, cps[i]);
                if (cd != 0xFFFFu && sy->nph < KO_MAX_SYL_PH)
                    sy->ph[sy->nph++] = cd;
                i++;
            }
            ns++;
            continue;
        }
        /* Consonant followed by vowel or other consonant */
        {
            uint32_t ch = cps[i] | 0x20u;
            bool doubled = (i > 0 && (cps[i - 1] | 0x20u) == ch);
            uint16_t on;
            i++;
            if (i < n && is_vowel_lower(cps[i])) {
                if (doubled && ch == 'p')      on = ph->pp;
                else if (doubled && ch == 't') on = ph->tt;
                else if (doubled && ch == 'k') on = ph->kk;
                else if (doubled && ch == 's') on = (cps[i] == 'i' ? ph->SS : ph->ss);
                else                           on = map_onset_lower(ph, ch, cps[i]);
                if (on != 0xFFFFu)
                    sy->ph[sy->nph++] = on;
                sy->ph[sy->nph++] = map_vowel_lower(ph, cps[i]);
                i++;
                if (i < n && !is_vowel_lower(cps[i]) && !is_vowel_upper(cps[i]) &&
                    (i + 1 >= n || (!is_vowel_lower(cps[i + 1]) && !is_vowel_upper(cps[i + 1])))) {
                    if (!(i + 1 < n && cps[i] == cps[i + 1])) {
                        uint16_t cd = map_coda_ascii(ph, cps[i]);
                        if (cd != 0xFFFFu && sy->nph < KO_MAX_SYL_PH)
                            sy->ph[sy->nph++] = cd;
                        i++;
                    }
                }
                ns++;
            }
        }
    }
    if (ns == 0) {
        out_syls[0].ph[0] = ph->a;
        out_syls[0].nph = 1;
        ns = 1;
    }
    ko_stress_word(out_syls, ns);
    *out_nsyl = ns;
    return 0;
}

int ko_latin_token(const ko_ph *ph, const uint32_t *cps, size_t n, clarus_arena *a,
                   ko_surf_syl *out_syls, size_t *out_nsyl, bool *out_is_letter, ko_syl_vec *out_hg)
{
    (void)a;
    *out_nsyl = 0;
    *out_is_letter = false;

    if (n == 0)
        return 0;
    if (use_condition_b(cps, n))
        return parse_condition_b(ph, cps, n, out_syls, out_nsyl);

    *out_is_letter = true;
    for (size_t i = 0; i < n; i++) {
        uint32_t c = cps[i];
        int idx = (c >= 'a' && c <= 'z') ? (int)(c - 'a')
                : (c >= 'A' && c <= 'Z') ? (int)(c - 'A') : -1;
        if (idx >= 0) {
            const char *nm = LETTER_NAMES[idx];
            uint8_t fl = (i > 0) ? KO_SYL_WORD_SPLIT : 0;
            int rc = ko_append_utf8_hangul(out_hg, (const uint8_t *)nm, strlen(nm), fl);
            if (rc != 0)
                return rc;
        }
    }
    return 0;
}

int ko_compat_jamo_read(uint32_t cp, ko_syl_vec *out)
{
    if (cp >= 0x3131u && cp <= 0x3163u) {
        const char *nm = JAMO_NAMES[cp - 0x3131u];
        return ko_append_utf8_hangul(out, (const uint8_t *)nm, strlen(nm), 0);
    }
    return 0;
}

static size_t encode_utf8_cp(uint32_t cp, uint8_t buf[5])
{
    if (cp < 0x80u) {
        buf[0] = (uint8_t)cp;
        return 1;
    } else if (cp < 0x800u) {
        buf[0] = (uint8_t)(0xC0u | (cp >> 6));
        buf[1] = (uint8_t)(0x80u | (cp & 0x3Fu));
        return 2;
    } else if (cp < 0x10000u) {
        buf[0] = (uint8_t)(0xE0u | (cp >> 12));
        buf[1] = (uint8_t)(0x80u | ((cp >> 6) & 0x3Fu));
        buf[2] = (uint8_t)(0x80u | (cp & 0x3Fu));
        return 3;
    }
    buf[0] = (uint8_t)(0xF0u | (cp >> 18));
    buf[1] = (uint8_t)(0x80u | ((cp >> 12) & 0x3Fu));
    buf[2] = (uint8_t)(0x80u | ((cp >> 6) & 0x3Fu));
    buf[3] = (uint8_t)(0x80u | (cp & 0x3Fu));
    return 4;
}

int ko_symbol_read(const ko_tables *tb, uint32_t cp, ko_syl_vec *out)
{
    static const struct {
        uint32_t    cp;
        const char *ko;
    } SYM_MAP[] = {
        { '&',     "앤" },
        { '@',     "앳싸인" },
        { '#',     "넘버" },
        { '*',     "별표" },
        { '+',     "더하기" },
        { '=',     "등호" },
        { '/',     "슬래시" },
        { '~',     "틸더" },
        { '^',     "캐럿" },
        { '|',     "바" },
        { '\\',    "원" },
        { '%',     "퍼센트" },
        { '$',     "달러" },
        { 0x20A9u, "원" },
        { 0x20ACu, "유로" },
        { 0x00A3u, "파운드" },
        { 0x00A5u, "엔" },
        { 0x2103u, "도씨" },
        { 0x00B0u, "도" },
        { '-',     "빼기" }
    };

    for (size_t i = 0; i < sizeof SYM_MAP / sizeof SYM_MAP[0]; i++) {
        if (SYM_MAP[i].cp == cp)
            return ko_append_utf8_hangul(out, (const uint8_t *)SYM_MAP[i].ko,
                                         strlen(SYM_MAP[i].ko), 0);
    }
    if (tb->cldr_annot != NULL) {
        uint8_t key[5];
        size_t klen = encode_utf8_cp(cp, key);
        int row = clarus_pk_table_find(tb->cldr_annot, tb->cldr_annot_n, (const char *)key, klen);
        if (row >= 0) {
            size_t n = 0;
            const uint8_t *cell = clarus_pk_table_cell(tb->cldr_annot, tb->cldr_annot_n,
                                                    (uint32_t)row, 1, &n);
            if (cell != NULL && n > 0)
                return ko_append_utf8_hangul(out, cell, n, KO_SYL_WORD_SPLIT);
        }
    }
    return 0;
}
