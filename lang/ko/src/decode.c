/*
 * lang/ko/src/decode.c -- character decoding (CP949/UHC code_set 0, UTF-16LE code_set 8),
 * table metadata loading, UTF-8 helper, and Hangul syllable vector utilities.
 *
 * Decodes CP949/UHC bytes via the WHATWG Encoding Standard EUC-KR pointer formula:
 *   pointer = 190 * (lead - 0x81) + (trail - 0x41)
 * using table/euckr (index-euc-kr.txt).
 */
#include <stdio.h>
#include <string.h>

#include "ko.h"

#include "base/utf8.h"
#include "utt/ctl.h"

static void load_table(const clarus_langdata *L, const char *name,
                       const clarus_pk_table **out_t, size_t *out_sz)
{
    const clarus_pk_dirent *e = clarus_pack_find(&L->pack, name);
    if (e != NULL) {
        *out_t = (const clarus_pk_table *)clarus_pack_data(&L->pack, e);
        *out_sz = e->size;
    } else {
        *out_t = NULL;
        *out_sz = 0;
    }
}

static int32_t code_or(const clarus_langdata *L, const char *col, const char *name, int32_t fallback)
{
    int32_t v = 0;
    if (clarus_langdata_code(L, col, name, &v) == CLARUS_E_OK)
        return v;
    return fallback;
}

void ko_tables_init(const clarus_langdata *L, ko_tables *tb)
{
    memset(tb, 0, sizeof *tb);
    load_table(L, "table/euckr", &tb->euckr, &tb->euckr_n);
    load_table(L, "table/hanja", &tb->hanja, &tb->hanja_n);
    load_table(L, "table/cldr-spell", &tb->cldr_spell, &tb->cldr_spell_n);
    load_table(L, "table/cldr-symbols", &tb->cldr_sym, &tb->cldr_sym_n);
    load_table(L, "table/cldr-months", &tb->cldr_months, &tb->cldr_months_n);
    load_table(L, "table/cldr-days", &tb->cldr_days, &tb->cldr_days_n);
    load_table(L, "table/cldr-currency", &tb->cldr_cur, &tb->cldr_cur_n);
    load_table(L, "table/cldr-units", &tb->cldr_units, &tb->cldr_units_n);
    load_table(L, "table/cldr-annot", &tb->cldr_annot, &tb->cldr_annot_n);

    tb->wa_weak       = code_or(L, "w_accent", "weak", 0);
    tb->wa_nuclear    = code_or(L, "w_accent", CLARUS_CODE_NUCLEAR_MIN, 2);
    tb->wa_heavy      = code_or(L, "w_accent", "heavy", 3);
    tb->wa_very_heavy = code_or(L, "w_accent", "very-heavy", 4);

    tb->wt_plain    = code_or(L, "w_type", "plain", 0);
    tb->wt_final    = code_or(L, "w_type", "final", 1);
    tb->wt_step_low = code_or(L, "w_type", "step-low", 2);
    tb->wt_rise     = code_or(L, "w_type", "rise", 3);
    tb->wt_comma    = code_or(L, "w_type", "comma", 4);
    tb->wt_fall     = code_or(L, "w_type", "fall", 5);

    tb->ws_none = code_or(L, "w_step", "none", 0);
    tb->we_none = code_or(L, "w_emph", "none", 0);
    tb->wb_none = code_or(L, "w_break", "none", 0);

    tb->pt_stmt   = code_or(L, "p_type", "statement", 0);
    tb->pt_comma  = code_or(L, "p_type", "comma", 1);
    tb->pt_medial = code_or(L, "p_type", "medial", 2);
    tb->pt_semi   = code_or(L, "p_type", "semicolon", 3);
    tb->pt_q      = code_or(L, "p_type", "question", 4);
    tb->pt_qq     = code_or(L, "p_type", "double-question", 5);
    tb->pt_ex     = code_or(L, "p_type", "exclamation", 6);
    tb->pt_exx    = code_or(L, "p_type", "double-exclam", 7);

    tb->pn_comma  = code_or(L, "p_nuclear", "comma", 0);
    tb->pn_medial = code_or(L, "p_nuclear", "medial", 1);
    tb->pn_stmt   = code_or(L, "p_nuclear", "statement", 2);
    tb->pn_q      = code_or(L, "p_nuclear", "question", 4);
    tb->pn_ex     = code_or(L, "p_nuclear", "exclamation", 5);
    tb->pn_weak   = code_or(L, "p_nuclear", "weak", 6);

    tb->pp_low    = code_or(L, "p_phrase", "low", 0);
    tb->pp_high   = code_or(L, "p_phrase", "high", 1);
    tb->pb_low    = code_or(L, "p_boundary", "low", 0);
    tb->pb_rising = code_or(L, "p_boundary", "rising", 1);
    tb->pk_phrase   = code_or(L, "p_break", "phrase", 1);
    tb->pk_sentence = code_or(L, "p_break", "sentence", 2);
}

static int req_ph(const clarus_langdata *L, const char *sym, uint16_t *out)
{
    int id = clarus_langdata_phoneme(L, (const uint8_t *)sym, strlen(sym));
    if (id < 0)
        return CLARUS_E_DATA;
    *out = (uint16_t)id;
    return 0;
}

int ko_ph_init(const clarus_langdata *L, ko_ph *ph)
{
    memset(ph, 0, sizeof *ph);
    if (req_ph(L, "a", &ph->a) || req_ph(L, "A", &ph->A) || req_ph(L, "e", &ph->e) ||
        req_ph(L, "E", &ph->E) || req_ph(L, "i", &ph->i) || req_ph(L, "I", &ph->I) ||
        req_ph(L, "o", &ph->o) || req_ph(L, "O", &ph->O) || req_ph(L, "u", &ph->u) ||
        req_ph(L, "U", &ph->U) || req_ph(L, "y", &ph->y) || req_ph(L, "w", &ph->w) ||
        req_ph(L, "W", &ph->W) || req_ph(L, "k", &ph->k) || req_ph(L, "t", &ph->t) ||
        req_ph(L, "p", &ph->p) || req_ph(L, "c", &ph->c) || req_ph(L, "g", &ph->g) ||
        req_ph(L, "d", &ph->d) || req_ph(L, "b", &ph->b) || req_ph(L, "J", &ph->J) ||
        req_ph(L, "kh", &ph->kh) || req_ph(L, "th", &ph->th) || req_ph(L, "ph", &ph->ph) ||
        req_ph(L, "ch", &ph->ch) || req_ph(L, "kk", &ph->kk) || req_ph(L, "tt", &ph->tt) ||
        req_ph(L, "pp", &ph->pp) || req_ph(L, "ss", &ph->ss) || req_ph(L, "SS", &ph->SS) ||
        req_ph(L, "cc", &ph->cc) || req_ph(L, "s", &ph->s) || req_ph(L, "S", &ph->S) ||
        req_ph(L, "n", &ph->n) || req_ph(L, "m", &ph->m) || req_ph(L, "ng", &ph->ng) ||
        req_ph(L, "r", &ph->r) || req_ph(L, "l", &ph->l) || req_ph(L, "h", &ph->h))
        return CLARUS_E_DATA;
    return 0;
}

static uint32_t euckr_lookup(const ko_tables *tb, uint32_t pointer)
{
    char key[6];
    int row;
    size_t n = 0;
    const uint8_t *cell;
    uint32_t v = 0;

    if (tb->euckr == NULL || pointer > 99999u)
        return 0;
    for (int i = 4; i >= 0; i--) {
        key[i] = (char)('0' + pointer % 10u);
        pointer /= 10u;
    }
    key[5] = '\0';
    row = clarus_pk_table_find(tb->euckr, tb->euckr_n, key, 5);
    if (row < 0)
        return 0;
    cell = clarus_pk_table_cell(tb->euckr, tb->euckr_n, (uint32_t)row, 1, &n);
    for (size_t i = 0; cell != NULL && i < n; i++) {
        int c = cell[i];
        v = v * 16u + (uint32_t)(c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10);
    }
    return v;
}

static int text_put(ko_text *t, uint32_t cp, uint32_t src)
{
    if (t->n == t->cap) {
        size_t cap = t->cap != 0 ? t->cap * 2 : 256;
        uint32_t *nc = clarus_arena_alloc(t->arena, cap * sizeof *nc, 4);
        uint32_t *ns = clarus_arena_alloc(t->arena, cap * sizeof *ns, 4);
        if (nc == NULL || ns == NULL)
            return clarus_arena_capped(t->arena) ? CLARUS_E_LIMIT : CLARUS_E_NOMEM;
        if (t->n != 0) {
            memcpy(nc, t->cp, t->n * sizeof *nc);
            memcpy(ns, t->src, t->n * sizeof *ns);
        }
        t->cp = nc;
        t->src = ns;
        t->cap = cap;
    }
    t->cp[t->n] = cp;
    t->src[t->n] = src;
    t->n++;
    return 0;
}

static bool euckr_trail_ok(uint8_t b)
{
    return (b >= 0x41 && b <= 0x5A) || (b >= 0x61 && b <= 0x7A) || (b >= 0x81 && b <= 0xFE);
}

int ko_decode(const ko_tables *tb, int code_set, const uint8_t *s, size_t n, uint32_t src0,
              ko_text *out, bool *bom_seen)
{
    if (code_set == CLARUS_CS_UTF8) {
        for (size_t i = 0; i < n;) {
            uint32_t u;
            int rc;
            i += clarus_utf8_next(s + i, n - i, &u);
            if (u == 0xFFFDu)
                u = 0x20u;                  /* what could not be read separates, as a space */
            if (u == 0 || u == 0xFEFFu || u > 0xFFFFu)
                continue;                   /* as in UTF-16: the plane-0 scalars only */
            if ((rc = text_put(out, u, src0 + (uint32_t)i)) != 0)
                return rc;
        }
        return 0;
    }
    if (code_set == 8) {
        for (size_t i = 0; i + 1 < n; i += 2) {
            uint32_t u = (uint32_t)s[i] | ((uint32_t)s[i + 1] << 8);
            int rc;
            if (i == 0 && u == 0xFEFFu && bom_seen != NULL && !*bom_seen) {
                *bom_seen = true;
                continue;
            }
            if (u == 0xFEFFu)
                continue;
            if (u >= 0xD800u && u <= 0xDFFFu)
                continue; /* skip UTF-16 surrogates outside BMP */
            if (u == 0)
                continue;
            if ((rc = text_put(out, u, src0 + (uint32_t)(i + 2))) != 0)
                return rc;
        }
        return 0;
    }

    /* Default CP949 / UHC (code_set 0); invalid lead/trail bytes are skipped. */
    for (size_t i = 0; i < n;) {
        uint8_t b = s[i];
        int rc;
        if (b < 0x80u) {
            uint32_t cp = b;
            /* CP949 backslash 0x5C represents Won currency symbol in Korean fonts unless path/escape?
               Keep 0x5C as 0x5C so latin/symbol table decides contextually. */
            if ((rc = text_put(out, cp, src0 + (uint32_t)(i + 1))) != 0)
                return rc;
            i++;
        } else if (b >= 0x81u && b <= 0xFEu && i + 1 < n && euckr_trail_ok(s[i + 1])) {
            uint32_t ptr = (uint32_t)(b - 0x81u) * 190u + (uint32_t)(s[i + 1] - 0x41u);
            uint32_t u = euckr_lookup(tb, ptr);
            i += 2;
            if (u != 0) {
                if ((rc = text_put(out, u, src0 + (uint32_t)i)) != 0)
                    return rc;
            }
        } else {
            i++;
        }
    }
    return 0;
}

uint32_t ko_utf8_next(const uint8_t *s, size_t n, size_t *pos)
{
    size_t i = *pos;
    uint8_t b;
    uint32_t cp = 0xFFFDu;

    if (i >= n)
        return 0;
    b = s[i];
    if (b < 0x80u) {
        *pos = i + 1;
        return b;
    }
    if ((b & 0xE0u) == 0xC0u && i + 1 < n && (s[i + 1] & 0xC0u) == 0x80u) {
        cp = ((uint32_t)(b & 0x1Fu) << 6) | (uint32_t)(s[i + 1] & 0x3Fu);
        *pos = i + 2;
        return cp;
    }
    if ((b & 0xF0u) == 0xE0u && i + 2 < n && (s[i + 1] & 0xC0u) == 0x80u &&
        (s[i + 2] & 0xC0u) == 0x80u) {
        cp = ((uint32_t)(b & 0x0Fu) << 12) | ((uint32_t)(s[i + 1] & 0x3Fu) << 6) |
             (uint32_t)(s[i + 2] & 0x3Fu);
        *pos = i + 3;
        return cp;
    }
    if ((b & 0xF8u) == 0xF0u && i + 3 < n && (s[i + 1] & 0xC0u) == 0x80u &&
        (s[i + 2] & 0xC0u) == 0x80u && (s[i + 3] & 0xC0u) == 0x80u) {
        cp = ((uint32_t)(b & 0x07u) << 18) | ((uint32_t)(s[i + 1] & 0x3Fu) << 12) |
             ((uint32_t)(s[i + 2] & 0x3Fu) << 6) | (uint32_t)(s[i + 3] & 0x3Fu);
        *pos = i + 4;
        return cp;
    }
    *pos = i + 1;
    return cp;
}

int ko_syl_push(ko_syl_vec *v, uint8_t L, uint8_t V, uint8_t T, uint8_t flags)
{
    if (v->n == v->cap) {
        size_t cap = v->cap != 0 ? v->cap * 2 : 32;
        ko_syl *nv = clarus_arena_alloc(v->arena, cap * sizeof *nv, _Alignof(ko_syl));
        if (nv == NULL)
            return clarus_arena_capped(v->arena) ? CLARUS_E_LIMIT : CLARUS_E_NOMEM;
        if (v->n != 0)
            memcpy(nv, v->v, v->n * sizeof *nv);
        v->v = nv;
        v->cap = cap;
    }
    v->v[v->n].L = L;
    v->v[v->n].V = V;
    v->v[v->n].T = T;
    v->v[v->n].flags = flags;
    v->v[v->n].n_extra = 0;
    v->v[v->n].raw_cp = (L < 19 && V < 21 && T < 28)
                         ? (uint16_t)(0xAC00u + (L * 21u + V) * 28u + T) : 0;
    v->v[v->n].aux_L = 0xFFu;
    v->n++;
    return 0;
}

int ko_syl_push_cp(ko_syl_vec *v, uint32_t cp, uint8_t flags)
{
    if (cp >= 0xAC00u && cp <= 0xD7A3u) {
        uint32_t x = cp - 0xAC00u;
        uint8_t L = (uint8_t)(x / (21u * 28u));
        uint8_t V = (uint8_t)((x % (21u * 28u)) / 28u);
        uint8_t T = (uint8_t)(x % 28u);
        return ko_syl_push(v, L, V, T, flags);
    }
    return 0;
}

int ko_append_utf8_hangul(ko_syl_vec *out, const uint8_t *utf8, size_t len, uint8_t flags)
{
    size_t pos = 0;
    bool next_split = (flags & KO_SYL_WORD_SPLIT) != 0;
    uint8_t base_flags = (uint8_t)(flags & ~KO_SYL_WORD_SPLIT);

    while (pos < len) {
        uint32_t cp = ko_utf8_next(utf8, len, &pos);
        if (cp == ' ' || cp == '\t') {
            next_split = true;
            continue;
        }
        if (ko_is_hangul(cp)) {
            uint8_t f = base_flags | (next_split ? KO_SYL_WORD_SPLIT : 0);
            int rc = ko_syl_push_cp(out, cp, f);
            if (rc != 0)
                return rc;
            next_split = false;
        }
    }
    return 0;
}

bool ko_is_ws(uint32_t cp)
{
    return cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' || cp == 0x00A0u || cp == 0x3000u;
}

bool ko_is_hangul(uint32_t cp)
{
    return cp >= 0xAC00u && cp <= 0xD7A3u;
}

bool ko_is_compat_jamo(uint32_t cp)
{
    return cp >= 0x3131u && cp <= 0x3163u;
}

bool ko_is_hanja(uint32_t cp)
{
    return (cp >= 0x4E00u && cp <= 0x9FFFu) ||
           (cp >= 0x3400u && cp <= 0x4DBFu) ||
           (cp >= 0xF900u && cp <= 0xFAFFu);
}

bool ko_is_ascii_alpha(uint32_t cp)
{
    return (cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z');
}

bool ko_is_ascii_digit(uint32_t cp)
{
    return cp >= '0' && cp <= '9';
}

uint32_t ko_norm_fullwidth(uint32_t cp)
{
    if (cp >= 0xFF01u && cp <= 0xFF5Eu)
        return cp - 0xFEE0u;
    return cp;
}
