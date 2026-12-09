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
    uint32_t size, nword, nentry;

    if (v == NULL || p == NULL) return CLARUS_E_ARG;
    if (n < CLARUS_LX_HEADER || memcmp(p, CLARUS_LX_MAGIC, 4) != 0) return CLARUS_E_DATA;
    if (clarus_ld_u32(p + 4) != CLARUS_LX_VERSION) return CLARUS_E_DATA;
    size   = clarus_ld_u32(p + 8);
    nword  = clarus_ld_u32(p + 12);
    nentry = clarus_ld_u32(p + 16);
    if (size < CLARUS_LX_HEADER || size > n) return CLARUS_E_DATA;
    if (nword > (size - CLARUS_LX_HEADER) / 4) return CLARUS_E_DATA;      /* the index lies inside */
    if (nentry < nword) return CLARUS_E_DATA;
    v->p        = p;
    v->size     = size;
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

int clarus_lx_find(const clarus_lx_view *v, const uint8_t *word, size_t n, int which, clarus_lx_hit *hit)
{
    uint32_t lo = 0, hi;

    if (v == NULL || (word == NULL && n != 0)) return CLARUS_E_ARG;
    if (hit != NULL && which < 0) return CLARUS_E_ARG;
    if (n == 0 || n > CLARUS_LX_WORD_MAX) return 0;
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
    return lx_record(v, clarus_ld_u32(v->p + CLARUS_LX_HEADER + 4 * i), word, n, nvar);
}

int clarus_lx_validate(const clarus_lx_view *v)
{
    const uint8_t *prev = NULL;
    uint32_t       prevn = 0, i, j, longest = 0;
    uint64_t       entries = 0;

    if (v == NULL) return CLARUS_E_ARG;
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
