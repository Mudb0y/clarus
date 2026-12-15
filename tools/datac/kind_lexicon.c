/*
 * tools/datac/kind_lexicon.c -- the data compiler's back end for files of kind `lexicon`: the
 * pronouncing lexicon of a language, compiled into the pack section "lexicon".
 *
 * A lexicon file (lang/<tag>/data/lexicon*.tsv; docs/FORMATS.md) is one entry per line:
 * the word, a tab, its pronunciation, and optionally a tag and a citation. All the
 * lexicon files of a language make one section: their entries are merged, a word's pronunciations
 * standing in the order they were met. Contract and layout: src/text/lexdata.h.
 *
 * This file has two parts: the standalone compiler (clarus_lexc_*), which depends on the C library
 * alone so unit tests (tests/unit/t_lex_*.c) can include it directly, and the `clarus_datac_kind_lexicon`
 * adapter for clarus-datac at the end of the file.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "text/lexdata.h"

/* One entry as it was added: offsets into the pool, and its place in the order of arrival. */
typedef struct lexc_entry {
    uint32_t word, pron;
    uint32_t seq;
    uint16_t wn, pn, tag;
} lexc_entry;

struct clarus_lexc {
    lexc_entry *e;
    size_t      ne, cape;
    uint8_t    *pool;
    size_t      npool, cappool;
};

static int lexc_fail(char *err, size_t errn, const char *msg)
{
    if (err != NULL && errn != 0) snprintf(err, errn, "%s", msg);
    return CLARUS_E_DATA;
}

clarus_lexc *clarus_lexc_new(void)
{
    return calloc(1, sizeof(clarus_lexc));
}

void clarus_lexc_free(clarus_lexc *c)
{
    if (c == NULL) return;
    free(c->e);
    free(c->pool);
    free(c);
}

/* A byte a word or a pronunciation may hold: no white space, no control character. */
static bool lexc_plain(const uint8_t *s, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++)
        if (s[i] <= 0x20 || s[i] == 0x7F) return false;
    return true;
}

int clarus_lexc_add(clarus_lexc *c, const uint8_t *word, size_t wn, const uint8_t *pron, size_t pn,
                 uint32_t tag, char *err, size_t errn)
{
    lexc_entry *e;

    if (c == NULL || (word == NULL && wn != 0) || (pron == NULL && pn != 0)) return CLARUS_E_ARG;
    if (wn == 0) return lexc_fail(err, errn, "the word is empty");
    if (wn > CLARUS_LX_WORD_MAX) return lexc_fail(err, errn, "the word is longer than 255 bytes");
    if (!lexc_plain(word, wn)) return lexc_fail(err, errn, "the word holds white space or a control character");
    if (pn == 0) return lexc_fail(err, errn, "the pronunciation is empty");
    if (pn > CLARUS_LX_PRON_MAX) return lexc_fail(err, errn, "the pronunciation is longer than 1023 bytes");
    if (!lexc_plain(pron, pn))
        return lexc_fail(err, errn, "the pronunciation holds white space or a control character");
    if (tag > CLARUS_LX_TAG_MAX) return lexc_fail(err, errn, "the tag is not a number from 0 to 65535");
    if (c->ne >= UINT32_MAX || c->npool > UINT32_MAX - wn - pn) return lexc_fail(err, errn, "the lexicon is too large");

    if (c->ne == c->cape) {
        size_t      cap = c->cape != 0 ? c->cape * 2 : 1024;
        lexc_entry *ne = realloc(c->e, cap * sizeof *ne);

        if (ne == NULL) return CLARUS_E_NOMEM;
        c->e = ne;
        c->cape = cap;
    }
    if (c->cappool - c->npool < wn + pn) {
        size_t   cap = c->cappool != 0 ? c->cappool * 2 : 16384;
        uint8_t *np;

        while (cap - c->npool < wn + pn) cap *= 2;
        np = realloc(c->pool, cap);
        if (np == NULL) return CLARUS_E_NOMEM;
        c->pool = np;
        c->cappool = cap;
    }
    e = &c->e[c->ne];
    e->word = (uint32_t)c->npool;
    memcpy(c->pool + c->npool, word, wn);
    c->npool += wn;
    e->pron = (uint32_t)c->npool;
    memcpy(c->pool + c->npool, pron, pn);
    c->npool += pn;
    e->wn  = (uint16_t)wn;
    e->pn  = (uint16_t)pn;
    e->tag = (uint16_t)tag;
    e->seq = (uint32_t)c->ne;
    c->ne++;
    return 0;
}

/* A field that is a number of at most five digits: 1 and *v, or 0. */
static int lexc_number(const uint8_t *s, size_t n, uint32_t *v)
{
    size_t i;

    if (n == 0 || n > 5) return 0;
    *v = 0;
    for (i = 0; i < n; i++) {
        if (!clarus_is_digit(s[i])) return 0;
        *v = *v * 10 + (uint32_t)(s[i] - '0');
    }
    return 1;
}

int clarus_lexc_line(clarus_lexc *c, const clarus_lexc_opts *opts, const uint8_t *line, size_t n,
                  char *err, size_t errn)
{
    enum { MAXF = 4 };
    const uint8_t *f[MAXF];
    size_t         fn[MAXF], nf = 0, i, start = 0;
    uint32_t       tag = 0;
    bool           cited = false;

    if (c == NULL || (line == NULL && n != 0)) return CLARUS_E_ARG;
    if (n != 0 && line[n - 1] == '\r') n--;
    if (n == 0 || line[0] == '#') return 0;

    for (i = 0; i <= n; i++) {
        if (i < n && line[i] != '\t') continue;
        if (nf == MAXF) return lexc_fail(err, errn, "more than four fields");
        f[nf] = line + start;
        fn[nf] = i - start;
        nf++;
        start = i + 1;
    }
    if (nf < 2) return lexc_fail(err, errn, "an entry is a word, a tab and a pronunciation");

    i = 2;
    if (i < nf && lexc_number(f[i], fn[i], &tag)) i++;
    if (i < nf && fn[i] >= 5 && memcmp(f[i], "cite:", 5) == 0) {
        if (fn[i] == 5) return lexc_fail(err, errn, "cite: names no source");
        cited = true;
        i++;
    }
    if (i < nf)
        return lexc_fail(err, errn, "after the pronunciation come a tag (a number) and cite:<source>, "
                                    "in that order, and nothing else");
    if (opts != NULL && opts->need_cite && !cited)
        return lexc_fail(err, errn, "a hand-written pronunciation names its source: the line must end "
                                    "in a field cite:<source>");
    if (opts != NULL && opts->pron_ok != NULL && fn[1] != 0 && !opts->pron_ok(opts->ctx, f[1], fn[1]))
        return lexc_fail(err, errn, "the pronunciation is not in the language's notation");
    return clarus_lexc_add(c, f[0], fn[0], f[1], fn[1], tag, err, errn);
}

int clarus_lexc_text(clarus_lexc *c, const clarus_lexc_opts *opts, const uint8_t *text, size_t n,
                  uint32_t *line_no, char *err, size_t errn)
{
    size_t   start = 0, i;
    uint32_t no = 0;

    if (c == NULL || (text == NULL && n != 0)) return CLARUS_E_ARG;
    for (i = 0; i <= n; i++) {
        int rc;

        if (i < n && text[i] != '\n') continue;
        no++;
        if (i == n && start == n) break;            /* nothing after the last line feed */
        rc = clarus_lexc_line(c, opts, text + start, i - start, err, errn);
        if (rc < 0) {
            if (line_no != NULL) *line_no = no;
            return rc;
        }
        start = i + 1;
    }
    return 0;
}

/* An entry ready to be sorted: pointers, since the pool no longer moves. */
typedef struct lexc_ref {
    const uint8_t *word, *pron;
    uint32_t       seq;
    uint16_t       wn, pn, tag;
} lexc_ref;

/* By word in the order of the index (bytewise, the shorter first), then by arrival. */
static int lexc_cmp(const void *pa, const void *pb)
{
    const lexc_ref *a = pa, *b = pb;
    int             c = memcmp(a->word, b->word, a->wn < b->wn ? a->wn : b->wn);

    if (c != 0) return c;
    if (a->wn != b->wn) return a->wn < b->wn ? -1 : 1;
    return a->seq < b->seq ? -1 : a->seq > b->seq;
}

static bool lexc_same_word(const lexc_ref *a, const lexc_ref *b)
{
    return a->wn == b->wn && memcmp(a->word, b->word, a->wn) == 0;
}

static int lexc_prepare(clarus_lexc *c, lexc_ref **out_r, size_t *out_kept, size_t *out_nword,
                        uint32_t *out_longest, char *err, size_t errn)
{
    lexc_ref *r = NULL;
    size_t    i, j, kept = 0, nword = 0;
    uint32_t  longest = 0;

    if (c->ne != 0) {
        r = malloc(c->ne * sizeof *r);
        if (r == NULL) return CLARUS_E_NOMEM;
    }
    for (i = 0; i < c->ne; i++) {
        r[i].word = c->pool + c->e[i].word;
        r[i].pron = c->pool + c->e[i].pron;
        r[i].seq  = c->e[i].seq;
        r[i].wn   = c->e[i].wn;
        r[i].pn   = c->e[i].pn;
        r[i].tag  = c->e[i].tag;
    }
    if (c->ne != 0) qsort(r, c->ne, sizeof *r, lexc_cmp);

    for (i = 0; i < c->ne; ) {
        size_t first = kept;

        for (j = i; j < c->ne && lexc_same_word(&r[i], &r[j]); j++) {
            size_t k;

            for (k = first; k < kept; k++)
                if (r[k].tag == r[j].tag && r[k].pn == r[j].pn && memcmp(r[k].pron, r[j].pron, r[j].pn) == 0)
                    break;
            if (k < kept) continue;                 /* said before */
            if (kept - first == CLARUS_LX_VARIANTS_MAX) {
                free(r);
                return lexc_fail(err, errn, "a word has more than 255 pronunciations");
            }
            r[kept++] = r[j];
        }
        if (r[first].wn > longest) longest = r[first].wn;
        nword++;
        i = j;
    }
    *out_r = r;
    *out_kept = kept;
    *out_nword = nword;
    *out_longest = longest;
    return 0;
}

int clarus_lexc_finish(clarus_lexc *c, uint8_t **section, size_t *size, clarus_lexc_stat *stat,
                    char *err, size_t errn)
{
    lexc_ref *r = NULL;
    uint8_t  *sec = NULL;
    size_t    i, j, kept = 0, nword = 0;
    uint64_t  total;
    uint32_t  longest = 0, at, w;
    int       rc;

    if (c == NULL || section == NULL || size == NULL) return CLARUS_E_ARG;
    *section = NULL;
    *size = 0;
    rc = lexc_prepare(c, &r, &kept, &nword, &longest, err, errn);
    if (rc < 0) return rc;

    total = CLARUS_LX_HEADER + 4u * (uint64_t)nword;
    for (i = 0; i < kept; i = j) {
        for (j = i + 1; j < kept && lexc_same_word(&r[i], &r[j]); j++) { }
        total += 2u + r[i].wn;
        for (size_t k = i; k < j; k++)
            total += 4u + r[k].pn;
    }
    if (total > UINT32_MAX) {
        rc = lexc_fail(err, errn, "the lexicon section would pass 4 GiB");
        goto out;
    }

    sec = calloc(1, (size_t)total);
    if (sec == NULL) { rc = CLARUS_E_NOMEM; goto out; }
    memcpy(sec, CLARUS_LX_MAGIC, 4);
    clarus_ld_put32(sec + 4, CLARUS_LX_VERSION);
    clarus_ld_put32(sec + 8, (uint32_t)total);
    clarus_ld_put32(sec + 12, (uint32_t)nword);
    clarus_ld_put32(sec + 16, (uint32_t)kept);
    clarus_ld_put32(sec + 20, longest);
    at = CLARUS_LX_HEADER + 4u * (uint32_t)nword;
    w = 0;
    for (i = 0; i < kept; i = j) {
        for (j = i + 1; j < kept && lexc_same_word(&r[i], &r[j]); j++) { }
        clarus_ld_put32(sec + CLARUS_LX_HEADER + 4u * w, at);
        w++;
        sec[at++] = (uint8_t)r[i].wn;
        sec[at++] = (uint8_t)(j - i);
        memcpy(sec + at, r[i].word, r[i].wn);
        at += r[i].wn;
        for (size_t k = i; k < j; k++) {
            clarus_ld_put16(sec + at, r[k].tag);
            clarus_ld_put16(sec + at + 2, r[k].pn);
            memcpy(sec + at + 4, r[k].pron, r[k].pn);
            at += 4u + r[k].pn;
        }
    }
    if (stat != NULL) {
        stat->nword  = (uint32_t)nword;
        stat->nentry = (uint32_t)kept;
        stat->ndup   = (uint32_t)(c->ne - kept);
    }
    *section = sec;
    *size = (size_t)total;
out:
    free(r);
    return rc;
}

static uint32_t lexc_prefix(const uint8_t *a, uint32_t an, const uint8_t *b, uint32_t bn)
{
    uint32_t lim = an < bn ? an : bn, p = 0;

    while (p < lim && a[p] == b[p])
        p++;
    return p;
}

int clarus_lexc_finish_v2(clarus_lexc *c, uint8_t **section, size_t *size, clarus_lexc_stat *stat,
                       char *err, size_t errn)
{
    lexc_ref *r = NULL;
    uint8_t  *sec = NULL;
    size_t    i, j, kept = 0, nword = 0;
    uint64_t  total;
    uint32_t  longest = 0, nblock, at, w;
    int       rc;

    if (c == NULL || section == NULL || size == NULL) return CLARUS_E_ARG;
    *section = NULL;
    *size = 0;
    rc = lexc_prepare(c, &r, &kept, &nword, &longest, err, errn);
    if (rc < 0) return rc;

    nblock = nword == 0 ? 0u : (uint32_t)(1u + (nword - 1u) / CLARUS_LX_V2_BLOCK);
    total = CLARUS_LX_HEADER + 4u * (uint64_t)nblock;
    {
        const uint8_t *prev = NULL;
        uint32_t       prevn = 0;

        w = 0;
        for (i = 0; i < kept; i = j) {
            for (j = i + 1; j < kept && lexc_same_word(&r[i], &r[j]); j++) { }
            if (w % CLARUS_LX_V2_BLOCK == 0) {
                total += 1u + r[i].wn;
            } else {
                uint32_t pfx = lexc_prefix(prev, prevn, r[i].word, r[i].wn);
                uint32_t sfx = r[i].wn - pfx;

                total += (pfx <= 14u && sfx <= 15u ? 1u : 3u) + sfx;
            }
            for (size_t k = i; k < j; k++)
                total += 1u + (r[k].pn > 63u ? 2u : 0u) + (r[k].tag != 0 ? 2u : 0u) + r[k].pn;
            prev = r[i].word;
            prevn = r[i].wn;
            w++;
        }
    }
    if (total > UINT32_MAX) {
        rc = lexc_fail(err, errn, "the lexicon section would pass 4 GiB");
        goto out;
    }

    sec = calloc(1, (size_t)total);
    if (sec == NULL) { rc = CLARUS_E_NOMEM; goto out; }
    memcpy(sec, CLARUS_LX_MAGIC, 4);
    clarus_ld_put32(sec + 4, CLARUS_LX_VERSION_V2);
    clarus_ld_put32(sec + 8, (uint32_t)total);
    clarus_ld_put32(sec + 12, (uint32_t)nword);
    clarus_ld_put32(sec + 16, (uint32_t)kept);
    clarus_ld_put32(sec + 20, longest);
    clarus_ld_put32(sec + 24, nblock);
    at = CLARUS_LX_HEADER + 4u * nblock;
    {
        const uint8_t *prev = NULL;
        uint32_t       prevn = 0;

        w = 0;
        for (i = 0; i < kept; i = j) {
            for (j = i + 1; j < kept && lexc_same_word(&r[i], &r[j]); j++) { }
            if (w % CLARUS_LX_V2_BLOCK == 0) {
                clarus_ld_put32(sec + CLARUS_LX_HEADER + 4u * (w / CLARUS_LX_V2_BLOCK), at);
                sec[at++] = (uint8_t)r[i].wn;
                memcpy(sec + at, r[i].word, r[i].wn);
                at += r[i].wn;
            } else {
                uint32_t pfx = lexc_prefix(prev, prevn, r[i].word, r[i].wn);
                uint32_t sfx = r[i].wn - pfx;

                if (pfx <= 14u && sfx <= 15u) {
                    sec[at++] = (uint8_t)((pfx << 4) | sfx);
                } else {
                    sec[at++] = 0xFFu;
                    sec[at++] = (uint8_t)pfx;
                    sec[at++] = (uint8_t)sfx;
                }
                if (sfx > 0) {
                    memcpy(sec + at, r[i].word + pfx, sfx);
                    at += sfx;
                }
            }
            for (size_t k = i; k < j; k++) {
                uint8_t eb = (uint8_t)((k + 1 < j ? 0x80u : 0u) |
                                       (r[k].tag != 0 ? 0x40u : 0u) |
                                       (r[k].pn <= 63u ? (uint32_t)(r[k].pn - 1u) : 63u));

                sec[at++] = eb;
                if (r[k].pn > 63u) {
                    clarus_ld_put16(sec + at, r[k].pn);
                    at += 2;
                }
                if (r[k].tag != 0) {
                    clarus_ld_put16(sec + at, r[k].tag);
                    at += 2;
                }
                memcpy(sec + at, r[k].pron, r[k].pn);
                at += r[k].pn;
            }
            prev = r[i].word;
            prevn = r[i].wn;
            w++;
        }
    }
    if (stat != NULL) {
        stat->nword  = (uint32_t)nword;
        stat->nentry = (uint32_t)kept;
        stat->ndup   = (uint32_t)(c->ne - kept);
    }
    *section = sec;
    *size = (size_t)total;
out:
    free(r);
    return rc;
}

/* ---- the adapter to clarus-datac ----------------------------------------------------------------------- */
#ifdef CLARUS_HOST_TOOL
#include "datac.h"

static int lexicon_compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    clarus_lexc *c = clarus_lexc_new();
    uint8_t  *sec = NULL;
    size_t    size = 0;
    char      err[200];
    int       bad = 0;

    if (c == NULL) {
        clarus_datac_error(dc, NULL, 0, "out of memory");
        return -1;
    }
    for (int i = 0; i < nfile; i++) {
        const clarus_datac_file *f = file[i];

        for (int j = 0; j < f->nline; j++) {
            const clarus_datac_line *l = &f->line[j];
            const char *last = NULL, *t;
            int tabs = 0;

            if (l->len == 0 || l->text[0] == '#') continue;
            for (t = l->text; *t != '\0'; t++)
                if (*t == '\t') { tabs++; last = t + 1; }
            if (tabs < 2) last = NULL;
            if (tabs >= 1 && clarus_datac_need_cite(dc, f, l->no, last) != 0) { bad = 1; continue; }
            if (clarus_lexc_line(c, NULL, (const uint8_t *)l->text, l->len, err, sizeof err) != 0) {
                clarus_datac_error(dc, f, l->no, "%s", err);
                bad = 1;
            }
        }
    }
    if (!bad && clarus_lexc_finish_v2(c, &sec, &size, NULL, err, sizeof err) != 0) {
        clarus_datac_error(dc, NULL, 0, "lexicon: %s", err);
        bad = 1;
    }
    if (!bad) clarus_datac_emit(dc, "lexicon", sec, size, 0, CLARUS_PK_LAYOUT);
    free(sec);
    clarus_lexc_free(c);
    return bad ? -1 : 0;
}

const clarus_datac_kind clarus_datac_kind_lexicon = { "lexicon", CLARUS_DP_WORDS, lexicon_compile, NULL };
#endif
