/*
 * lang/de/src/morph.c -- morphological splitting of German words into prefixes, stems, and suffixes,
 * with compound stems split into separate parts.
 *
 * Uses table/word-morph (built from lang/dede/data/text-word-morph.tsv from the Trennmuster word
 * list), recording counts for each morpheme as a stem, prefix, and suffix. Unknown words and
 * novel compounds are segmented dynamically over known morphemes; uncovered spans become unknown
 * stems.
 *
 * Dynamic-programming cost model (Eisenberg, Grundriss der deutschen Grammatik):
 *   - a known piece costs `piece` + `per_letter` per letter minus `frequency` tenths per ln(count);
 *     stems shorter than three letters add `short_stem`; suffixes cost half a piece;
 *   - an uncovered letter costs `unknown`, and consecutive uncovered letters form one stem;
 *   - a prefix is allowed only when it appears initially in at least `min_prefix_share` percent
 *     of words starting with those letters, and adds half a piece when starting a later compound part.
 */
#include <string.h>

#include "base/fixed.h"
#include "base/scratch.h"
#include "de.h"

const de_morph_params de_morph_default = { 30, 120, 10, 12, 60, 50 };

/* ---- the pack's table ------------------------------------------------------------------------ */

static uint32_t number(const uint8_t *s, size_t n)
{
    uint32_t v = 0;

    for (size_t i = 0; i < n; i++)
        v = v * 10u + (uint32_t)(s[i] - '0');
    return v;
}

bool de_morph_pack_lookup(const void *ctx, const uint8_t *piece, size_t n, de_counts *out)
{
    const clarus_langdata *d = ctx;
    const clarus_pk_dirent *e = d != NULL ? clarus_pack_find(&d->pack, "table/word-morph") : NULL;
    const clarus_pk_table *t;
    size_t size, len;
    int row;
    uint32_t v[6];

    if (e == NULL)
        return false;
    t = (const clarus_pk_table *)clarus_pack_data(&d->pack, e);
    size = e->size;
    if ((row = clarus_pk_table_find(t, size, piece, n)) < 0 || t->ncol < 7)
        return false;
    for (uint32_t c = 1; c < 7; c++) {
        const uint8_t *s = clarus_pk_table_cell(t, size, (uint32_t)row, c, &len);

        v[c - 1] = s != NULL ? number(s, len) : 0;
    }
    out->stem = v[0];
    out->pre = v[1];
    out->suf = v[2];
    out->first = v[3];
    out->init = v[4];
    out->fin = v[5];
    return true;
}

/* ---- the division ---------------------------------------------------------------------------- */

enum { ST_START = 0, ST_PRE, ST_STEM, ST_SUF, ST_N };

typedef struct cell {
    int     cost;               /* in tenths; INF where unreachable                        */
    int16_t from;               /* the position the last piece began at                    */
    int8_t  pstate;             /* the state before it                                     */
    int8_t  kind;               /* DE_P_*, or -1 for one letter of an unknown run          */
} cell;

#define INF 1000000

static int ln10(uint32_t n)             /* ln(n) in tenths, rounded half up */
{
    /* ln n in Q58, then 10 ln n rounded; equal to the rounding of the double for every n */
    return (int)clarus_muldiv_round(clarus_fx_ln(n < 1 ? 1 : n, 1), 10, (int64_t)1 << 58);
}

static bool vowel_letter(int c)
{
    return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' || c == 'y' || c == 0xE4 || c == 0xF6 ||
           c == 0xFC;
}

/* May a stem begin at w[at]? With a vowel, a consonant and a vowel, or one of the clusters that begin a
   German syllable (Wiese 1996, the syllable's onset); a prefix is not taken before anything else. */
static bool stem_may_begin(const uint8_t *w, size_t n, size_t at)
{
    static const char *const two[] = { "bl", "br", "dr", "fl", "fr", "gl", "gr", "kl", "kn", "kr", "pl", "pr", "ps",
                                       "sp", "st", "sc", "tr", "qu", "zw", "pf", "ph", "th", "gn", "sk", "sl", "sm",
                                       "sn", "sw", "rh", "ch", "tw", "kw", "sz", "wr" };

    if (at >= n)
        return false;
    if (vowel_letter(w[at]))
        return true;
    if (at + 1 >= n)
        return false;
    if (vowel_letter(w[at + 1]))
        return true;
    for (size_t i = 0; i < sizeof two / sizeof *two; i++)
        if (w[at] == (uint8_t)two[i][0] && w[at + 1] == (uint8_t)two[i][1])
            return true;
    return false;
}

/* The prefixes of the verb that are never separable and never bear the stress (Eisenberg 2020): taken more
   readily than the others, which are also first parts of words. */
static bool inseparable(const uint8_t *w, size_t n)
{
    static const char *const list[] = { "be", "ge", "er", "ver", "zer", "ent", "emp" };

    for (size_t i = 0; i < sizeof list / sizeof *list; i++)
        if (strlen(list[i]) == n && memcmp(list[i], w, n) == 0)
            return true;
    return false;
}

static void relax(cell *c, int cost, size_t from, int pstate, int kind)
{
    if (cost < c->cost)
        *c = (cell){ cost, (int16_t)from, (int8_t)pstate, (int8_t)kind };
}

/* de_morph_split's large temporaries, on the scratch stack (base/scratch.h) */
struct split_tmp {
    cell     best[DE_MAX_WORD + 1][ST_N];
    de_piece tmp[DE_MAX_WORD];
};

static int split_with(de_lookup_fn lookup, const void *ctx, const de_morph_params *par,
                      const uint8_t *w, size_t n, de_morph *out, struct split_tmp *t)
{
    cell (*best)[ST_N] = t->best;
    de_piece *tmp = t->tmp;
    int np = 0, st, bc = INF, bs = -1;
    size_t i;

    out->n = 0;
    if (n == 0)
        return 0;
    if (n > DE_MAX_WORD) {
        out->piece[0] = (de_piece){ 0, (uint8_t)DE_MAX_WORD, DE_P_STEM, 1 };
        out->n = 1;
        return 1;
    }
    for (i = 0; i <= n; i++)
        for (st = 0; st < ST_N; st++)
            best[i][st] = (cell){ INF, -1, -1, -1 };
    best[0][ST_START].cost = 0;
    for (i = 0; i < n; i++) {
        for (st = 0; st < ST_N; st++) {
            int base = best[i][st].cost;
            bool new_part = st == ST_STEM || st == ST_SUF;

            if (base >= INF)
                continue;
            /* letters no piece covers: a stem of unknown form. It begins a part where it follows a stem or a
               suffix; one of fewer than three letters is allowed only as an ending after a stem */
            for (size_t l = 1; l <= n - i && l <= 24; l++) {
                int c = base + par->unknown * (int)l + (st == ST_START || st == ST_PRE ? 0 : par->piece / 3);

                if (l < 3 && !(i + l == n && new_part))
                    c += 3000;
                relax(&best[i + l][ST_STEM], c, i, st, -1);
            }
            for (size_t l = 1; l <= n - i && l <= 24; l++) {
                de_counts k;
                int len = (int)l;

                if (!lookup(ctx, w + i, l, &k))
                    continue;
                if (k.pre >= 2 && k.init != 0 && (int)(100u * k.first / k.init) >= par->min_prefix_share &&
                    stem_may_begin(w, n, i + l) && !(st == ST_PRE && i >= l && memcmp(w + i - l, w + i, l) == 0)) {
                    int c = base + par->piece + par->per_letter * len - par->frequency * ln10(k.pre) / 10 +
                            (new_part ? par->piece / 2 : 0) - (inseparable(w + i, l) ? par->piece / 4 : 0);

                    relax(&best[i + l][ST_PRE], c, i, st, DE_P_PRE);
                }
                if (len >= 3 ? (k.stem >= 2 || (k.stem >= 1 && k.pre == 0 && k.suf == 0 && len >= 4))
                             : (len == 2 && k.stem >= 40)) {
                    int c = base + par->piece + par->per_letter * len - par->frequency * ln10(k.stem) / 10 +
                            (len < 3 ? par->short_stem : 0);

                    relax(&best[i + l][ST_STEM], c, i, st, DE_P_STEM);
                }
                if (new_part && k.suf >= 2 && !(i > 0 && w[i - 1] == w[i] && !vowel_letter(w[i]))) {
                    int c = base + par->piece / 2 + par->per_letter * len - par->frequency * ln10(k.suf) / 10;

                    relax(&best[i + l][ST_SUF], c, i, st, DE_P_SUF);
                }
            }
        }
    }
    for (st = ST_STEM; st < ST_N; st++)         /* a word ends in a stem or a suffix */
        if (best[n][st].cost < bc) {
            bc = best[n][st].cost;
            bs = st;
        }
    if (bs < 0) {
        out->piece[0] = (de_piece){ 0, (uint8_t)n, DE_P_STEM, 1 };
        out->n = 1;
        return 1;
    }
    {
        int s = bs;
        size_t at = n;

        while (at > 0 && np < DE_MAX_WORD) {
            cell c = best[at][s];

            if (c.from < 0)
                break;
            if (c.kind < 0 && np > 0 && tmp[np - 1].kind == DE_P_STEM && tmp[np - 1].first == 2 &&
                tmp[np - 1].from == (uint8_t)at) {
                tmp[np - 1].from = (uint8_t)c.from;     /* one more letter of the same unknown run */
            } else {
                tmp[np++] = (de_piece){ (uint8_t)c.from, (uint8_t)at, c.kind < 0 ? DE_P_STEM : (uint8_t)c.kind,
                                        c.kind < 0 ? 2 : 0 };
            }
            at = (size_t)c.from;
            s = c.pstate;
        }
    }
    /* what is left of a word after a stem is an ending, not a part: letters no piece covers, up to three,
       and stems of one or two letters, join the piece before them */
    {
        int m = 0;
        de_piece cur[DE_MAX_PIECES];

        for (int k = np - 1; k >= 0 && m < DE_MAX_PIECES; k--) {
            de_piece p = tmp[k];
            bool small = p.kind == DE_P_STEM && (p.first == 2 ? p.to - p.from <= 3 : p.to - p.from <= 2);

            if (small && m > 0 && cur[m - 1].kind != DE_P_PRE) {
                cur[m - 1].to = p.to;
                if (cur[m - 1].kind == DE_P_SUF)
                    cur[m - 1].kind = DE_P_SUF;
                continue;
            }
            cur[m++] = p;
        }
        np = m;
        for (int k = 0; k < m; k++)
            tmp[np - 1 - k] = cur[k];
    }
    {
        int m = 0;
        de_piece cur[DE_MAX_PIECES];

        for (int k = np - 1; k >= 0 && m < DE_MAX_PIECES; k--) {
            de_piece p = tmp[k];

            cur[m++] = p;
        }
        /* cur is in order; a prefix before a last stem of one or two letters makes one stem of both */
        if (m >= 2 && cur[m - 2].kind == DE_P_PRE && cur[m - 1].kind == DE_P_STEM &&
            cur[m - 1].to - cur[m - 1].from <= 2) {
            cur[m - 2].to = cur[m - 1].to;
            cur[m - 2].kind = DE_P_STEM;
            m--;
        }
        np = m;
        for (int k = 0; k < m; k++)
            tmp[np - 1 - k] = cur[k];
    }
    {
        bool part_open = false;         /* inside a part: the last piece was a prefix or a stem or a suffix */
        int last = -1;

        for (int k = np - 1; k >= 0 && out->n < DE_MAX_PIECES; k--) {
            de_piece p = tmp[k];
            bool starts;

            /* a part begins at a prefix or a stem that does not follow a prefix, and at the very start */
            starts = p.kind != DE_P_SUF && (!part_open || last == DE_P_STEM || last == DE_P_SUF);
            if (out->n == 0)
                starts = true;
            p.first = starts ? 1 : 0;
            part_open = true;
            last = p.kind;
            out->piece[out->n++] = p;
        }
    }
    return out->n;
}

/* The table of the division is on the scratch stack (base/scratch.h). Without room for it the word has no
   pieces (out->n 0) and the result is CLARUS_E_NOMEM. */
int de_morph_split(de_lookup_fn lookup, const void *ctx, const de_morph_params *par,
                   const uint8_t *w, size_t n, de_morph *out)
{
    size_t mark;
    struct split_tmp *t;
    int rc;

    out->n = 0;
    if (n == 0)
        return 0;
    mark = clarus_scratch_mark();
    t = CLARUS_SCRATCH_NEW(struct split_tmp, 1);
    rc = t != NULL ? split_with(lookup, ctx, par, w, n, out, t) : CLARUS_E_NOMEM;
    clarus_scratch_release(mark);
    return rc;
}
