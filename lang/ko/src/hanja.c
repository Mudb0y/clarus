/*
 * lang/ko/src/hanja.c -- Sino-Korean Hanja lookup and initial-sound rule (두음법칙).
 *
 * Reads `table/hanja` (derived from Unihan_Readings.txt) and applies Standard Korean
 * Orthography (한글 맞춤법, nikl-orthography) 두음법칙 at word-initial position as well as the
 * Sino-Korean 不 (불/부) alternation before dental/palatal initials.
 */
#include <stdio.h>

#include "ko.h"

static bool is_palatal_v(uint8_t V)
{
    /* ㅑ(2), ㅕ(6), ㅖ(7), ㅛ(12), ㅠ(17), ㅣ(20) */
    return V == 2 || V == 6 || V == 7 || V == 12 || V == 17 || V == 20;
}

uint32_t ko_hanja_base(const ko_tables *tb, uint32_t cp)
{
    char key[5];
    int row;
    size_t n = 0;
    const uint8_t *cell;
    uint32_t v = 0;

    if (tb->hanja == NULL || cp > 0xFFFFu)
        return 0;
    snprintf(key, sizeof key, "%04X", (unsigned)cp);
    row = clarus_pk_table_find(tb->hanja, tb->hanja_n, key, 4);
    if (row < 0)
        return 0;
    cell = clarus_pk_table_cell(tb->hanja, tb->hanja_n, (uint32_t)row, 1, &n);
    for (size_t i = 0; cell != NULL && i < n; i++) {
        int c = cell[i];
        v = v * 16u + (uint32_t)(c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10);
    }
    return v;
}

int ko_hanja_convert(const ko_tables *tb, const uint32_t *cps, size_t n, ko_syl_vec *out)
{
    size_t start = out->n;

    for (size_t i = 0; i < n; i++) {
        uint32_t hg = ko_hanja_base(tb, cps[i]);
        if (!ko_is_hangul(hg))
            continue;
        uint32_t x = hg - 0xAC00u;
        uint8_t L = (uint8_t)(x / (21u * 28u));
        uint8_t V = (uint8_t)((x % (21u * 28u)) / 28u);
        uint8_t T = (uint8_t)(x % 28u);

        /* Word-initial 두음법칙 on the first converted Hanja syllable (nikl-orthography). */
        if (out->n == start) {
            if (L == 5 && is_palatal_v(V))      /* ㄹ + y/i -> ㅇ */
                L = 11;
            else if (L == 5)                    /* ㄹ + other -> ㄴ */
                L = 2;
            else if (L == 2 && is_palatal_v(V)) /* ㄴ + y/i -> ㅇ */
                L = 11;
        }

        int rc = ko_syl_push(out, L, V, T, KO_SYL_HANJA);
        if (rc != 0)
            return rc;

        /* Sino-Korean 不 (U+4E0D, 불) -> 부 before ㄷ(3) or ㅈ(12) onset. */
        if (out->n - start >= 2 && cps[i - 1] == 0x4E0Du) {
            ko_syl *prev = &out->v[out->n - 2];
            if (prev->T == 8 && (L == 3 || L == 12)) {
                prev->T = 0;
                prev->raw_cp = (uint16_t)(0xAC00u + (prev->L * 21u + prev->V) * 28u);
            }
        }
        /* Sino-Korean 六月 -> 유월, 十月 -> 시월 (nikl-orthography). */
        if (out->n - start >= 2 && cps[i] == 0x6708u &&
            (cps[i - 1] == 0x516Du || cps[i - 1] == 0x5341u)) {
            ko_syl *prev = &out->v[out->n - 2];
            prev->T = 0;
            prev->raw_cp = (uint16_t)(0xAC00u + (prev->L * 21u + prev->V) * 28u);
        }
    }
    return 0;
}
