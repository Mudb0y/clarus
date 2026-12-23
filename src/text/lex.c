/*
 * text/lex.c -- the pronouncing lexicon's run-time: a binary search over a sorted index.
 *
 * Contract: text/lex.h. Layout of the section: text/lexdata.h. Every offset read from the section
 * is checked against the section's size before it is followed, so that a damaged section costs an
 * CLARUS_E_DATA and never a read outside it.
 */
#include <string.h>

#include "text/lex.h"
#include "text/lex_int.h"

int clarus_lx_open(clarus_lx_view *v, const void *sec, size_t n)
{
    const uint8_t *p = sec;
    uint32_t ver, size, nword, nentry, nblock = 0;

    if (v == NULL || p == NULL) return CLARUS_E_ARG;
    if (n < CLARUS_LX_HEADER || memcmp(p, CLARUS_LX_MAGIC, 4) != 0) return CLARUS_E_DATA;
    ver    = clarus_ld_u32(p + 4);
    size   = clarus_ld_u32(p + 8);
    nword  = clarus_ld_u32(p + 12);
    nentry = clarus_ld_u32(p + 16);
    if (ver != CLARUS_LX_VERSION && ver != CLARUS_LX_VERSION_V2 &&
        ver != CLARUS_LX_PREFIX_VERSION) return CLARUS_E_DATA;
    if (size < CLARUS_LX_HEADER || size > n) return CLARUS_E_DATA;
    if (nentry < nword) return CLARUS_E_DATA;
    if (ver == CLARUS_LX_VERSION) {
        if (nword > (size - CLARUS_LX_HEADER) / 4) return CLARUS_E_DATA;  /* the index lies inside */
    } else {
        uint32_t expect = nword == 0 ? 0u : 1u + (nword - 1u) / CLARUS_LX_V2_BLOCK;

        nblock = clarus_ld_u32(p + 24);
        if (nblock != expect || clarus_ld_u32(p + 28) != 0) return CLARUS_E_DATA;
        if (nblock > (size - CLARUS_LX_HEADER) / 4) return CLARUS_E_DATA;
    }
    v->p        = p;
    v->size     = size;
    v->version  = ver;
    v->nblock   = nblock;
    v->nword    = nword;
    v->nentry   = nentry;
    v->max_word = clarus_ld_u32(p + 20);
    return 0;
}

/* The head of the record at offset off: its word and its number of entries, once both are known
   to lie inside the section. */
static int lx_record(const clarus_lx_view *v, uint32_t off, const uint8_t **word, uint32_t *klen,
                     uint32_t *nvar)
{
    uint32_t first = CLARUS_LX_HEADER + 4 * v->nword;      /* cannot overflow: clarus_lx_open */

    if (off < first || off > v->size || v->size - off < 2) return CLARUS_E_DATA;
    *klen = v->p[off];
    *nvar = v->p[off + 1];
    if (*klen == 0 || *nvar == 0 || *klen > v->size - off - 2) return CLARUS_E_DATA;
    *word = v->p + off + 2;
    return 0;
}

/* The entry at pos, the first byte after a record's word or after the entry before: its length
   in *plen once it is known to lie inside the section. */
static int lx_entry(const clarus_lx_view *v, uint32_t pos, uint32_t *plen)
{
    if (v->size - pos < 4) return CLARUS_E_DATA;
    *plen = clarus_ld_u16(v->p + pos + 2);
    if (*plen == 0 || *plen > CLARUS_LX_PRON_MAX || *plen > v->size - pos - 4) return CLARUS_E_DATA;
    return 0;
}

/* The order of the index: bytewise, and of two words one of which begins the other, the shorter
   first. */
static int lx_cmp(const uint8_t *a, size_t an, const uint8_t *b, size_t bn)
{
    int c = memcmp(a, b, an < bn ? an : bn);

    if (c != 0) return c;
    return an < bn ? -1 : an > bn;
}

/* ---- blocked spellings, versions 2 and 3 -------------------------------------------------------- */

/* Only expand the requested pronunciation. The packed prefix survives
   across variants and adjacent words until the next block boundary. */
static int lx_prefix_entries(const clarus_lx_view *v, uint32_t *pos, int which, clarus_lx_hit *hit,
                             uint32_t *nvar, clarus_lx_prefix *prev)
{
    uint32_t p = *pos, count = 0;
    for (;;) {
        if (p >= v->size || count == CLARUS_LX_VARIANTS_MAX)
            return CLARUS_E_DATA;
        unsigned keep, add;
        bool more;
        unsigned h = clarus_prefix_span(v->p + p, v->size - p, &keep, &add, &more);
        if (!h || keep > prev->n)
            return CLARUS_E_DATA;
        p += h;
        memcpy(prev->phone + keep, v->p + p, add);
        prev->n = (uint8_t)(keep + add);
        p += add;
        if (hit && count == (unsigned)which) {
            unsigned n = 0;
            for (unsigned i = 0; i < prev->n; i++) {
                unsigned phone = prev->phone[i], stress = phone >> 6;
                if (stress) {
                    hit->expanded[n++] = '.';
                    hit->expanded[n++] = (uint8_t)('0' + stress - 1);
                }
                hit->expanded[n++] = (uint8_t)(64 + (phone & 63u));
            }
            hit->pron = hit->expanded;
            hit->plen = n;
            hit->tag = 0;
        }
        count++;
        if (!more)
            break;
    }
    *pos = p;
    *nvar = count;
    return 0;
}

static int lx_entries(const clarus_lx_view *v, uint32_t *pos, int which, clarus_lx_hit *hit,
                      uint32_t *nvar_out, clarus_lx_prefix *prev)
{
    if (v->version == CLARUS_LX_PREFIX_VERSION)
        return lx_prefix_entries(v, pos, which, hit, nvar_out, prev);
    uint32_t p = *pos, count = 0;

    for (;;) {
        uint8_t  eb;
        uint32_t len6, plen, tag = 0;

        if (p >= v->size) return CLARUS_E_DATA;
        eb = v->p[p++];
        len6 = eb & 0x3Fu;
        if (len6 < 63u) {
            plen = len6 + 1u;
        } else {
            if (v->size - p < 2) return CLARUS_E_DATA;
            plen = clarus_ld_u16(v->p + p);
            p += 2;
            if (plen == 0 || plen > CLARUS_LX_PRON_MAX) return CLARUS_E_DATA;
        }
        if ((eb & 0x40u) != 0) {
            if (v->size - p < 2) return CLARUS_E_DATA;
            tag = clarus_ld_u16(v->p + p);
            p += 2;
        }
        if (plen > v->size - p) return CLARUS_E_DATA;
        if (hit != NULL && (uint32_t)which == count) {
            hit->pron = v->p + p;
            hit->plen = plen;
            hit->tag  = tag;
        }
        p += plen;
        count++;
        if (count > CLARUS_LX_VARIANTS_MAX) return CLARUS_E_DATA;
        if ((eb & 0x80u) == 0) break;
    }
    *pos = p;
    *nvar_out = count;
    return 0;
}

static int lx_v2_step_word(const clarus_lx_view *v, uint32_t *pos, uint8_t *cur, uint32_t *cur_len)
{
    uint32_t p = *pos, pfx, sfx;
    uint8_t  b0;

    if (p >= v->size) return CLARUS_E_DATA;
    b0 = v->p[p++];
    if (b0 < 0xF0u) {
        pfx = b0 >> 4;
        sfx = b0 & 0x0Fu;
    } else if (b0 == 0xFFu) {
        if (v->size - p < 2) return CLARUS_E_DATA;
        pfx = v->p[p++];
        sfx = v->p[p++];
    } else {
        return CLARUS_E_DATA;
    }
    if (pfx > *cur_len || pfx + sfx == 0 || pfx + sfx > CLARUS_LX_WORD_MAX || sfx > v->size - p)
        return CLARUS_E_DATA;
    if (sfx > 0) memcpy(cur + pfx, v->p + p, sfx);
    *cur_len = pfx + sfx;
    *pos = p + sfx;
    return 0;
}

static int lx_v2_find(const clarus_lx_view *v, const uint8_t *word, size_t n, int which, clarus_lx_hit *hit)
{
    uint32_t first = CLARUS_LX_HEADER + 4u * v->nblock;
    uint32_t lo = 0, hi = v->nblock;

    clarus_lx_prefix reading = { 0 };
    if (v->nblock == 0) return 0;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        uint32_t off = clarus_ld_u32(v->p + CLARUS_LX_HEADER + 4u * mid);
        uint32_t klen;
        int      c;

        if (off < first || off >= v->size) return CLARUS_E_DATA;
        klen = v->p[off];
        if (klen == 0 || klen > v->size - off - 1) return CLARUS_E_DATA;
        c = lx_cmp(word, n, v->p + off + 1, klen);
        if (c < 0) { hi = mid; continue; }
        if (c > 0) { lo = mid + 1; continue; }
        {
            uint32_t pos = off + 1u + klen, nvar = 0;
            int      rc = lx_entries(v, &pos, which, hit, &nvar, &reading);

            if (rc < 0) return rc;
            if (hit != NULL && (uint32_t)which >= nvar) return CLARUS_E_ARG;
            return (int)nvar;
        }
    }
    if (lo == 0) return 0;
    {
        uint32_t blk = lo - 1u;
        uint32_t cnt = v->nword - blk * CLARUS_LX_V2_BLOCK;
        uint32_t off = clarus_ld_u32(v->p + CLARUS_LX_HEADER + 4u * blk);
        uint32_t cur_len, pos, nvar = 0;
        uint8_t  cur[CLARUS_LX_WORD_MAX];
        int      rc;

        if (cnt > CLARUS_LX_V2_BLOCK) cnt = CLARUS_LX_V2_BLOCK;
        if (off < first || off >= v->size) return CLARUS_E_DATA;
        cur_len = v->p[off];
        if (cur_len == 0 || cur_len > v->size - off - 1) return CLARUS_E_DATA;
        memcpy(cur, v->p + off + 1, cur_len);
        pos = off + 1u + cur_len;
        rc = lx_entries(v, &pos, 0, NULL, &nvar, &reading);
        if (rc < 0) return rc;
        for (uint32_t j = 1; j < cnt; j++) {
            int c;

            rc = lx_v2_step_word(v, &pos, cur, &cur_len);
            if (rc < 0) return rc;
            c = lx_cmp(word, n, cur, cur_len);
            if (c < 0) return 0;
            if (c == 0) {
                rc = lx_entries(v, &pos, which, hit, &nvar, &reading);
                if (rc < 0) return rc;
                if (hit != NULL && (uint32_t)which >= nvar) return CLARUS_E_ARG;
                return (int)nvar;
            }
            rc = lx_entries(v, &pos, 0, NULL, &nvar, &reading);
            if (rc < 0) return rc;
        }
    }
    return 0;
}

int clarus_lx_find(const clarus_lx_view *v, const uint8_t *word, size_t n, int which, clarus_lx_hit *hit)
{
    uint32_t lo = 0, hi;

    if (v == NULL || (word == NULL && n != 0)) return CLARUS_E_ARG;
    if (hit != NULL && which < 0) return CLARUS_E_ARG;
    if (n == 0 || n > CLARUS_LX_WORD_MAX) return 0;
    if (v->version == CLARUS_LX_VERSION_V2 || v->version == CLARUS_LX_PREFIX_VERSION)
        return lx_v2_find(v, word, n, which, hit);
    hi = v->nword;
    while (lo < hi) {
        uint32_t       mid = lo + (hi - lo) / 2;
        uint32_t       off = clarus_ld_u32(v->p + CLARUS_LX_HEADER + 4 * mid);
        const uint8_t *w;
        uint32_t       klen, nvar, pos, plen, i;
        int            rc, c;

        rc = lx_record(v, off, &w, &klen, &nvar);
        if (rc < 0) return rc;
        c = lx_cmp(word, n, w, klen);
        if (c < 0) { hi = mid; continue; }
        if (c > 0) { lo = mid + 1; continue; }

        if (hit == NULL) return (int)nvar;
        if ((uint32_t)which >= nvar) return CLARUS_E_ARG;
        pos = off + 2 + klen;
        for (i = 0; ; i++) {
            rc = lx_entry(v, pos, &plen);
            if (rc < 0) return rc;
            if (i == (uint32_t)which) break;
            pos += 4 + plen;
        }
        hit->tag  = clarus_ld_u16(v->p + pos);
        hit->pron = v->p + pos + 4;
        hit->plen = plen;
        return (int)nvar;
    }
    return 0;
}

int clarus_lx_word(const clarus_lx_view *v, uint32_t i, const uint8_t **word, uint32_t *n, uint32_t *nvar)
{
    if (v == NULL || word == NULL || n == NULL || nvar == NULL || i >= v->nword) return CLARUS_E_ARG;
    if (v->version != CLARUS_LX_VERSION) return CLARUS_E_NOSYS;
    return lx_record(v, clarus_ld_u32(v->p + CLARUS_LX_HEADER + 4 * i), word, n, nvar);
}

int clarus_lx_validate(const clarus_lx_view *v)
{
    if (v == NULL) return CLARUS_E_ARG;
    if (v->version == CLARUS_LX_VERSION_V2 || v->version == CLARUS_LX_PREFIX_VERSION) {
        uint32_t first = CLARUS_LX_HEADER + 4u * v->nblock;
        uint8_t  prev[CLARUS_LX_WORD_MAX], cur[CLARUS_LX_WORD_MAX];
        uint32_t prevn = 0, longest = 0;
        uint64_t entries = 0;
        bool     have_prev = false;

        for (uint32_t blk = 0; blk < v->nblock; blk++) {
            clarus_lx_prefix reading = { 0 };
            uint32_t cnt = v->nword - blk * CLARUS_LX_V2_BLOCK;
            uint32_t off = clarus_ld_u32(v->p + CLARUS_LX_HEADER + 4u * blk);
            uint32_t cur_len, pos, nvar = 0;
            int      rc;

            if (cnt > CLARUS_LX_V2_BLOCK) cnt = CLARUS_LX_V2_BLOCK;
            if (off < first || off >= v->size) return CLARUS_E_DATA;
            cur_len = v->p[off];
            if (cur_len == 0 || cur_len > v->size - off - 1) return CLARUS_E_DATA;
            memcpy(cur, v->p + off + 1, cur_len);
            pos = off + 1u + cur_len;
            for (uint32_t j = 0; j < cnt; j++) {
                if (j > 0) {
                    rc = lx_v2_step_word(v, &pos, cur, &cur_len);
                    if (rc < 0) return rc;
                }
                if (have_prev && lx_cmp(prev, prevn, cur, cur_len) >= 0) return CLARUS_E_DATA;
                rc = lx_entries(v, &pos, 0, NULL, &nvar, &reading);
                if (rc < 0) return rc;
                entries += nvar;
                if (cur_len > longest) longest = cur_len;
                memcpy(prev, cur, cur_len);
                prevn = cur_len;
                have_prev = true;
            }
        }
        if (entries != v->nentry || longest != v->max_word) return CLARUS_E_DATA;
        return 0;
    }
    {
        const uint8_t *prev = NULL;
        uint32_t       prevn = 0, i, j, longest = 0;
        uint64_t       entries = 0;

        for (i = 0; i < v->nword; i++) {
            uint32_t       off = clarus_ld_u32(v->p + CLARUS_LX_HEADER + 4 * i);
            const uint8_t *w;
            uint32_t       klen, nvar, pos, plen;
            int            rc = lx_record(v, off, &w, &klen, &nvar);

            if (rc < 0) return rc;
            if (prev != NULL && lx_cmp(prev, prevn, w, klen) >= 0) return CLARUS_E_DATA;
            pos = off + 2 + klen;
            for (j = 0; j < nvar; j++) {
                rc = lx_entry(v, pos, &plen);
                if (rc < 0) return rc;
                pos += 4 + plen;
            }
            entries += nvar;
            if (klen > longest) longest = klen;
            prev = w;
            prevn = klen;
        }
        if (entries != v->nentry || longest != v->max_word) return CLARUS_E_DATA;
        return 0;
    }
}

/* ---- text/lex.h --------------------------------------------------------------------------------- */

/* The language's lexicon: 1 and the view, 0 if its pack has none, or a negative error. */
static int lx_section(const clarus_langdata *L, clarus_lx_view *v)
{
    const clarus_pk_dirent *d;
    int                  rc;

    if (L->pack.base == NULL) return 0;
    d = clarus_pack_find(&L->pack, "lexicon");
    if (d == NULL) return 0;
    rc = clarus_lx_open(v, clarus_pack_data(&L->pack, d), d->size);
    return rc < 0 ? rc : 1;
}

int clarus_lex_lookup(const clarus_langdata *L, const uint8_t *word, size_t n, int which,
                   clarus_buf *out, int *tag)
{
    clarus_lx_view v;
    clarus_lx_hit  hit;
    int         rc, nvar;

    if (L == NULL || out == NULL || (word == NULL && n != 0) || which < 0) return CLARUS_E_ARG;
    rc = lx_section(L, &v);
    if (rc <= 0) return rc;
    nvar = clarus_lx_find(&v, word, n, which, &hit);
    if (nvar <= 0) return nvar;
    rc = clarus_buf_append(out, hit.pron, hit.plen);
    if (rc < 0) return rc;
    if (tag != NULL) *tag = (int)hit.tag;
    return nvar;
}

bool clarus_lex_has(const clarus_langdata *L, const uint8_t *word, size_t n)
{
    clarus_lx_view v;

    if (L == NULL || (word == NULL && n != 0)) return false;
    if (lx_section(L, &v) <= 0) return false;
    return clarus_lx_find(&v, word, n, 0, NULL) > 0;
}

int clarus_lex_words(const clarus_langdata *L)
{
    clarus_lx_view v;
    int         rc;

    if (L == NULL) return CLARUS_E_ARG;
    rc = lx_section(L, &v);
    if (rc <= 0) return rc;
    return v.nword > (uint32_t)INT32_MAX ? CLARUS_E_DATA : (int)v.nword;
}
