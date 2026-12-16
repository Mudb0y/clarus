/*
 * lang/ko/src/num.c -- Korean numerals, counters, dates, times, currencies, and numeric signs.
 *
 * Follows CLDR Korean spell-out conventions (cldr-spell/months/currency/symbols) alongside
 * Korean numeral & classifier rules (Sohn 1999, Martin 1992):
 *   - Standalone 0 -> 공; decimal 0.x -> 영점...
 *   - Sino-Korean integers with word splits after 억/만 when lower non-zero chunks follow.
 *   - Native attributive 1..99 before closed class of native counters (개, 살, 명, 시, ...).
 *   - Mixed 13..19시 rule (십 + native 세/네/다섯/여섯/일곱/여덟/아홉) and 20..24시 native.
 *   - Irregular Sino months 6월 (유월) and 10월 (시월).
 *   - Dates (YYYY[-./]MM[-./]DD), colon times (HH:MM), currencies (원, $, ₩, €, £, ¥), %, ℃.
 */
#include <stdio.h>
#include <string.h>

#include "ko.h"

/* Hangul syllables encoded cleanly via UTF-8 literals. */
static const char *const SINO_DIG[10] = {
    "공", "일", "이", "삼", "사", "오", "육", "칠", "팔", "구"
};
static const char *const NAT_UNIT_ATTR[10] = {
    "", "한", "두", "세", "네", "다섯", "여섯", "일곱", "여덟", "아홉"
};
static const char *const NAT_UNIT_NOUN[10] = {
    "", "하나", "둘", "셋", "넷", "다섯", "여섯", "일곱", "여덟", "아홉"
};
static const char *const NAT_TEN[10] = {
    "", "열", "스물", "서른", "마흔", "쉰", "예순", "일흔", "여든", "아흔"
};

static int app(ko_syl_vec *out, const char *utf8, uint8_t flags)
{
    return ko_append_utf8_hangul(out, (const uint8_t *)utf8, strlen(utf8), flags);
}

static int app_sino(ko_syl_vec *out, const char *utf8, uint8_t flags)
{
    return ko_append_utf8_hangul(out, (const uint8_t *)utf8, strlen(utf8),
                                 (uint8_t)(flags | KO_SYL_HANJA));
}

static int sino_chunk_9999(uint32_t v, ko_syl_vec *out, bool split_first)
{
    uint32_t th = v / 1000u;
    uint32_t hu = (v / 100u) % 10u;
    uint32_t te = (v / 10u) % 10u;
    uint32_t on = v % 10u;
    bool first = split_first;
    int rc = 0;

    if (th != 0) {
        if (th > 1) {
            rc = app_sino(out, SINO_DIG[th], first ? KO_SYL_WORD_SPLIT : 0);
            first = false;
        }
        if (rc == 0) {
            rc = app_sino(out, "천", first ? KO_SYL_WORD_SPLIT : 0);
            first = false;
        }
    }
    if (rc == 0 && hu != 0) {
        if (hu > 1) {
            rc = app_sino(out, SINO_DIG[hu], first ? KO_SYL_WORD_SPLIT : 0);
            first = false;
        }
        if (rc == 0) {
            rc = app_sino(out, "백", first ? KO_SYL_WORD_SPLIT : 0);
            first = false;
        }
    }
    if (rc == 0 && te != 0) {
        if (te > 1) {
            rc = app_sino(out, SINO_DIG[te], first ? KO_SYL_WORD_SPLIT : 0);
            first = false;
        }
        if (rc == 0) {
            rc = app_sino(out, "십", first ? KO_SYL_WORD_SPLIT : 0);
            first = false;
        }
    }
    if (rc == 0 && on != 0) {
        /* Sino compound ㄴ-insertion before 육(6) when preceded by 십/백/천/만/억/조 (16->심뉵, 26->이심뉵). */
        if (on == 6 && (th != 0 || hu != 0 || te != 0 || !first) && out->n > 0 && out->v[out->n - 1].T != 0)
            rc = app_sino(out, "뉵", first ? KO_SYL_WORD_SPLIT : 0);
        else
            rc = app_sino(out, SINO_DIG[on], first ? KO_SYL_WORD_SPLIT : 0);
    }
    return rc;
}

int ko_num_sino_word(uint64_t val, ko_syl_vec *out)
{
    uint64_t rem = val;
    uint32_t jo, eok, man, low;
    bool need_split = false;
    int rc = 0;

    if (val == 0)
        return app(out, "공", 0);

    jo  = (uint32_t)clarus_umod64(clarus_udiv64(rem, 1000000000000ULL), 10000ULL);
    eok = (uint32_t)clarus_umod64(clarus_udiv64(rem, 100000000ULL), 10000ULL);
    man = (uint32_t)clarus_umod64(clarus_udiv64(rem, 10000ULL), 10000ULL);
    low = (uint32_t)clarus_umod64(rem, 10000ULL);

    if (jo != 0) {
        rc = sino_chunk_9999(jo, out, need_split);
        if (rc == 0)
            rc = app_sino(out, "조", 0);
        need_split = true;
    }
    if (rc == 0 && eok != 0) {
        if (eok == 1)
            rc = app_sino(out, "일", need_split ? KO_SYL_WORD_SPLIT : 0);
        else
            rc = sino_chunk_9999(eok, out, need_split);
        if (rc == 0)
            rc = app_sino(out, "억", 0);
        need_split = true;
    }
    if (rc == 0 && man != 0) {
        if (man > 1)
            rc = sino_chunk_9999(man, out, need_split);
        else if (need_split)
            rc = app_sino(out, "일", KO_SYL_WORD_SPLIT);
        if (rc == 0)
            rc = app_sino(out, "만", 0);
        need_split = true;
    }
    if (rc == 0 && low != 0)
        rc = sino_chunk_9999(low, out, need_split);
    return rc;
}

int ko_num_native_attr(uint32_t val, ko_syl_vec *out)
{
    uint32_t t, u;
    int rc = 0;

    if (val == 0)
        return app(out, "공", KO_SYL_NATIVE_NUM);
    if (val >= 100)
        return ko_num_sino_word(val, out);
    if (val == 20)
        return app(out, "스무", KO_SYL_NATIVE_NUM);
    t = val / 10u;
    u = val % 10u;
    if (t != 0)
        rc = app(out, NAT_TEN[t], KO_SYL_NATIVE_NUM);
    if (rc == 0 && u != 0)
        rc = app(out, NAT_UNIT_ATTR[u], KO_SYL_NATIVE_NUM);
    return rc;
}

int ko_num_native_noun(uint32_t val, ko_syl_vec *out)
{
    uint32_t t, u;
    int rc = 0;

    if (val == 0)
        return app(out, "공", KO_SYL_NATIVE_NUM);
    if (val >= 100)
        return ko_num_sino_word(val, out);
    t = val / 10u;
    u = val % 10u;
    if (t != 0)
        rc = app(out, NAT_TEN[t], KO_SYL_NATIVE_NUM);
    if (rc == 0 && u != 0)
        rc = app(out, NAT_UNIT_NOUN[u], KO_SYL_NATIVE_NUM);
    return rc;
}

static bool is_particle_start(const uint32_t *cps, size_t n)
{
    static const char *const PFX[] = {
        "입니다", "이에요", "이야", "이다", "에서", "부터", "까지", "으로",
        "에", "은", "는", "이", "가", "을", "를", "로", "도", "만", "야", "째", "과", "와", "의"
    };
    if (n == 0)
        return true;
    if (!ko_is_hangul(cps[0]))
        return true;
    for (size_t i = 0; i < sizeof PFX / sizeof PFX[0]; i++) {
        const uint8_t *p = (const uint8_t *)PFX[i];
        size_t ulen = strlen(PFX[i]), pos = 0, idx = 0;
        bool ok = true;
        while (pos < ulen) {
            uint32_t c = ko_utf8_next(p, ulen, &pos);
            if (idx >= n || cps[idx] != c) {
                ok = false;
                break;
            }
            idx++;
        }
        if (ok && (idx == n || !ko_is_hangul(cps[idx])))
            return true;
    }
    return false;
}

static bool match_utf8_prefix(const uint32_t *cps, size_t n, const char *utf8)
{
    const uint8_t *p = (const uint8_t *)utf8;
    size_t ulen = strlen(utf8), pos = 0, idx = 0;

    while (pos < ulen) {
        uint32_t c = ko_utf8_next(p, ulen, &pos);
        if (idx >= n || cps[idx] != c)
            return false;
        idx++;
    }
    return is_particle_start(cps + idx, n - idx);
}

bool ko_is_native_counter(const uint32_t *cps, size_t n)
{
    /* Closed class of native Korean numeral classifiers (sohn-1999, martin-1992). */
    static const char *const NATIVE_COUNTERS[] = {
        "시간", "마리", "번째", "가지", "켤레", "자루", "군데", "포기", "그루", "마디", "송이",
        "덩어리", "모금",
        "개", "살", "명", "시", "병", "잔", "달", "곳", "채", "벌", "척", "쪽", "통", "겹", "짝"
    };
    if (n == 0 || !ko_is_hangul(cps[0]))
        return false;
    for (size_t i = 0; i < sizeof NATIVE_COUNTERS / sizeof NATIVE_COUNTERS[0]; i++) {
        if (match_utf8_prefix(cps, n, NATIVE_COUNTERS[i]))
            return true;
    }
    return false;
}

static bool is_hour_counter_only(const uint32_t *cps, size_t n)
{
    return n >= 1 && cps[0] == 0xC2DCu /* 시 */ && is_particle_start(cps + 1, n - 1);
}

static bool is_month_counter(const uint32_t *cps, size_t n)
{
    return n >= 1 && cps[0] == 0xC6D4u /* 월 */ && is_particle_start(cps + 1, n - 1);
}

static bool is_won_counter(const uint32_t *cps, size_t n)
{
    return n >= 1 && cps[0] == 0xC6D0u /* 원 */ && is_particle_start(cps + 1, n - 1);
}

static size_t parse_raw_digits(const uint32_t *cps, size_t n, uint64_t *val, bool *overflow)
{
    size_t i = 0;
    uint64_t v = 0;

    *overflow = false;
    while (i < n && ko_is_ascii_digit(cps[i])) {
        uint64_t d = (uint64_t)(cps[i] - '0');
        if (v > (1000000000000000ULL - d) / 10ULL)
            *overflow = true;
        else
            v = v * 10ULL + d;
        i++;
    }
    *val = v;
    return i;
}

/* Parses digits with optional strict thousands grouping commas (e.g. 1,234,567). */
static size_t parse_grouped_int(const uint32_t *cps, size_t n, uint64_t *val, bool *overflow)
{
    size_t i = 0;
    uint64_t v = 0;

    *overflow = false;
    if (n == 0 || !ko_is_ascii_digit(cps[0]))
        return 0;
    while (i < n && ko_is_ascii_digit(cps[i])) {
        uint64_t d = (uint64_t)(cps[i] - '0');
        if (v > (1000000000000000ULL - d) / 10ULL)
            *overflow = true;
        else
            v = v * 10ULL + d;
        i++;
    }
    while (i + 3 < n && cps[i] == ',' &&
           ko_is_ascii_digit(cps[i + 1]) && ko_is_ascii_digit(cps[i + 2]) &&
           ko_is_ascii_digit(cps[i + 3]) &&
           (i + 4 >= n || !ko_is_ascii_digit(cps[i + 4]))) {
        for (size_t j = 1; j <= 3; j++) {
            uint64_t d = (uint64_t)(cps[i + j] - '0');
            if (v > (1000000000000000ULL - d) / 10ULL)
                *overflow = true;
            else
                v = v * 10ULL + d;
        }
        i += 4;
    }
    *val = v;
    return i;
}

static int emit_digits_individually(const uint32_t *cps, size_t n, ko_syl_vec *out, bool split_each)
{
    for (size_t i = 0; i < n; i++) {
        uint8_t fl = (split_each && i > 0) ? KO_SYL_WORD_SPLIT : 0;
        int rc = app(out, SINO_DIG[cps[i] - '0'], fl);
        if (rc != 0)
            return rc;
    }
    return 0;
}

static size_t try_date(const uint32_t *cps, size_t n, ko_syl_vec *out)
{
    size_t p1 = 0, p2, p3;
    uint32_t sep;
    uint64_t yr = 0, mo = 0, dy = 0;
    bool ov = false;
    int rc;

    while (p1 < n && p1 < 4 && ko_is_ascii_digit(cps[p1])) {
        yr = yr * 10 + (uint64_t)(cps[p1] - '0');
        p1++;
    }
    if (p1 != 4 || p1 >= n)
        return 0;
    sep = cps[p1];
    if (sep != '-' && sep != '.' && sep != '/')
        return 0;
    p2 = p1 + 1;
    while (p2 < n && p2 - (p1 + 1) < 2 && ko_is_ascii_digit(cps[p2])) {
        mo = mo * 10 + (uint64_t)(cps[p2] - '0');
        p2++;
    }
    if (p2 == p1 + 1 || p2 >= n || cps[p2] != sep)
        return 0;
    p3 = p2 + 1;
    while (p3 < n && p3 - (p2 + 1) < 2 && ko_is_ascii_digit(cps[p3])) {
        dy = dy * 10 + (uint64_t)(cps[p3] - '0');
        p3++;
    }
    if (p3 == p2 + 1 || (p3 < n && (ko_is_ascii_digit(cps[p3]) || cps[p3] == sep)))
        return 0;
    (void)ov;
    if (mo < 1 || mo > 12 || dy < 1 || dy > 31)
        return 0;

    if ((rc = ko_num_sino_word(yr, out)) != 0 || (rc = app(out, "년", 0)) != 0)
        return 0;
    if (mo == 6)
        rc = app(out, "유", KO_SYL_WORD_SPLIT);
    else if (mo == 10)
        rc = app(out, "시", KO_SYL_WORD_SPLIT);
    else {
        size_t before = out->n;
        rc = ko_num_sino_word(mo, out);
        if (rc == 0 && out->n > before)
            out->v[before].flags |= KO_SYL_WORD_SPLIT;
    }
    if (rc == 0)
        rc = app(out, "월", 0);
    if (rc == 0) {
        size_t before = out->n;
        rc = ko_num_sino_word(dy, out);
        if (rc == 0 && out->n > before)
            out->v[before].flags |= KO_SYL_WORD_SPLIT;
    }
    if (rc == 0)
        rc = app(out, "일", 0);
    return rc == 0 ? p3 : 0;
}

static size_t try_time(const uint32_t *cps, size_t n, ko_syl_vec *out)
{
    size_t i = 0, j;
    uint32_t hr = 0, mn = 0;
    int rc = 0;

    while (i < n && i < 2 && ko_is_ascii_digit(cps[i])) {
        hr = hr * 10u + (cps[i] - '0');
        i++;
    }
    if (i == 0 || i >= n || cps[i] != ':')
        return 0;
    j = i + 1;
    while (j < n && j - (i + 1) < 2 && ko_is_ascii_digit(cps[j])) {
        mn = mn * 10u + (cps[j] - '0');
        j++;
    }
    if (j - (i + 1) != 2 || (j < n && (ko_is_ascii_digit(cps[j]) || cps[j] == ':')))
        return 0;
    if (hr > 23 || mn > 59)
        return 0;

    if (hr >= 1 && hr <= 12)
        rc = ko_num_native_attr(hr, out);
    else if (hr >= 13)
        rc = ko_num_sino_word(hr, out);
    /* hr == 0 omits 0 or emits 시 (matching 00:00 -> [.Si]) unless mn > 0 where 공시 or 시 */
    if (rc == 0)
        rc = app(out, "시", 0);
    if (rc == 0 && mn > 0) {
        size_t before = out->n;
        rc = ko_num_sino_word(mn, out);
        if (rc == 0 && out->n > before)
            out->v[before].flags |= KO_SYL_WORD_SPLIT;
        if (rc == 0)
            rc = app(out, "분", 0);
    }
    return rc == 0 ? j : 0;
}

static size_t try_phone(const uint32_t *cps, size_t n, ko_syl_vec *out)
{
    size_t i = 0, g = 0, pos = 0;
    size_t start[3], len[3];

    while (i < n && g < 3) {
        start[g] = i;
        while (i < n && ko_is_ascii_digit(cps[i]))
            i++;
        len[g] = i - start[g];
        if (len[g] < 2 || len[g] > 4)
            return 0;
        g++;
        if (i < n && cps[i] == '-')
            i++;
        else
            break;
    }
    if (g != 3 || (i < n && (cps[i] == '-' || ko_is_ascii_digit(cps[i]))))
        return 0;
    for (size_t k = 0; k < 3; k++) {
        for (size_t d = 0; d < len[k]; d++) {
            uint8_t fl = (pos > 0) ? KO_SYL_WORD_SPLIT : 0;
            /* Phone formatting links last digit of middle group cleanly or separates digits */
            if (k == 1 && d == len[k] - 1) {
                if (app(out, SINO_DIG[cps[start[k] + d] - '0'], fl) != 0)
                    return 0;
                if (app(out, "에", 0) != 0)
                    return 0;
            } else {
                if (app(out, SINO_DIG[cps[start[k] + d] - '0'], fl) != 0)
                    return 0;
            }
            pos++;
        }
    }
    return i;
}

static int currency_utf8(const ko_tables *tb, const char *iso, const char *fallback_utf8,
                         ko_syl_vec *out, bool split)
{
    if (tb->cldr_cur != NULL) {
        char key[16];
        int row;
        snprintf(key, sizeof key, "%s:name:-", iso);
        row = clarus_pk_table_find(tb->cldr_cur, tb->cldr_cur_n, key, strlen(key));
        if (row >= 0) {
            size_t len = 0;
            const uint8_t *cell = clarus_pk_table_cell(tb->cldr_cur, tb->cldr_cur_n, (uint32_t)row, 1, &len);
            if (cell != NULL && len > 0) {
                /* For USD "미국 달러", KRW "대한민국 원" etc., check if concise currency word preferred;
                   use fallback concise unit word when prefix currency symbol appears. */
                (void)cell;
            }
        }
    }
    return app(out, fallback_utf8, split ? KO_SYL_WORD_SPLIT : 0);
}

size_t ko_try_number_span(const ko_tables *tb, const uint32_t *cps, size_t n,
                          ko_syl_vec *out, bool *need_split_word)
{
    size_t used;
    uint32_t cur_sym = 0;
    bool negative = false;
    size_t idx = 0;
    uint64_t int_val = 0;
    bool ov = false;
    size_t frac_start = 0, frac_len = 0;

    *need_split_word = false;
    if (n == 0)
        return 0;

    /* Currency prefix: $, ₩, €, £, ¥ followed by digit */
    if ((cps[0] == '$' || cps[0] == 0x20A9u || cps[0] == 0x20ACu ||
         cps[0] == 0x00A3u || cps[0] == 0x00A5u) && n > 1 && ko_is_ascii_digit(cps[1])) {
        cur_sym = cps[0];
        idx = 1;
    } else if (cps[0] == '-' && n > 1 && ko_is_ascii_digit(cps[1])) {
        negative = true;
        idx = 1;
    }

    if (idx >= n || !ko_is_ascii_digit(cps[idx]))
        return 0;

    if (!negative && cur_sym == 0) {
        if ((used = try_date(cps, n, out)) > 0)
            return used;
        if ((used = try_time(cps, n, out)) > 0)
            return used;
        if ((used = try_phone(cps, n, out)) > 0)
            return used;
    }

    /* Leading zero multi-digit numeric string (e.g. 007, 012) read digit-by-digit unless decimal */
    if (!negative && cur_sym == 0 && n - idx > 1 && cps[idx] == '0' && ko_is_ascii_digit(cps[idx + 1])) {
        used = parse_raw_digits(cps + idx, n - idx, &int_val, &ov);
        if (emit_digits_individually(cps + idx, used, out, true) != 0)
            return 0;
        return idx + used;
    }

    used = parse_grouped_int(cps + idx, n - idx, &int_val, &ov);
    if (used == 0)
        return 0;
    idx += used;

    /* Optional decimal part .DDDD */
    if (idx + 1 < n && cps[idx] == '.' && ko_is_ascii_digit(cps[idx + 1])) {
        frac_start = idx + 1;
        while (idx + 1 + frac_len < n && ko_is_ascii_digit(cps[idx + 1 + frac_len]))
            frac_len++;
        idx += 1 + frac_len;
    }

    if (negative) {
        if (app(out, "마이너스", 0) != 0)
            return 0;
        *need_split_word = true;
    }

    if (ov || (used > 16 && frac_len == 0)) {
        if (emit_digits_individually(cps + (idx - used), used, out, true) != 0)
            return 0;
        return idx;
    }

    /* Prefix currency formatting ($12.34 -> 십이 달러 삼십사 센트) */
    if (cur_sym != 0) {
        size_t before = out->n;
        if (ko_num_sino_word(int_val, out) != 0)
            return 0;
        if (*need_split_word && out->n > before)
            out->v[before].flags |= KO_SYL_WORD_SPLIT;
        if (cur_sym == '$') {
            if (currency_utf8(tb, "USD", "달러", out, true) != 0)
                return 0;
            if (frac_len > 0) {
                uint64_t cents = 0;
                for (size_t d = 0; d < frac_len && d < 2; d++)
                    cents = cents * 10 + (uint64_t)(cps[frac_start + d] - '0');
                if (frac_len == 1)
                    cents *= 10;
                if (cents > 0) {
                    size_t cb = out->n;
                    if (ko_num_sino_word(cents, out) != 0)
                        return 0;
                    if (out->n > cb)
                        out->v[cb].flags |= KO_SYL_WORD_SPLIT;
                    if (app(out, "센트", KO_SYL_WORD_SPLIT) != 0)
                        return 0;
                }
            }
            return idx;
        }
        const char *cname = cur_sym == 0x20A9u ? "원"
                          : cur_sym == 0x20ACu ? "유로"
                          : cur_sym == 0x00A3u ? "파운드" : "엔";
        if (frac_len > 0) {
            if (app(out, "점", 0) != 0)
                return 0;
            if (emit_digits_individually(cps + frac_start, frac_len, out, true) != 0)
                return 0;
        }
        if (app(out, cname, KO_SYL_WORD_SPLIT) != 0)
            return 0;
        return idx;
    }

    /* Decimal without currency: 0.5 -> 영점 오, 3.14 -> 삼점 일사 */
    if (frac_len > 0) {
        if (int_val == 0) {
            if (app(out, "영", *need_split_word ? KO_SYL_WORD_SPLIT : 0) != 0)
                return 0;
        } else {
            size_t before = out->n;
            if (ko_num_sino_word(int_val, out) != 0)
                return 0;
            if (*need_split_word && out->n > before)
                out->v[before].flags |= KO_SYL_WORD_SPLIT;
        }
        if (app(out, "점", 0) != 0)
            return 0;
        if (emit_digits_individually(cps + frac_start, frac_len, out, false) != 0)
            return 0;
        if (out->n > 0)
            out->v[out->n - frac_len].flags |= KO_SYL_WORD_SPLIT;
        /* Trailing % or ℃ directly after decimal */
        if (idx < n && cps[idx] == '%') {
            if (app(out, "퍼센트", KO_SYL_WORD_SPLIT) != 0)
                return 0;
            return idx + 1;
        }
        if (idx < n && cps[idx] == 0x2103u) {
            if (app(out, "도씨", KO_SYL_WORD_SPLIT) != 0)
                return 0;
            return idx + 1;
        }
        return idx;
    }

    /* Integer optionally followed immediately by %, ℃, counter, month, hour, or won */
    if (idx < n && cps[idx] == '%') {
        size_t before = out->n;
        if (ko_num_sino_word(int_val, out) != 0)
            return 0;
        if (*need_split_word && out->n > before)
            out->v[before].flags |= KO_SYL_WORD_SPLIT;
        if (app(out, "퍼센트", KO_SYL_WORD_SPLIT) != 0)
            return 0;
        return idx + 1;
    }
    if (idx < n && cps[idx] == 0x2103u) {
        size_t before = out->n;
        if (ko_num_sino_word(int_val, out) != 0)
            return 0;
        if (*need_split_word && out->n > before)
            out->v[before].flags |= KO_SYL_WORD_SPLIT;
        if (app(out, "도씨", KO_SYL_WORD_SPLIT) != 0)
            return 0;
        return idx + 1;
    }

    if (!negative && idx < n && is_hour_counter_only(cps + idx, n - idx)) {
        if (int_val >= 1 && int_val <= 12) {
            if (ko_num_native_attr((uint32_t)int_val, out) != 0)
                return 0;
        } else if (int_val >= 13 && int_val <= 19) {
            uint32_t u = (uint32_t)(int_val - 10);
            const char *unit = (u <= 4) ? NAT_UNIT_ATTR[u] : NAT_UNIT_NOUN[u];
            if (app(out, "십", 0) != 0 || app(out, unit, KO_SYL_NATIVE_NUM) != 0)
                return 0;
        } else if (int_val >= 20 && int_val <= 24) {
            if (ko_num_native_attr((uint32_t)int_val, out) != 0)
                return 0;
        } else {
            if (ko_num_sino_word(int_val, out) != 0)
                return 0;
        }
        *need_split_word = true;
        return idx;
    }

    if (!negative && idx < n && is_month_counter(cps + idx, n - idx)) {
        if (int_val == 6) {
            if (app(out, "유", 0) != 0)
                return 0;
        } else if (int_val == 10) {
            if (app(out, "시", 0) != 0)
                return 0;
        } else {
            if (ko_num_sino_word(int_val, out) != 0)
                return 0;
        }
        *need_split_word = true;
        return idx;
    }

    if (!negative && idx < n && ko_is_native_counter(cps + idx, n - idx) &&
        int_val >= 1 && int_val <= 99) {
        if (ko_num_native_attr((uint32_t)int_val, out) != 0)
            return 0;
        *need_split_word = true;
        return idx;
    }

    if (!negative && idx < n && is_won_counter(cps + idx, n - idx)) {
        if (ko_num_sino_word(int_val, out) != 0)
            return 0;
        *need_split_word = true;
        return idx;
    }

    {
        size_t before = out->n;
        if (ko_num_sino_word(int_val, out) != 0)
            return 0;
        if (*need_split_word && out->n > before)
            out->v[before].flags |= KO_SYL_WORD_SPLIT;
        if (idx < n && (ko_is_hangul(cps[idx]) || ko_is_ascii_alpha(cps[idx])))
            *need_split_word = true;
    }
    return idx;
}
