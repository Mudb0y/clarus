/*
 * lang/ja/src/decode.c -- Japanese character-set decoding and halfwidth/fullwidth normalization.
 *
 * Implements WHATWG Encoding Standard decoders (Shift_JIS, EUC-JP, ISO-2022-JP) using the pack's
 * jis0208 and jis0212 index tables, with Clarus input conventions:
 *   - invalid lead bytes and truncated trailing multi-byte sequences are dropped;
 *   - Shift_JIS two-byte sequences are also accepted when EUC-JP or ISO-2022-JP decoding fails;
 *   - 8-bit half-width katakana bytes are accepted under all Japanese code sets.
 */
#include <string.h>

#include "ja.h"

#include "base/utf8.h"
#include "utt/ctl.h"

/* Looks up a 5-digit decimal JIS pointer in `name` (table/jis0208 or table/jis0212); returns 0 if absent. */
static uint32_t index_code(const clarus_langdata *L, const char *name, uint32_t pointer)
{
    const clarus_pk_dirent *e = clarus_pack_find(&L->pack, name);
    if (e == NULL || pointer > 99999)
        return 0;
    const clarus_pk_table *t = (const clarus_pk_table *)clarus_pack_data(&L->pack, e);
    char key[6];
    for (int i = 4; i >= 0; i--) {
        key[i] = (char)('0' + pointer % 10);
        pointer /= 10;
    }
    key[5] = 0;
    int row = clarus_pk_table_find(t, e->size, key, 5);
    if (row < 0)
        return 0;
    size_t n;
    const uint8_t *s = clarus_pk_table_cell(t, e->size, (uint32_t)row, 1, &n);
    uint32_t v = 0;
    for (size_t i = 0; s != NULL && i < n; i++) {
        int c = s[i];
        v = v * 16 + (uint32_t)(c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10);
    }
    return v;
}

/* Shift_JIS: a lead byte and the byte after it, as the standard's decoder reads them. 0 if the
   pair is no character. */
static uint32_t sjis_pair(const clarus_langdata *L, uint8_t lead, uint8_t b)
{
    if (!((b >= 0x40 && b <= 0x7E) || (b >= 0x80 && b <= 0xFC)))
        return 0;
    uint32_t offset = b < 0x7F ? 0x40 : 0x41;
    uint32_t lead_offset = lead < 0xA0 ? 0x81 : 0xC1;
    uint32_t pointer = (lead - lead_offset) * 188 + b - offset;
    if (pointer >= 8836 && pointer <= 10715)
        return 0xE000 - 8836 + pointer;     /* the standard's private-use range: read as nothing */
    return index_code(L, "table/jis0208", pointer);
}

static bool sjis_lead(uint8_t b) { return (b >= 0x81 && b <= 0x9F) || (b >= 0xE0 && b <= 0xFC); }

static int put(ja_text *t, uint32_t cp, uint32_t src)
{
    if (t->n == t->cap) {
        size_t cap = t->cap ? t->cap * 2 : 256;
        uint32_t *c = clarus_arena_alloc(t->arena, cap * sizeof *c, 4);
        uint32_t *s = clarus_arena_alloc(t->arena, cap * sizeof *s, 4);
        if (c == NULL || s == NULL)
            return CLARUS_E_NOMEM;
        if (t->n) {
            memcpy(c, t->cp, t->n * sizeof *c);
            memcpy(s, t->src, t->n * sizeof *s);
        }
        t->cp = c;
        t->src = s;
        t->cap = cap;
    }
    t->cp[t->n] = cp;
    t->src[t->n] = src;
    t->n++;
    return 0;
}

int ja_decode(const clarus_langdata *L, int code_set, const uint8_t *s, size_t n, uint32_t src0,
              ja_text *out, uint32_t *nsrc)
{
    int iso = 0;                            /* ISO-2022-JP state: 0 ASCII, 1 Roman, 2 katakana, 3 JIS X 0208 */
    if (code_set == CLARUS_CS_UTF8) {
        for (size_t i = 0; i < n;) {
            uint32_t cp;
            i += clarus_utf8_next(s + i, n - i, &cp);
            if (cp == 0xFFFD)
                cp = 0x20;                  /* what could not be read separates, as a space */
            if (cp == 0 || cp == 0xFEFF || (cp >= 0xE000 && cp <= 0xF8FF) || cp == 0x80)
                continue;
            int rc = put(out, cp, src0 + (uint32_t)i);
            if (rc != 0)
                return rc;
        }
        if (nsrc != NULL)
            *nsrc = src0 + (uint32_t)n;
        return 0;
    }
    for (size_t i = 0; i < n;) {
        uint8_t b = s[i];
        uint32_t cp = 0;
        size_t used = 1;
        if (code_set >= 2 && code_set <= 4 && b == 0x1B && i + 2 < n) {
            uint8_t b1 = s[i + 1], b2 = s[i + 2];
            int to = -1;
            if (b1 == '(' && b2 == 'B') to = 0;
            else if (b1 == '(' && b2 == 'J') to = 1;
            else if (b1 == '(' && b2 == 'I') to = 2;
            else if (b1 == '$' && (b2 == '@' || b2 == 'B')) to = 3;
            if (to >= 0) {
                iso = to;
                i += 3;
                continue;
            }
        }
        if (code_set >= 2 && code_set <= 4 && b >= 0x21 && b <= 0x7E && iso != 0) {
            if (iso == 1)
                cp = b == 0x5C ? 0xA5 : b == 0x7E ? 0x203E : b;
            else if (iso == 2)
                cp = b <= 0x5F ? 0xFF61 - 0x21 + b : 0;
            else if (i + 1 < n && s[i + 1] >= 0x21 && s[i + 1] <= 0x7E) {
                cp = index_code(L, "table/jis0208", (uint32_t)(b - 0x21) * 94 + s[i + 1] - 0x21);
                used = 2;
            }
        } else if (b < 0x80) {
            cp = b;
        } else if (b >= 0xA1 && b <= 0xDF && code_set != 1) {
            cp = 0xFF61 - 0xA1 + b;         /* half-width katakana, one byte */
        } else if (code_set == 1 && (b == 0x8E || b == 0x8F || (b >= 0xA1 && b <= 0xFE)) && i + 1 < n) {
            uint8_t b1 = s[i + 1];
            if (b == 0x8E && b1 >= 0xA1 && b1 <= 0xDF) {
                cp = 0xFF61 - 0xA1 + b1;
                used = 2;
            } else if (b == 0x8F && i + 2 < n && b1 >= 0xA1 && b1 <= 0xFE && s[i + 2] >= 0xA1 && s[i + 2] <= 0xFE) {
                cp = index_code(L, "table/jis0212", (uint32_t)(b1 - 0xA1) * 94 + s[i + 2] - 0xA1);
                used = 3;
            } else if (b >= 0xA1 && b1 >= 0xA1 && b1 <= 0xFE) {
                cp = index_code(L, "table/jis0208", (uint32_t)(b - 0xA1) * 94 + b1 - 0xA1);
                used = 2;
            }
            if (cp == 0 && sjis_lead(b)) {
                cp = sjis_pair(L, b, b1);
                used = 2;
            }
        } else if (sjis_lead(b) && i + 1 < n) {
            cp = sjis_pair(L, b, s[i + 1]);
            used = cp != 0 || s[i + 1] >= 0x80 ? 2 : 1;     /* an ASCII byte after a bad lead is read again */
        }
        i += used;
        if (cp == 0 || (cp >= 0xE000 && cp <= 0xF8FF) || cp == 0x80)
            continue;                       /* unmapped codepoint: dropped */
        int rc = put(out, cp, src0 + (uint32_t)i);
        if (rc != 0)
            return rc;
    }
    if (nsrc != NULL)
        *nsrc = src0 + (uint32_t)n;
    return 0;
}

/* ---- normalisation ---------------------------------------------------------------------------- */

/* Half-width katakana U+FF66..U+FF9D as their full-width letters (the standard's mapping of the
   two blocks, Unicode's compatibility decompositions of the half-width forms). */
static const uint16_t halfwidth[] = {
    0x30F2, 0x30A1, 0x30A3, 0x30A5, 0x30A7, 0x30A9, 0x30E3, 0x30E5, 0x30E7, 0x30C3,     /* FF66.. */
    0x30FC, 0x30A2, 0x30A4, 0x30A6, 0x30A8, 0x30AA, 0x30AB, 0x30AD, 0x30AF, 0x30B1,     /* FF70.. */
    0x30B3, 0x30B5, 0x30B7, 0x30B9, 0x30BB, 0x30BD, 0x30BF, 0x30C1, 0x30C4, 0x30C6,
    0x30C8, 0x30CA, 0x30CB, 0x30CC, 0x30CD, 0x30CE, 0x30CF, 0x30D2, 0x30D5, 0x30D8,
    0x30DB, 0x30DE, 0x30DF, 0x30E0, 0x30E1, 0x30E2, 0x30E4, 0x30E6, 0x30E8, 0x30E9,
    0x30EA, 0x30EB, 0x30EC, 0x30ED, 0x30EF, 0x30F3                                      /* ..FF9D */
};

/* The voiced (and, for the h row, semi-voiced) letter of a full-width katakana, or 0. Unicode
   places each voiced letter directly after its plain one, and the semi-voiced after that. */
static uint32_t voiced(uint32_t k, bool semi)
{
    if (semi)
        return (k >= 0x30CF && k <= 0x30DB && (k - 0x30CF) % 3 == 0) ? k + 2 : 0;
    if ((k >= 0x30AB && k <= 0x30C1 && (k - 0x30AB) % 2 == 0) ||
        (k >= 0x30C4 && k <= 0x30C8 && (k - 0x30C4) % 2 == 0) ||
        (k >= 0x30CF && k <= 0x30DB && (k - 0x30CF) % 3 == 0))
        return k + 1;
    if (k == 0x30A6)
        return 0x30F4;                      /* u: vu */
    return 0;
}

int ja_normalise(ja_text *t, size_t from)
{
    size_t o = from;
    for (size_t i = from; i < t->n; i++) {
        uint32_t c = t->cp[i];
        if ((c >= 0xFF10 && c <= 0xFF19) || (c >= 0xFF21 && c <= 0xFF3A) || (c >= 0xFF41 && c <= 0xFF5A))
            c = c - 0xFF00 + 0x20;          /* full-width ASCII digits and Latin letters */
        else if (c >= 0xFF66 && c <= 0xFF9D) {
            c = halfwidth[c - 0xFF66];
            if (i + 1 < t->n && (t->cp[i + 1] == 0xFF9E || t->cp[i + 1] == 0xFF9F)) {
                uint32_t v = voiced(c, t->cp[i + 1] == 0xFF9F);
                if (v != 0) {
                    c = v;
                    i++;
                }
            }
        } else if (c == 0xFF9E || c == 0xFF9F)
            continue;                       /* a voicing mark with nothing to join */
        else if (c == 0xFF61) c = 0x3002;   /* half-width full stop, comma, brackets, middle dot */
        else if (c == 0xFF64) c = 0x3001;
        else if (c == 0xFF62) c = 0x300C;
        else if (c == 0xFF63) c = 0x300D;
        else if (c == 0xFF65) c = 0x30FB;
        t->cp[o] = c;
        t->src[o] = t->src[i];
        o++;
    }
    t->n = o;
    return 0;
}
