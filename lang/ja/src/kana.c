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
    static const char *const names[] = { "a", "i", "u", "e", "o", "A", "I", "U", "E", "O", "N", "k", "g",
        "t", "d", "p", "b", "s", "z", "S", "h", "f", "tS", "ts", "dZ", "m", "n", "r", "y", "w" };
    int16_t *out = (int16_t *)ids;
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        int id = clarus_langdata_phoneme(L, (const uint8_t *)names[i], strlen(names[i]));
        if (id < 0)
            return CLARUS_E_DATA;
        out[i] = (int16_t)id;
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

enum { V_A, V_I, V_U, V_E, V_O, V_NONE };

typedef struct kana_val {
    uint16_t k;             /* katakana                                                          */
    char     c[3];          /* its consonant, as a symbol name ("" for a vowel alone)            */
    uint8_t  v;             /* its vowel                                                         */
} kana_val;

/* Full-size katakana table with standard readings (historical wi/we -> i/e, wo -> o, vu -> b+u). */
static const kana_val KANA[] = {
    {0x30A2, "", V_A}, {0x30A4, "", V_I}, {0x30A6, "", V_U}, {0x30A8, "", V_E}, {0x30AA, "", V_O},
    {0x30AB, "k", V_A}, {0x30AD, "k", V_I}, {0x30AF, "k", V_U}, {0x30B1, "k", V_E}, {0x30B3, "k", V_O},
    {0x30AC, "g", V_A}, {0x30AE, "g", V_I}, {0x30B0, "g", V_U}, {0x30B2, "g", V_E}, {0x30B4, "g", V_O},
    {0x30B5, "s", V_A}, {0x30B7, "S", V_I}, {0x30B9, "s", V_U}, {0x30BB, "s", V_E}, {0x30BD, "s", V_O},
    {0x30B6, "z", V_A}, {0x30B8, "dZ", V_I}, {0x30BA, "z", V_U}, {0x30BC, "z", V_E}, {0x30BE, "z", V_O},
    {0x30BF, "t", V_A}, {0x30C1, "tS", V_I}, {0x30C4, "ts", V_U}, {0x30C6, "t", V_E}, {0x30C8, "t", V_O},
    {0x30C0, "d", V_A}, {0x30C2, "dZ", V_I}, {0x30C5, "z", V_U}, {0x30C7, "d", V_E}, {0x30C9, "d", V_O},
    {0x30CA, "n", V_A}, {0x30CB, "n", V_I}, {0x30CC, "n", V_U}, {0x30CD, "n", V_E}, {0x30CE, "n", V_O},
    {0x30CF, "h", V_A}, {0x30D2, "h", V_I}, {0x30D5, "f", V_U}, {0x30D8, "h", V_E}, {0x30DB, "h", V_O},
    {0x30D0, "b", V_A}, {0x30D3, "b", V_I}, {0x30D6, "b", V_U}, {0x30D9, "b", V_E}, {0x30DC, "b", V_O},
    {0x30D1, "p", V_A}, {0x30D4, "p", V_I}, {0x30D7, "p", V_U}, {0x30DA, "p", V_E}, {0x30DD, "p", V_O},
    {0x30DE, "m", V_A}, {0x30DF, "m", V_I}, {0x30E0, "m", V_U}, {0x30E1, "m", V_E}, {0x30E2, "m", V_O},
    {0x30E4, "y", V_A}, {0x30E6, "y", V_U}, {0x30E8, "y", V_O},
    {0x30E9, "r", V_A}, {0x30EA, "r", V_I}, {0x30EB, "r", V_U}, {0x30EC, "r", V_E}, {0x30ED, "r", V_O},
    {0x30EF, "w", V_A}, {0x30F0, "", V_I}, {0x30F1, "", V_E}, {0x30F2, "", V_O},
    {0x30F4, "b", V_U}, {0x30F5, "k", V_A}, {0x30F6, "k", V_E},
    {0x30F7, "b", V_A}, {0x30F8, "b", V_I}, {0x30F9, "b", V_E}, {0x30FA, "b", V_O},
};

/* Small kana: the vowel or glide they write. */
static int small_vowel(uint32_t k)
{
    switch (k) {
    case 0x30A1: return V_A;
    case 0x30A3: return V_I;
    case 0x30A5: return V_U;
    case 0x30A7: return V_E;
    case 0x30A9: return V_O;
    case 0x30EE: return V_A;                /* small wa */
    default: return -1;
    }
}

static int small_glide(uint32_t k)
{
    switch (k) {
    case 0x30E3: return V_A;
    case 0x30E5: return V_U;
    case 0x30E7: return V_O;
    default: return -1;
    }
}

static const kana_val *lookup(uint32_t k)
{
    for (size_t i = 0; i < sizeof KANA / sizeof KANA[0]; i++)
        if (KANA[i].k == k)
            return &KANA[i];
    return NULL;
}

static int16_t cons_id(const ja_ids *ids, const char *c)
{
    static const char *const n[] = { "k", "g", "t", "d", "p", "b", "s", "z", "S", "h", "f", "tS", "ts", "dZ",
                                     "m", "n", "r", "y", "w" };
    const int16_t *v[] = { &ids->k, &ids->g, &ids->t, &ids->d, &ids->p, &ids->b, &ids->s, &ids->z, &ids->S,
                           &ids->h, &ids->f, &ids->tS, &ids->ts, &ids->dZ, &ids->m, &ids->n, &ids->r, &ids->y,
                           &ids->w };
    for (size_t i = 0; i < sizeof n / sizeof n[0]; i++)
        if (strcmp(c, n[i]) == 0)
            return *v[i];
    return -1;
}

static int16_t vowel_id(const ja_ids *ids, int v)
{
    switch (v) {
    case V_A: return ids->a;
    case V_I: return ids->i;
    case V_U: return ids->u;
    case V_E: return ids->e;
    default: return ids->o;
    }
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
        if (k == 0x30F3) {                                      /* n */
            rc = add(out, cap, &m, JA_MORA_N, ids->N, -1, -1);
        } else if (k == 0x30C3) {                               /* small tsu */
            if (nx != 0x30FC && nx != 0x30C3)
                rc = add(out, cap, &m, JA_MORA_Q, -1, -1, -1);  /* its consonant: ja_morae_close */
        } else if (k == 0x30FC) {                               /* the long mark */
            if (m > 0 && out[m - 1].kind == JA_MORA_PLAIN)
                rc = add(out, cap, &m, JA_MORA_LONG, -1, -1, -1);
        } else {
            const kana_val *kv = lookup(k);
            int sv = small_vowel(k), sg = small_glide(k);
            if (kv == NULL && sv < 0 && sg < 0) {
                if (k == 0x30C3 || k == 0x30F5 || k == 0x30F6)
                    continue;
                continue;                                       /* no kana: nothing */
            }
            if (kv == NULL)                                     /* a small kana with nothing to join */
                kv = lookup(sv >= 0 ? (uint32_t[]){0x30A2, 0x30A4, 0x30A6, 0x30A8, 0x30AA}[sv]
                                    : (uint32_t[]){0x30E4, 0, 0x30E6, 0, 0x30E8}[sg]);
            if (kv == NULL)
                continue;
            int16_t c = kv->c[0] ? cons_id(ids, kv->c) : -1;
            int v = kv->v;
            int gl = small_glide(nx), sv2 = small_vowel(nx);
            if (gl >= 0 && v == V_I) {
                /* the palatalised mora: shi, chi, ji take the vowel alone */
                bool sib = c == ids->S || c == ids->tS || c == ids->dZ;
                rc = add(out, cap, &m, JA_MORA_PLAIN, c, (c >= 0 && !sib) ? ids->y : -1, vowel_id(ids, gl));
                i++;
            } else if (sv2 >= 0 && c >= 0 && !(k == 0x30AF || k == 0x30B0 || k == 0x30B9 || k == 0x30BA)) {
                /* small vowel replaces base vowel (fa, ti, she, va; tsa -> ta) */
                if (c == ids->ts)
                    c = ids->t;
                if (c == ids->y && sv2 == V_E)  /* ye: i and e */
                    rc = add(out, cap, &m, JA_MORA_PLAIN, -1, -1, ids->i), rc = rc ? rc : add(out, cap, &m, JA_MORA_PLAIN, -1, -1, ids->e);
                else
                    rc = add(out, cap, &m, JA_MORA_PLAIN, c, -1, vowel_id(ids, sv2));
                i++;
            } else {
                rc = add(out, cap, &m, JA_MORA_PLAIN, c, -1, vowel_id(ids, v));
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
            if (c == ids->tS || c == ids->ts)
                c = ids->t;
            else if (c == ids->dZ)
                c = ids->d;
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
