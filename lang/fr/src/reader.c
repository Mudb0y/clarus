/*
 * lang/fr/src/reader.c -- French sentence segmentation and token expansion.
 *
 *   fl_expand emits opening punctuation breaks (brackets break; quotes are silent), expands
 *   special tokens (num.c, token.c), splits hyphens (`-t-il` attaches to the pronoun) and
 *   elided clitic apostrophes (`l'ami`), treats commas/semicolons as breaks, and speaks other
 *   internal symbols via table/sym (CLDR).
 *   fl_sentence_end ends sentences on `.` (unless after a single letter or dotted initialism),
 *   `:`, or `!`/`?` before an uppercase letter or digit (emitting a comma break before lowercase),
 *   and closes stretches on `;`; ellipses and commas do not end sentences.
 */
#include <string.h>

#include "fr.h"
#include "lang/langdata.h"
#include "pack/schema.h"
#include "text/dict.h"

#include "fr_chars.h"

/* ---- the tables -------------------------------------------------------------------------------- */

static const clarus_pk_table *table_of(const clarus_langdata *d, const char *section, size_t *size)
{
    const clarus_pk_dirent *ent;

    if (d == NULL)
        return NULL;
    ent = clarus_pack_find(&d->pack, section);
    if (ent == NULL || ent->size < sizeof(clarus_pk_table))
        return NULL;
    *size = ent->size;
    return (const clarus_pk_table *)clarus_pack_data(&d->pack, ent);
}

int fr_ready(const clarus_langdata *d)
{
    const clarus_pk_lang *facts = d != NULL ? d->inv.facts : NULL;
    size_t size;

    if (facts == NULL || (facts->id >> 16) != 3u)
        return CLARUS_E_DATA;
    if (table_of(d, "table/func", &size) == NULL || table_of(d, "table/sym", &size) == NULL ||
        table_of(d, "table/num", &size) == NULL)
        return CLARUS_E_DATA;
    return fl_codes_ready(d);
}

unsigned fl_func_info(const clarus_langdata *d, const uint8_t *w, size_t n, char *cls)
{
    size_t size, len = 0;
    const clarus_pk_table *t = table_of(d, "table/func", &size);
    const uint8_t *c;
    int row;
    unsigned r = FI_IN;

    if (cls != NULL)
        cls[0] = 0;
    if (t == NULL || n == 0 || (row = clarus_pk_table_find(t, size, w, n)) < 0)
        return 0;
    if (cls != NULL && (c = clarus_pk_table_cell(t, size, (uint32_t)row, 1, &len)) != NULL) {
        if (len > 15)
            len = 15;
        memcpy(cls, c, len);
        cls[len] = 0;
    }
    if ((c = clarus_pk_table_cell(t, size, (uint32_t)row, 2, &len)) != NULL) {
        for (size_t i = 0; i < len;) {
            size_t j = i;

            while (j < len && c[j] != ',')
                j++;
            if (j - i == 4 && memcmp(c + i, "weak", 4) == 0)
                r |= FI_WEAK;
            else if (j - i == 3 && memcmp(c + i, "lia", 3) == 0)
                r |= FI_LIA;
            else if (j - i == 6 && memcmp(c + i, "pausal", 6) == 0)
                r |= FI_PAUSAL;
            else if (j - i == 4 && memcmp(c + i, "vend", 4) == 0)
                r |= FI_VEND;
            i = j + 1;
        }
    }
    return r;
}

int fl_char_name(clarus_front *fe, uint8_t ch, int mode, clarus_buf *out)
{
    const clarus_langdata *d = clarus_front_data(fe);
    size_t size, len;
    const clarus_pk_table *t = table_of(d, "table/sym", &size);
    const uint8_t *name;
    int row;

    (void)mode;
    if (t == NULL || (row = clarus_pk_table_find(t, size, &ch, 1)) < 0)
        return 0;
    name = clarus_pk_table_cell(t, size, (uint32_t)row, 1, &len);
    if (name == NULL)
        return 0;
    return clarus_buf_append(out, name, len) == 0 ? 0 : CLARUS_E_NOMEM;
}

/* ---- a token taken apart ----------------------------------------------------------------------- */

typedef struct rd_tok {
    const uint8_t *s;
    uint32_t       len, lead, cend;
} rd_tok;

static void rd_parse(const clarus_langdata *d, const uint8_t *s, uint32_t len, rd_tok *r)
{
    uint32_t i = 0, j = len;

    memset(r, 0, sizeof *r);
    r->s = s;
    r->len = len;
    while (i < len && (is_opener(s[i]) || is_dquote(s[i]) || (is_squote(s[i]) && i + 1 < len && is_alnum(d, s[i + 1]) && false)))
        i++;
    while (j > i && (is_mark(s[j - 1]) || is_closer(s[j - 1]) || is_dquote(s[j - 1])))
        j--;
    r->lead = i;
    r->cend = j > i ? j : i;
}

typedef enum { G_NONE = 0, G_COMMA, G_SEMI, G_ELLIPSIS, G_STOP, G_QX } group_kind;

typedef struct rd_group {
    group_kind kind;
    char       text[20];
    uint32_t   n, nbracket, nq, nx;
} rd_group;

static void group_of(const uint8_t *s, uint32_t from, uint32_t to, rd_group *g)
{
    uint32_t nc = 0, ns = 0, nm = 0, nd = 0, ne = 0;

    memset(g, 0, sizeof *g);
    for (uint32_t k = from; k < to; k++) {
        uint8_t c = s[k];

        if (is_closer(c)) {
            g->nbracket++;
            continue;
        }
        if (!is_mark(c))
            continue;
        switch (c) {
        case '?': g->nq++; break;
        case '!': g->nx++; break;
        case ':': nc++; break;
        case ';': ns++; break;
        case ',': nm++; break;
        case '.': nd++; break;
        default:  ne++; break;
        }
        if (c == B_ELLIPSIS) {
            if (g->n + 3 <= 15) {
                memcpy(g->text + g->n, "...", 3);
                g->n += 3;
            }
        } else if (g->n < 15) {
            g->text[g->n++] = (char)c;
        }
    }
    g->text[g->n] = 0;
    if (g->nq + g->nx + nc + ns + nm + nd + ne == 0)
        g->kind = G_NONE;
    else if (g->nq != 0 || g->nx != 0)
        g->kind = G_QX;
    else if (nc != 0)
        g->kind = G_STOP;
    else if (nd != 0 && nm == 0 && ns == 0 && ne == 0)
        g->kind = nd >= 3 ? G_ELLIPSIS : G_STOP;
    else if (ns != 0)
        g->kind = G_SEMI;
    else if (nm != 0)
        g->kind = G_COMMA;
    else
        g->kind = G_ELLIPSIS;
}

/* ---- is the stop silent ------------------------------------------------------------------------- */

/* Single letter or dotted/hyphenated initialism (S.N.C.F, J.-C): its period is silent. */
static bool silent_stop(const clarus_langdata *d, const rd_tok *r)
{
    const uint8_t *c = r->s + r->lead;
    uint32_t n = r->cend - r->lead;

    if (n == 1 && is_letter(d, c[0]))
        return true;
    if (n >= 3) {
        for (uint32_t k = 0; k < n; k++) {
            if ((k & 1u) == 0 ? !is_letter(d, c[k]) : (c[k] != '.' && c[k] != '-'))
                return false;
        }
        return (n & 1u) == 1u;
    }
    return false;
}

static uint32_t skip_openers(const clarus_tok *t)
{
    uint32_t k = 0;

    while (k < t->len && (is_opener(t->s[k]) || is_dquote(t->s[k]) || is_squote(t->s[k])))
        k++;
    return k;
}

/* Returns true if the next token starts (after quotes/openers) with an uppercase letter or digit. */
static bool begins_sentence(const clarus_langdata *d, const clarus_tok *next)
{
    uint32_t k = skip_openers(next);

    if (k >= next->len)
        return false;
    return is_digit(d, next->s[k]) || is_upper(d, next->s[k]);
}

static bool only_dashes(const clarus_tok *t)
{
    bool dash = false;

    for (uint32_t k = 0; k < t->len; k++) {
        if (is_dash(t->s[k]))
            dash = true;
        else if (!is_dquote(t->s[k]) && !is_squote(t->s[k]) && !is_opener(t->s[k]))
            return false;
    }
    return dash;
}

static int decide(clarus_front *fe, const clarus_tok *tok, const clarus_tok *next, group_kind *kind, rd_group *g,
                  rd_tok *r, bool *silent)
{
    const clarus_langdata *d = clarus_front_data(fe);
    clarus_tok store;

    rd_parse(d, tok->s, tok->len, r);
    group_of(tok->s, r->cend, tok->len, g);
    *kind = g->kind;
    *silent = false;
    for (int i = 1; next != NULL && only_dashes(next) && i < 8; i++) {
        if (clarus_front_peek(fe, i + 1, &store) != 1) {
            next = NULL;
            break;
        }
        next = &store;
    }
    if (g->kind == G_SEMI && g->n == 1)
        return CLARUS_SE_YES;
    if (g->kind != G_STOP && g->kind != G_QX)
        return CLARUS_SE_NO;
    if (g->kind == G_STOP && g->n == 1 && g->text[0] == '.' && silent_stop(d, r)) {
        *silent = true;
        return next == NULL ? CLARUS_SE_YES : CLARUS_SE_NO;
    }
    if (g->kind == G_QX) {
        if (next == NULL)
            return CLARUS_SE_YES;
        return begins_sentence(d, next) ? CLARUS_SE_YES : CLARUS_SE_NO;
    }
    return CLARUS_SE_YES;
}

int fl_sentence_end(clarus_front *fe, const clarus_tok *tok, const clarus_tok *next)
{
    group_kind k;
    rd_group g;
    rd_tok r;
    bool silent;

    if ((tok->flags & CLARUS_TK_REPLACED) != 0)
        return CLARUS_SE_NO;
    return decide(fe, tok, next, &k, &g, &r, &silent);
}

/* ---- the break a tail makes -------------------------------------------------------------------- */

static int brk(clarus_front *fe, int kind, const char *mark, const char *text)
{
    return clarus_front_emit_break_text(fe, kind, CLARUS_MS_MODEL, mark, text);
}

static int tail_breaks(clarus_front *fe, const clarus_tok *tok, const rd_tok *r, const rd_group *g, int se, bool silent,
                       bool more)
{
    const char *mark = g->n != 0 ? g->text : NULL;
    int rc = 0;

    if (g->kind == G_NONE) {
        if (g->nbracket != 0 && more)
            return brk(fe, CLARUS_BK_COMMA, NULL, ")");
        return 0;
    }
    if (silent)
        return 0;
    switch (g->kind) {
    case G_SEMI:
        return brk(fe, CLARUS_BK_SEMICOLON, mark, mark);
    case G_STOP:
    case G_QX:
        return brk(fe, se == CLARUS_SE_NO ? CLARUS_BK_COMMA : CLARUS_BK_SENTENCE, mark, mark);
    default:
        rc = brk(fe, CLARUS_BK_COMMA, mark, mark);
        break;
    }
    (void)tok;
    (void)r;
    return rc;
}

/* ---- the core ----------------------------------------------------------------------------------- */

static int emit_name(clarus_front *fe, uint8_t ch)
{
    clarus_buf b = CLARUS_BUF_INIT;
    int rc = fl_char_name(fe, ch, 0, &b);

    if (rc == 0 && b.len != 0)
        rc = clarus_front_emit_text(fe, b.p, b.len, SKIP_ALL);
    clarus_buf_free(&b);
    return rc < 0 ? rc : 0;
}

/* Elided clitics (monosyllabic articles/pronouns/conjunctions and qu- compounds including quelqu'
   before un/une, Riegel et al. 2016): a pure-consonant clitic attaches to the following word's onset. */
static bool is_clitic(const uint8_t *s, size_t n)
{
    static const char *const t[] = { "l", "d", "j", "m", "t", "s", "n", "c", "qu", "jusqu", "lorsqu", "puisqu", "quoiqu", "quelqu" };

    for (size_t k = 0; k < sizeof t / sizeof t[0]; k++)
        if (strlen(t[k]) == n && memcmp(t[k], s, n) == 0)
            return true;
    return false;
}

/* One written word: letters, apostrophes inside it kept as one apostrophe; an elided clitic and the
   word it is written with are two words. */
static int emit_piece(clarus_front *fe, const uint8_t *s, uint32_t n, bool hyphen_after)
{
    const clarus_langdata *d = clarus_front_data(fe);
    uint8_t buf[96];
    uint32_t m = 0, cut = 0;

    for (uint32_t i = 0; i < n && m + 2 < sizeof buf; i++) {
        if (is_squote(s[i]))
            buf[m++] = '\'';
        else if (is_letter(d, s[i]))
            buf[m++] = lower_of(d, s[i]);
    }
    if (m == 0)
        return 0;
    while (m > 0 && buf[m - 1] == '\'')
        m--;
    for (uint32_t i = 0; i < m; i++)
        if (buf[i] == '\'') {
            if (i > 0 && i + 1 < m && is_clitic(buf, i))
                cut = i + 1;
            break;
        }
    if (cut != 0) {
        if (clarus_front_emit_word(fe, buf, cut, 0) < 0)
            return CLARUS_E_NOMEM;
        memmove(buf, buf + cut, m - cut);
        m -= cut;
    }
    if (hyphen_after)
        buf[m++] = '-';
    if (m == 0)
        return 0;
    return clarus_front_emit_word(fe, buf, m, 0) < 0 ? CLARUS_E_NOMEM : 0;
}

static bool is_vowel_start(const clarus_langdata *d, const uint8_t *s, uint32_t n)
{
    return n > 0 && fl_vowel_letter(lower_of(d, s[0]));
}

static int expand_core(clarus_front *fe, const uint8_t *c, uint32_t n)
{
    const clarus_langdata *d = clarus_front_data(fe);
    uint32_t i = 0;
    int rc;

    while (i < n) {
        uint32_t j = i;

        if (is_digit(d, c[i])) {
            uint32_t e = i;

            while (e < n && is_digit(d, c[e]))
                e++;
            if (e + 1 < n && (c[e] == ',' || c[e] == '.') && is_digit(d, c[e + 1])) {
                uint32_t f = e + 1;

                while (f < n && is_digit(d, c[f]))
                    f++;
                if ((rc = fl_number(fe, c + i, e - i, c + e + 1, f - e - 1, true)) != 0)
                    return rc;
                i = f;
            } else {
                if ((rc = fl_number(fe, c + i, e - i, NULL, 0, false)) != 0)
                    return rc;
                i = e;
            }
            continue;
        }
        if (is_letter(d, c[i])) {
            /* a compound of numerals joined by hyphens (vingt-deux, soixante-dix-sept) is one word */
            uint32_t e = i, pieces = 0;
            bool all = true;

            while (e < n && all) {
                uint32_t b = e;
                uint8_t low[24];

                while (e < n && is_letter(d, c[e]))
                    e++;
                if (e == b || e - b >= sizeof low) {
                    all = false;
                    break;
                }
                for (uint32_t q = b; q < e; q++)
                    low[q - b] = lower_of(d, c[q]);
                all = fl_numeral_word(d, low, e - b) ||
                      (e - b > 3 && low[e - b - 1] == 's' && fl_numeral_word(d, low, e - b - 1));
                pieces++;
                if (all && e < n && c[e] == '-' && e + 1 < n && is_letter(d, c[e + 1]))
                    e++;
                else
                    break;
            }
            if (all && pieces >= 2 && e > i) {
                uint8_t buf[96];
                uint32_t m = 0;

                for (uint32_t q = i; q < e && m + 1 < sizeof buf; q++)
                    buf[m++] = is_letter(d, c[q]) ? lower_of(d, c[q]) : (uint8_t)'-';
                if (clarus_front_emit_word(fe, buf, m, 0) < 0)
                    return CLARUS_E_NOMEM;
                i = e;
                continue;
            }
        }
        if (is_alnum(d, c[i]) || is_squote(c[i])) {

            while (j < n && (is_letter(d, c[j]) || is_squote(c[j])))
                j++;
            /* a hyphen after the piece, and what follows it */
            {
                bool hy = j < n && is_dash(c[j]) && j + 1 < n && is_letter(d, c[j + 1]);
                uint32_t k = j + 1, e = k;

                if (hy) {
                    while (e < n && (is_letter(d, c[e]) || is_squote(c[e])))
                        e++;
                    {
                        char cls[16];
                        uint8_t low[24];
                        uint32_t m = 0;
                        unsigned fi;

                        for (uint32_t q = k; q < e && m < sizeof low; q++)
                            low[m++] = lower_of(d, c[q]);
                        fi = fl_func_info(d, low, m, cls);
                        hy = (fi & FI_WEAK) != 0 && (strcmp(cls, "pron-subj") == 0 || strcmp(cls, "pron-obj") == 0 ||
                                                     strcmp(cls, "dem") == 0) && is_vowel_start(d, c + k, e - k);
                        /* the euphonic t of -t-il goes with the pronoun that follows it */
                        if (j - i == 1 && lower_of(d, c[i]) == 't')
                            hy = false;
                    }
                }
                if (j - i == 1 && lower_of(d, c[i]) == 't' && i > 0 && is_dash(c[i - 1]) && j < n && is_dash(c[j]) &&
                    j + 1 < n) {
                    /* t between hyphens: with the next piece */
                    uint32_t e2 = j + 1;

                    while (e2 < n && (is_letter(d, c[e2]) || is_squote(c[e2])))
                        e2++;
                    {
                        uint8_t buf[40];
                        uint32_t m = 0;

                        buf[m++] = 't';
                        for (uint32_t q = j + 1; q < e2 && m < sizeof buf; q++)
                            buf[m++] = is_squote(c[q]) ? '\'' : lower_of(d, c[q]);
                        if (clarus_front_emit_word(fe, buf, m, 0) < 0)
                            return CLARUS_E_NOMEM;
                    }
                    i = e2;
                    continue;
                }
                if ((rc = emit_piece(fe, c + i, j - i, hy)) != 0)
                    return rc;
            }
            i = j;
            continue;
        }
        if (is_dash(c[i])) {
            i++;
            continue;
        }
        /* a mark or symbol inside the token */
        if (c[i] == ',' || c[i] == ';') {
            if ((rc = brk(fe, c[i] == ';' ? CLARUS_BK_SEMICOLON : CLARUS_BK_COMMA, c[i] == ';' ? ";" : ",", c[i] == ';' ? ";" : ",")) != 0)
                return rc;
            i++;
            continue;
        }
        if (c[i] == '(' ) {
            if ((rc = brk(fe, CLARUS_BK_COMMA, NULL, "(")) != 0)
                return rc;
            i++;
            continue;
        }
        if (is_dquote(c[i]) || is_closer(c[i])) {
            i++;
            continue;
        }
        if ((rc = emit_name(fe, c[i])) != 0)
            return rc;
        i++;
    }
    return 0;
}

int fl_expand(clarus_front *fe, const clarus_tok *tok)
{
    const clarus_langdata *d = clarus_front_data(fe);
    rd_tok r;
    rd_group g;
    group_kind k;
    clarus_tok next, *np = NULL;
    bool silent;
    int rc, se;

    if (clarus_front_peek(fe, 1, &next) == 1)
        np = &next;
    se = (tok->flags & CLARUS_TK_REPLACED) != 0 ? CLARUS_SE_NO : decide(fe, tok, np, &k, &g, &r, &silent);
    if ((tok->flags & CLARUS_TK_REPLACED) != 0) {
        rd_parse(d, tok->s, tok->len, &r);
        group_of(tok->s, r.cend, tok->len, &g);
        silent = false;
    }
    /* the openers: a bracket breaks, a quotation mark does nothing */
    for (uint32_t i = 0; i < r.lead; i++)
        if (is_opener(tok->s[i]) && (tok->flags & CLARUS_TK_FIRST) == 0 && (rc = brk(fe, CLARUS_BK_COMMA, NULL, "(")) != 0)
            return rc;
    if (r.cend > r.lead) {
        bool handled = false;
        unsigned consumed = 0;

        if ((rc = fl_special(fe, tok, tok->s + r.lead, r.cend - r.lead, r.cend == tok->len && np != NULL, &consumed, &handled)) != 0)
            return rc;
        if (!handled && (rc = expand_core(fe, tok->s + r.lead, r.cend - r.lead)) != 0)
            return rc;
        if (consumed != 0) {
            /* the tokens read with this one: the last of them has the marks, if any, that end the reading */
            clarus_tok last, after, *ap = NULL;
            rd_tok r2;
            rd_group g2;
            group_kind k2;
            bool sil2;
            int se2;

            if (clarus_front_peek(fe, (int)consumed, &last) != 1)
                return CLARUS_E_INTERNAL;
            if (clarus_front_peek(fe, (int)consumed + 1, &after) == 1)
                ap = &after;
            se2 = decide(fe, &last, ap, &k2, &g2, &r2, &sil2);
            if ((rc = clarus_front_consume(fe, consumed)) != 0)
                return rc;
            if ((rc = tail_breaks(fe, &last, &r2, &g2, se2, sil2, ap != NULL)) != 0)
                return rc;
            return 0;
        }
    } else if (r.cend == r.lead && r.lead < tok->len) {
        uint32_t dashes = 0;

        for (uint32_t i = 0; i < tok->len; i++)
            if (is_dash(tok->s[i]))
                dashes++;
        if (dashes != 0 && g.kind == G_NONE && (tok->flags & CLARUS_TK_FIRST) == 0 && (rc = brk(fe, CLARUS_BK_COMMA, NULL, "-")) != 0)
            return rc;
    }
    return tail_breaks(fe, tok, &r, &g, se, silent, np != NULL);
}
