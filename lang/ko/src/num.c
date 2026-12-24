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

static const uint16_t SINO_DIG[] = { u'공', u'일', u'이', u'삼', u'사', u'오', u'육', u'칠', u'팔', u'구' };

static int app(ko_syl_vec *out, const char *utf8, uint8_t flags)
{
    return ko_append_utf8_hangul(out, (const uint8_t *)utf8, strlen(utf8), flags);
}

static int sino(ko_syl_vec *out, uint16_t syllable, bool split)
{
    return ko_syl_push_cp(out, syllable, KO_SYL_HANJA | (split ? KO_SYL_WORD_SPLIT : 0));
}

/* One four-digit group. Omit one before a place name (천, 백, 십).
   Only the first syllable of a new group receives the word break. */
static int sino_chunk_9999(uint32_t v, ko_syl_vec *out, bool split)
{
    static const uint16_t place[] = { u'천', u'백', u'십' };
    const uint32_t digit[] = { v / 1000, v / 100 % 10, v / 10 % 10 };
    for (size_t i = 0; i < CLARUS_COUNT(place); i++) {
        if (digit[i] == 0)
            continue;
        if (digit[i] > 1) {
            int rc = sino(out, SINO_DIG[digit[i]], split);
            if (rc)
                return rc;
            split = false;
        }
        int rc = sino(out, place[i], split);
        if (rc)
            return rc;
        split = false;
    }

    /* Insert ㄴ in 육 after a final consonant inside the same word. */
    unsigned units = v % 10;
    if (!units)
        return 0;
    bool insert = units == 6 && !split && out->n && out->v[out->n - 1].T;
    return sino(out, insert ? u'뉵' : SINO_DIG[units], split);
}

int ko_num_sino_word(uint64_t val, ko_syl_vec *out)
{
    static const uint16_t scale[] = { 0, u'만', u'억', u'조' };
    uint32_t group[CLARUS_COUNT(scale)];
    if (val == 0)
        return ko_syl_push_cp(out, SINO_DIG[0], 0);
    for (size_t i = 0; i < CLARUS_COUNT(group); i++) {
        group[i] = (uint32_t)clarus_umod64(val, 10000);
        val = clarus_udiv64(val, 10000);
    }

    bool split = false;
    for (size_t i = CLARUS_COUNT(group); i-- > 0;) {
        if (!group[i])
            continue;
        /* Leading 만 stands alone. A later 일만 keeps the digit. */
        if (scale[i] != u'만' || group[i] != 1 || split) {
            int rc = sino_chunk_9999(group[i], out, split);
            if (rc)
                return rc;
        }
        if (scale[i]) {
            int rc = sino(out, scale[i], false);
            if (rc)
                return rc;
        }
        split = true;
    }
    return 0;
}

/* Before a counter, one to four take short forms. Five to nine
   keep the noun form, including in the mixed hour readings. */
static const char *native_unit(unsigned u, bool attributive)
{
    static const char noun[][7] = {
        "", "하나", "둘", "셋", "넷", "다섯", "여섯", "일곱", "여덟", "아홉"
    };
    static const char short_form[][4] = { "", "한", "두", "세", "네" };
    return attributive && u < CLARUS_COUNT(short_form) ? short_form[u] : noun[u];
}

static int native_number(uint32_t val, ko_syl_vec *out, bool attributive)
{
    static const char tens[][7] = {
        "", "열", "스물", "서른", "마흔", "쉰", "예순", "일흔", "여든", "아흔"
    };
    if (val == 0)
        return app(out, "공", KO_SYL_NATIVE_NUM);
    if (val >= 100)
        return ko_num_sino_word(val, out);
    if (attributive && val == 20)
        return app(out, "스무", KO_SYL_NATIVE_NUM);

    unsigned t = val / 10, u = val % 10;
    int rc = t ? app(out, tens[t], KO_SYL_NATIVE_NUM) : 0;
    if (!rc && u)
        rc = app(out, native_unit(u, attributive), KO_SYL_NATIVE_NUM);
    return rc;
}

int ko_num_native_attr(uint32_t val, ko_syl_vec *out)
{
    return native_number(val, out, true);
}

int ko_num_native_noun(uint32_t val, ko_syl_vec *out)
{
    return native_number(val, out, false);
}

/* Lists of one to three Hangul syllables, zero-padded. Match directly
   against decoded text, without converting each candidate from UTF-8. */
enum { ENDING_MAX = 3 };
typedef uint16_t ending[ENDING_MAX + 1];

static size_t prefix(const uint32_t *cps, size_t n, const ending word)
{
    size_t i = 0;
    while (i < ENDING_MAX && word[i]) {
        if (i == n || cps[i] != word[i])
            return 0;
        i++;
    }
    return i;
}

static bool particle(const uint32_t *cps, size_t n)
{
    static const ending particles[] = {
        u"입니다", u"이에요", u"이야", u"이다", u"에서", u"부터", u"까지", u"으로",
        u"에", u"은", u"는", u"이", u"가", u"을", u"를", u"로", u"도", u"만", u"야", u"째", u"과", u"와", u"의"
    };
    if (!n || n > ENDING_MAX)
        return false;
    for (size_t i = 0; i < CLARUS_COUNT(particles); i++)
        if (prefix(cps, n, particles[i]) == n)
            return true;
    return false;
}

/* After a counter the particle is optional, and ends at the next
   non-Hangul character. Splitting a unit requires an exact particle. */
static bool is_particle_start(const uint32_t *cps, size_t n)
{
    size_t len = 0;
    while (len < n && len <= ENDING_MAX && ko_is_hangul(cps[len]))
        len++;
    return !len || particle(cps, len);
}

size_t ko_split_unit_particle(const uint32_t *cps, size_t n)
{
    static const ending units[] = {
        u"피트", u"미터", u"킬로", u"센티", u"달러", u"유로",
        u"년", u"월", u"일", u"시", u"분", u"초", u"개", u"살", u"달", u"권", u"장", u"대", u"번", u"층", u"도", u"원"
    };
    for (size_t i = 0; i < CLARUS_COUNT(units); i++) {
        size_t used = prefix(cps, n, units[i]);
        if (used && particle(cps + used, n - used))
            return used;
    }
    return 0;
}

bool ko_is_native_counter(const uint32_t *cps, size_t n)
{
    /* Closed class of native Korean numeral classifiers (Sohn 1999, Martin 1992). */
    static const ending counters[] = {
        u"시간", u"마리", u"번째", u"가지", u"켤레", u"자루", u"군데", u"포기", u"그루", u"마디", u"송이",
        u"덩어리", u"모금",
        u"개", u"살", u"명", u"시", u"병", u"잔", u"달", u"곳", u"채", u"벌", u"척", u"쪽", u"통", u"겹", u"짝"
    };
    if (!n || !ko_is_hangul(cps[0]))
        return false;
    for (size_t i = 0; i < CLARUS_COUNT(counters); i++) {
        size_t used = prefix(cps, n, counters[i]);
        if (used && is_particle_start(cps + used, n - used))
            return true;
    }
    return false;
}

static bool is_hour_counter_only(const uint32_t *cps, size_t n)
{
    return n >= 1 && cps[0] == u'시' && is_particle_start(cps + 1, n - 1);
}

static bool is_month_counter(const uint32_t *cps, size_t n)
{
    return n >= 1 && cps[0] == u'월' && is_particle_start(cps + 1, n - 1);
}

static bool is_won_counter(const uint32_t *cps, size_t n)
{
    return n >= 1 && cps[0] == u'원' && is_particle_start(cps + 1, n - 1);
}

/* The accumulated value stays at or below 10^15, so even one more
   decimal digit fits in uint64_t. Retain the last value on overflow. */
static uint64_t append_digit(uint64_t v, uint32_t cp, bool *overflow)
{
    uint64_t next = 10 * v + (cp - '0');
    if (next <= 1000000000000000ULL)
        return next;
    *overflow = true;
    return v;
}

static size_t parse_raw_digits(const uint32_t *cps, size_t n, uint64_t *val, bool *overflow)
{
    size_t i = 0;
    uint64_t v = 0;

    *overflow = false;
    while (i < n && ko_is_ascii_digit(cps[i]))
        v = append_digit(v, cps[i++], overflow);
    *val = v;
    return i;
}

/* Parses digits with optional strict thousands grouping commas (e.g. 1,234,567). */
static size_t parse_grouped_int(const uint32_t *cps, size_t n, uint64_t *val,
                                bool *overflow, size_t *digits)
{
    uint64_t v;
    size_t i = parse_raw_digits(cps, n, &v, overflow);
    *digits = i;
    if (!i)
        return 0;
    while (i + 3 < n && cps[i] == ',' &&
           ko_is_ascii_digit(cps[i + 1]) && ko_is_ascii_digit(cps[i + 2]) &&
           ko_is_ascii_digit(cps[i + 3]) &&
           (i + 4 >= n || !ko_is_ascii_digit(cps[i + 4]))) {
        for (size_t j = 1; j <= 3; j++)
            v = append_digit(v, cps[i + j], overflow);
        *digits += 3;
        i += 4;
    }
    *val = v;
    return i;
}

static int emit_digits_individually(const uint32_t *cps, size_t n, ko_syl_vec *out, bool split_each)
{
    for (size_t i = 0; i < n; i++) {
        uint32_t d = cps[i] - '0';
        if (d >= CLARUS_COUNT(SINO_DIG))
            continue;  /* Thousands separators in a grouped integer. */
        uint8_t fl = (split_each && i > 0) ? KO_SYL_WORD_SPLIT : 0;
        int rc = ko_syl_push_cp(out, SINO_DIG[d], fl);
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
                if (ko_syl_push_cp(out, SINO_DIG[cps[start[k] + d] - '0'], fl) != 0)
                    return 0;
                if (app(out, "에", 0) != 0)
                    return 0;
            } else {
                if (ko_syl_push_cp(out, SINO_DIG[cps[start[k] + d] - '0'], fl) != 0)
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

    const uint32_t *integer = cps + idx;
    size_t digits;
    used = parse_grouped_int(integer, n - idx, &int_val, &ov, &digits);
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

    if (ov || (digits > 16 && frac_len == 0)) {
        /* idx has advanced past any fraction. Spell just the integer
           here and let the usual decimal reader handle the rest. */
        if (emit_digits_individually(integer, used, out, true) != 0)
            return 0;
        if (!frac_len)
            return idx;
    } else if (cur_sym != 0) {
        /* Prefix currency formatting ($12.34 -> 십이 달러 삼십사 센트) */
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
    } else if (frac_len > 0) {
        /* Decimal without currency: 0.5 -> 영점 오, 3.14 -> 삼점 일사 */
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
    }

    if (frac_len > 0) {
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
            const char *unit = native_unit(u, true);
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
