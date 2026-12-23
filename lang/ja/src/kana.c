/*
 * lang/ja/src/kana.c -- Japanese kana-to-mora phonological conversion.
 *
 * Maps hiragana and katakana to Clarus phoneme morae (Vance 2008, ch. 2 & 5; Labrune 2012, ch. 2):
 * palatalized `i`-row + small `ya`/`yu`/`yo` (sh/ch/j absorb `y`), small-vowel substitutions
 * (`fa`, `ti`, `she`, `va`), non-fusing `u`/`ku`/`gu`/etc. two-mora combinations, standalone small
 * kana fallback, long-vowel lengthening mark, geminate small `tsu` (dropped if no following onset),
 * and moraic nasal `n`.
 */
#include <string.h>

#include "base/scratch.h"
#include "ja.h"

int ja_ids_open(const clarus_langdata *L, ja_ids *ids)
{
#define JA_NAME(symbol) [JA_##symbol] = #symbol,
    static const char names[JA_PHONE_COUNT][3] = { JA_PHONES(JA_NAME) };
#undef JA_NAME
    ids->ph[JA_none] = -1;
    for (unsigned i = 1; i < JA_PHONE_COUNT; i++) {
        int id = clarus_langdata_phoneme(L, (const uint8_t *)names[i], strlen(names[i]));
        if (id < 0)
            return CLARUS_E_DATA;
        ids->ph[i] = (int16_t)id;
    }
    return 0;
}

bool ja_is_kana(uint32_t c) { return (c >= 0x3041 && c <= 0x3096) || (c >= 0x30A1 && c <= 0x30FA) || c == 0x30FC; }

bool ja_is_kanji(uint32_t c)
{
    return (c >= 0x4E00 && c <= 0x9FFF) || (c >= 0x3400 && c <= 0x4DBF) || (c >= 0xF900 && c <= 0xFAFF) ||
           c == 0x3005 || c == 0x3007;
}

/* The katakana of a kana letter (hiragana moved to the katakana block). */
static uint32_t to_kata(uint32_t c) { return c >= 0x3041 && c <= 0x3096 ? c + 0x60 : c; }

typedef struct kana_val {
    uint8_t onset, vowel;     /* slots in ja_ids, JA_none for no onset */
    bool small;               /* joins a preceding mora when allowed */
} kana_val;

/* Hiragana uses the same readings after to_kata. A small kana on
   its own sounds like the corresponding full-size vowel or glide.
   Historical wi, we and wo use i, e and o. Vu has a b onset. */
static kana_val reading(uint32_t kana)
{
#define K(letter, c, v) [letter - u'ァ'] = { JA_##c, JA_##v, false }
#define SMALL(letter, c, v) [letter - u'ァ'] = { JA_##c, JA_##v, true }
    static const kana_val table[] = {
        K(u'ア', none, a), K(u'イ', none, i), K(u'ウ', none, u), K(u'エ', none, e), K(u'オ', none, o),
        K(u'カ', k, a), K(u'キ', k, i), K(u'ク', k, u), K(u'ケ', k, e), K(u'コ', k, o),
        K(u'ガ', g, a), K(u'ギ', g, i), K(u'グ', g, u), K(u'ゲ', g, e), K(u'ゴ', g, o),
        K(u'サ', s, a), K(u'シ', S, i), K(u'ス', s, u), K(u'セ', s, e), K(u'ソ', s, o),
        K(u'ザ', z, a), K(u'ジ', dZ, i), K(u'ズ', z, u), K(u'ゼ', z, e), K(u'ゾ', z, o),
        K(u'タ', t, a), K(u'チ', tS, i), K(u'ツ', ts, u), K(u'テ', t, e), K(u'ト', t, o),
        K(u'ダ', d, a), K(u'ヂ', dZ, i), K(u'ヅ', z, u), K(u'デ', d, e), K(u'ド', d, o),
        K(u'ナ', n, a), K(u'ニ', n, i), K(u'ヌ', n, u), K(u'ネ', n, e), K(u'ノ', n, o),
        K(u'ハ', h, a), K(u'ヒ', h, i), K(u'フ', f, u), K(u'ヘ', h, e), K(u'ホ', h, o),
        K(u'バ', b, a), K(u'ビ', b, i), K(u'ブ', b, u), K(u'ベ', b, e), K(u'ボ', b, o),
        K(u'パ', p, a), K(u'ピ', p, i), K(u'プ', p, u), K(u'ペ', p, e), K(u'ポ', p, o),
        K(u'マ', m, a), K(u'ミ', m, i), K(u'ム', m, u), K(u'メ', m, e), K(u'モ', m, o),
        K(u'ヤ', y, a), K(u'ユ', y, u), K(u'ヨ', y, o),
        K(u'ラ', r, a), K(u'リ', r, i), K(u'ル', r, u), K(u'レ', r, e), K(u'ロ', r, o),
        K(u'ワ', w, a), K(u'ヰ', none, i), K(u'ヱ', none, e), K(u'ヲ', none, o),
        K(u'ヴ', b, u), K(u'ヵ', k, a), K(u'ヶ', k, e),
        K(u'ヷ', b, a), K(u'ヸ', b, i), K(u'ヹ', b, e), K(u'ヺ', b, o),
        SMALL(u'ァ', none, a), SMALL(u'ィ', none, i), SMALL(u'ゥ', none, u),
        SMALL(u'ェ', none, e), SMALL(u'ォ', none, o), SMALL(u'ヮ', none, a),
        SMALL(u'ャ', y, a),    SMALL(u'ュ', y, u),    SMALL(u'ョ', y, o),
    };
#undef SMALL
#undef K
    uint32_t index = kana - u'ァ';
    return index < sizeof table / sizeof table[0] ? table[index] : (kana_val){0};
}

static int add(ja_mora *out, size_t cap, size_t *n, int kind, int16_t p0, int16_t p1, int16_t p2)
{
    if (*n >= cap)
        return CLARUS_E_LIMIT;
    ja_mora *m = &out[(*n)++];
    m->kind = (uint8_t)kind;
    m->nph = 0;
    if (p0 >= 0) m->ph[m->nph++] = p0;
    if (p1 >= 0) m->ph[m->nph++] = p1;
    if (p2 >= 0) m->ph[m->nph++] = p2;
    return 0;
}

int ja_kana_morae(const ja_ids *ids, const uint32_t *in, size_t n, ja_mora *out, size_t cap)
{
    size_t m = 0;
    for (size_t i = 0; i < n; i++) {
        uint32_t k = to_kata(in[i]);
        uint32_t nx = i + 1 < n ? to_kata(in[i + 1]) : 0;
        int rc = 0;
        if (k == u'ン') {                                      /* n */
            rc = add(out, cap, &m, JA_MORA_N, ids->ph[JA_N], -1, -1);
        } else if (k == u'ッ') {                               /* small tsu */
            if (nx != u'ー' && nx != u'ッ')
                rc = add(out, cap, &m, JA_MORA_Q, -1, -1, -1);  /* its consonant: ja_morae_close */
        } else if (k == u'ー') {                               /* the long mark */
            if (m > 0 && out[m - 1].kind == JA_MORA_PLAIN)
                rc = add(out, cap, &m, JA_MORA_LONG, -1, -1, -1);
        } else {
            kana_val base = reading(k), next = reading(nx);
            if (!base.vowel)
                continue;
            const int16_t *ph = ids->ph;
            int16_t c = ph[base.onset];
            if (next.small && next.onset == JA_y && base.vowel == JA_i) {
                /* Shi, chi and ji absorb the glide. */
                bool sib = c == ph[JA_S] || c == ph[JA_tS] || c == ph[JA_dZ];
                int16_t glide = c >= 0 && !sib ? ph[JA_y] : -1;
                rc = add(out, cap, &m, JA_MORA_PLAIN, c, glide, ph[next.vowel]);
                i++;
            } else if (next.small && next.onset == JA_none && c >= 0 &&
                       k != u'ク' && k != u'グ' && k != u'ス' && k != u'ズ') {
                /* A small vowel replaces the base vowel. Tsu loses
                   the fricative. Ye makes two morae, i followed by e. */
                if (c == ph[JA_ts])
                    c = ph[JA_t];
                if (c == ph[JA_y] && next.vowel == JA_e) {
                    rc = add(out, cap, &m, JA_MORA_PLAIN, -1, -1, ph[JA_i]);
                    if (!rc)
                        rc = add(out, cap, &m, JA_MORA_PLAIN, -1, -1, ph[JA_e]);
                } else {
                    rc = add(out, cap, &m, JA_MORA_PLAIN, c, -1, ph[next.vowel]);
                }
                i++;
            } else {
                rc = add(out, cap, &m, JA_MORA_PLAIN, c, -1, ph[base.vowel]);
            }
        }
        if (rc != 0)
            return rc;
    }
    return (int)m;
}

int ja_morae_close(const ja_ids *ids, ja_mora *mo, int n)
{
    /* the consonant a small tsu doubles: the first of the next mora's, the stop of an affricate;
       where no consonant follows in the phrase, the small tsu is dropped */
    int o = 0;
    for (int i = 0; i < n; i++) {
        if (mo[i].kind == JA_MORA_Q) {
            if (i + 1 >= n || mo[i + 1].kind != JA_MORA_PLAIN || mo[i + 1].nph < 2)
                continue;
            int16_t c = mo[i + 1].ph[0];
            if (c == ids->ph[JA_tS] || c == ids->ph[JA_ts])
                c = ids->ph[JA_t];
            else if (c == ids->ph[JA_dZ])
                c = ids->ph[JA_d];
            mo[i].nph = 1;
            mo[i].ph[0] = c;
        }
        mo[o++] = mo[i];
    }
    return o;
}

int ja_kana_bytes(const ja_ids *ids, const uint8_t *s, size_t n, bool compact, ja_mora *out, size_t cap)
{
    /* The decoded code points, on the scratch stack (base/scratch.h). */
    size_t mark = clarus_scratch_mark();
    uint32_t *buf = CLARUS_SCRATCH_NEW(uint32_t, 256);
    if (buf == NULL) {
        clarus_scratch_release(mark);
        return CLARUS_E_NOMEM;
    }
    size_t k = 0;
    for (size_t i = 0; i < n && k < 256;) {
        uint32_t c = s[i];
        size_t len = 1;
        if (compact) {
            c += CLARUS_PK_KANA;
        } else if (c >= 0xE0 && i + 2 < n) {
            c = ((c & 0x0F) << 12) | ((uint32_t)(s[i + 1] & 0x3F) << 6) | (s[i + 2] & 0x3F);
            len = 3;
        } else if (c >= 0xC0 && i + 1 < n) {
            c = ((c & 0x1F) << 6) | (s[i + 1] & 0x3F);
            len = 2;
        }
        buf[k++] = c;
        i += len;
    }
    int rc = ja_kana_morae(ids, buf, k, out, cap);
    clarus_scratch_release(mark);
    return rc;
}
