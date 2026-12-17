/*
 * lang/es/src/reader.c -- Spanish sentence segmentation and token expansion.
 *
 * Spoken punctuation names come from table/punct-names and table/sym.
 *   es_expand handles leading marks (brackets break, quotes are silent, inverted `¿`/`¡` break
 *   unless preceded by a break or utterance start), dispatches numbers and abbreviations (num.c,
 *   abbrev.c), and splits remaining tokens on internal delimiters (`.`, `!`, `?`, `:`, `/`, closers).
 *   es_sentence_end ends sentences on `.` or `:` (except single-letter initials and dotted
 *   initialisms), on `!` or `?` unless followed by a lowercase word, and closes stretches on `;`.
 */
#include <string.h>

#include "es.h"
#include "lang/langdata.h"
#include "pack/schema.h"
#include "text/dict.h"

enum {
    B_EURO = 0x80, B_ELLIPSIS = 0x85, B_LSQUO = 0x91, B_RSQUO = 0x92, B_LDQUO = 0x93, B_RDQUO = 0x94,
    B_ENDASH = 0x96, B_EMDASH = 0x97, B_IEXCL = 0xA1, B_LAQUO = 0xAB, B_RAQUO = 0xBB, B_IQUEST = 0xBF,
    GROUP_MAX = 16,
    SKIP_ALL = (1u << CLARUS_DICT_MAIN) | (1u << CLARUS_DICT_ROOT) | (1u << CLARUS_DICT_ABBV)
};

/* ---- bytes ------------------------------------------------------------------------------------ */

bool es_is_letter(const clarus_langdata *d, uint8_t b)
{
    return d != NULL && d->charset != NULL ? d->charset[b].klass == CLARUS_CH_LETTER : clarus_is_alpha(b);
}

bool es_is_digit(const clarus_langdata *d, uint8_t b)
{
    return d != NULL && d->charset != NULL ? d->charset[b].klass == CLARUS_CH_DIGIT : clarus_is_digit(b);
}

bool es_is_upper(const clarus_langdata *d, uint8_t b)
{
    return d != NULL && d->charset != NULL ? (d->charset[b].flags & CLARUS_CHF_UPPER) != 0 : clarus_is_upper(b);
}

uint8_t es_lower(const clarus_langdata *d, uint8_t b)
{
    if (d != NULL && d->charset != NULL)
        return d->charset[b].lower;
    return clarus_is_upper(b) ? (uint8_t)(b + 32) : b;
}

static bool is_alnum(const clarus_langdata *d, uint8_t b) { return es_is_letter(d, b) || es_is_digit(d, b); }
static bool is_mark(uint8_t b)
{
    return b == '.' || b == ',' || b == ';' || b == ':' || b == '!' || b == '?' || b == B_ELLIPSIS;
}
static bool is_squote(uint8_t b) { return b == '\'' || b == B_LSQUO || b == B_RSQUO; }
static bool is_dquote(uint8_t b)
{
    return b == '"' || b == B_LDQUO || b == B_RDQUO || b == B_LAQUO || b == B_RAQUO;
}
static bool is_inv(uint8_t b) { return b == B_IQUEST || b == B_IEXCL; }
static bool is_opener(uint8_t b) { return b == '(' || b == '[' || b == '{'; }
static bool is_closer(uint8_t b) { return b == ')' || b == ']' || b == '}'; }
static bool is_dash(uint8_t b) { return b == '-' || b == B_ENDASH || b == B_EMDASH; }

/* ---- the table of names ----------------------------------------------------------------------- */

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

int es_reader_ready(const clarus_langdata *d)
{
    size_t size;

    return table_of(d, "table/punct-names", &size) == NULL ? CLARUS_E_DATA : 0;
}

static const uint8_t *mark_name(const clarus_langdata *d, uint8_t mark, size_t *len)
{
    size_t size;
    const clarus_pk_table *t = table_of(d, "table/punct-names", &size);
    int row;

    if (t == NULL || (row = clarus_pk_table_find(t, size, &mark, 1)) < 0)
        return NULL;
    return clarus_pk_table_cell(t, size, (uint32_t)row, 1, len);
}

static int named(clarus_front *fe, uint8_t mark)
{
    size_t n;
    const uint8_t *name = mark_name(clarus_front_data(fe), mark, &n);
    int rc;

    if (name == NULL)
        return 0;
    rc = clarus_front_emit_text(fe, name, n, SKIP_ALL);
    return rc < 0 ? rc : 0;
}

/* the cell `col` of the row for the one byte `ch` of a table of the pack, NULL if there is none */
static const uint8_t *byte_cell(const clarus_langdata *d, const char *section, uint8_t ch, uint32_t col, size_t *len)
{
    size_t size;
    const clarus_pk_table *t = table_of(d, section, &size);
    int row;

    if (t == NULL || (row = clarus_pk_table_find(t, size, &ch, 1)) < 0)
        return NULL;
    return clarus_pk_table_cell(t, size, (uint32_t)row, col, len);
}

/* Spoken name of a character: mode 0 reads text symbols via table/punct-names and table/sym; mode 1
   spells letters (accented vowels with `con tilde`) and digits without punctuation; mode 2 also names marks. */
int es_char_name(clarus_front *fe, uint8_t ch, int mode, clarus_buf *out)
{
    const clarus_langdata *d = clarus_front_data(fe);
    size_t n = 0;
    const uint8_t *name = NULL;

    if (es_is_letter(d, ch))
        name = mode == 0 ? NULL : byte_cell(d, "table/letters", es_lower(d, ch), 1, &n);
    else if (es_is_digit(d, ch))
        name = mode == 0 ? NULL : es_digit_word(d, ch - '0', &n);
    else if (mode != 1)
        name = (name = byte_cell(d, "table/punct-names", ch, 1, &n)) != NULL ? name : byte_cell(d, "table/sym", ch, 1, &n);
    if (name == NULL || n == 0)
        return 0;
    return clarus_buf_append(out, name, n) == 0 ? 0 : CLARUS_E_NOMEM;
}

/* ---- a token taken apart ---------------------------------------------------------------------- */

typedef struct rd_tok {
    const uint8_t *s;
    uint32_t       len, lead, cend, aend;
} rd_tok;

static void rd_parse(const uint8_t *s, uint32_t len, rd_tok *r)
{
    uint32_t i = 0, j;

    memset(r, 0, sizeof *r);
    r->s = s;
    r->len = len;
    while (i < len && (is_opener(s[i]) || is_dquote(s[i]) || is_inv(s[i]) || is_squote(s[i])))
        i++;
    j = len;
    while (j > i && (is_mark(s[j - 1]) || is_closer(s[j - 1]) || is_dquote(s[j - 1]) || is_squote(s[j - 1])))
        j--;
    r->lead = i;
    r->cend = j > i ? j : i;
    r->aend = r->cend;
    while (r->aend < len && is_mark(s[r->aend]))
        r->aend++;
}

/* The core of a token: where the marks and quotation marks in front of it end (*lead) and where the
   ones behind it begin (*cend). */
void es_core(const uint8_t *s, uint32_t len, uint32_t *lead, uint32_t *cend)
{
    rd_tok r;

    rd_parse(s, len, &r);
    *lead = r.lead;
    *cend = r.cend;
}

typedef enum { G_NONE = 0, G_COMMA, G_SEMI, G_ELLIPSIS, G_STOP, G_QX } group_kind;

typedef struct rd_group {
    group_kind kind;
    char       text[GROUP_MAX + 4];
    uint32_t   n;
    uint32_t   nbracket;
    char       closer;
} rd_group;

static void group_of(const uint8_t *s, uint32_t from, uint32_t to, rd_group *g)
{
    uint32_t nq = 0, nx = 0, nc = 0, ns = 0, nm = 0, nd = 0, ne = 0;

    memset(g, 0, sizeof *g);
    for (uint32_t k = from; k < to; k++) {
        uint8_t c = s[k];

        if (is_closer(c)) {
            g->nbracket++;
            g->closer = (char)c;
            continue;
        }
        if (!is_mark(c))
            continue;
        switch (c) {
        case '?': nq++; break;
        case '!': nx++; break;
        case ':': nc++; break;
        case ';': ns++; break;
        case ',': nm++; break;
        case '.': nd++; break;
        default:  ne++; break;
        }
        if (c == B_ELLIPSIS) {
            if (g->n + 3 <= GROUP_MAX) {
                memcpy(g->text + g->n, "...", 3);
                g->n += 3;
            }
        } else if (g->n < GROUP_MAX) {
            g->text[g->n++] = (char)c;
        }
    }
    g->text[g->n] = 0;
    if (nq + nx + nc + ns + nm + nd + ne == 0)
        g->kind = G_NONE;
    else if (nq != 0 || nx != 0)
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

/* What the plan shows of the characters that made a pause: on a token of nothing but marks, the
   marks as written; otherwise the last byte of the tail (an ellipsis character as three stops). */
static const char *tail_text(const clarus_tok *tok, uint32_t lead, uint32_t cend, group_kind kind, bool more,
                             char out[24])
{
    uint32_t n = tok->len, from = n;

    if (n == 0)
        return NULL;
    if (cend == lead) {
        for (uint32_t k = lead; k < n; k++)
            if (is_mark(tok->s[k])) {
                from = k;
                break;
            }
        if (from < n && n - from < 23) {
            memcpy(out, tok->s + from, n - from);
            out[n - from] = 0;
            if (memchr(out, B_ELLIPSIS, n - from) == NULL)
                return out;
        }
    }
    from = n - 1;
    if (kind == G_COMMA && more)
        while (from > cend && !is_mark(tok->s[from]))
            from--;
    if (tok->s[from] == B_ELLIPSIS)
        return "...";
    out[0] = (char)tok->s[from];
    out[1] = 0;
    return out;
}

static int brk(clarus_front *fe, int kind, const char *mark, const char *text)
{
    return clarus_front_emit_break_text(fe, kind, CLARUS_MS_MODEL, mark, text);
}

/* ---- is the stop silent ----------------------------------------------------------------------- */

/* A single letter, or a dotted initialism (letter, stop, letter ... with every piece one letter):
   its stop never ends the sentence. */
static bool silent_stop(const clarus_langdata *d, const rd_tok *r)
{
    const uint8_t *c = r->s + r->lead;
    uint32_t n = r->cend - r->lead;

    if (n == 1 && es_is_letter(d, c[0]))
        return true;
    if (n >= 3 && (n & 1u) == 1u) {
        for (uint32_t k = 0; k < n; k++)
            if ((k & 1u) != 0 ? c[k] != '.' : !es_is_letter(d, c[k]))
                return false;
        return true;
    }
    return false;
}

static uint32_t skip_openers(const clarus_tok *t)
{
    uint32_t k = 0;

    while (k < t->len && (is_opener(t->s[k]) || is_dquote(t->s[k]) || is_squote(t->s[k]) || is_inv(t->s[k])))
        k++;
    return k;
}

/* Does the next token begin, after quotation marks, brackets and inverted marks, with a letter
   written small? Then `!` and `?` before it do not end the sentence. */
static bool begins_small(const clarus_langdata *d, const clarus_tok *next)
{
    uint32_t k = skip_openers(next);

    if (k >= next->len)
        return false;
    return es_is_letter(d, next->s[k]) && !es_is_upper(d, next->s[k]);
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

static const clarus_tok *deciding_token(const clarus_front *fe, const clarus_tok *next, clarus_tok *store)
{
    int i = 1;

    for (; next != NULL && only_dashes(next) && i < 8; i++) {
        if (clarus_front_peek(fe, i + 1, store) != 1)
            return NULL;
        next = store;
    }
    return next;
}

static int decide(clarus_front *fe, const clarus_tok *tok, const clarus_tok *next, bool emit)
{
    const clarus_langdata *d = clarus_front_data(fe);
    clarus_tok store;
    char tt[24];
    rd_tok r;
    rd_group g;
    int rc, e;

    rd_parse(tok->s, tok->len, &r);
    group_of(tok->s, r.cend, tok->len, &g);
    if (g.kind == G_QX)
        next = deciding_token(fe, next, &store);
    if (g.kind == G_SEMI && g.n == 1)
        return CLARUS_SE_YES;
    if (g.kind != G_STOP && g.kind != G_QX)
        return CLARUS_SE_NO;
    if (g.kind == G_STOP && g.n == 1 && g.text[0] == '.' && silent_stop(d, &r))
        return CLARUS_SE_NO;
    if (g.kind == G_STOP && g.n == 1 && g.text[0] == '.' && es_abbr_has_stop(fe, tok->s + r.lead, r.cend - r.lead) &&
        next != NULL) {
        /* the stop of an abbreviation that is expanded ends no sentence before a small letter or a digit */
        uint32_t k = skip_openers(next);

        if (k < next->len && (es_is_digit(d, next->s[k]) || begins_small(d, next)))
            return CLARUS_SE_NO;
    }
    if (g.kind == G_QX)
        rc = next == NULL ? ((tok->flags & CLARUS_TK_BEFORE_PRON) ? CLARUS_SE_YES : CLARUS_SE_WAIT)
                          : begins_small(d, next) ? CLARUS_SE_NO : CLARUS_SE_YES;
    else
        rc = CLARUS_SE_YES;
    if (emit && (e = brk(fe, rc == CLARUS_SE_NO ? CLARUS_BK_COMMA : CLARUS_BK_SENTENCE, g.text,
                         tail_text(tok, r.lead, r.cend, g.kind, next != NULL, tt))) < 0)
        return e;
    return rc;
}

int es_sentence_end(clarus_front *fe, const clarus_tok *tok, const clarus_tok *next)
{
    return decide(fe, tok, next, false);
}

/* ---- reading a core --------------------------------------------------------------------------- */

typedef struct rd_ctx {
    clarus_front          *fe;
    const clarus_langdata *d;
    const clarus_tok      *tok;
    bool                adjacent;       /* the last thing before this point is a break, or nothing */
} rd_ctx;

static int read_part(rd_ctx *c, const uint8_t *p, uint32_t n, bool whole);

/* A piece that begins with digits, read as a number as far as the number reader goes; what it leaves is
   read on by the ordinary reading. */
static int read_digits(rd_ctx *c, const uint8_t *p, uint32_t n)
{
    size_t used = 0;
    unsigned consumed = 0;
    int rc = es_try_number(c->fe, p, n, false, &used, &consumed);

    if (rc < 0)
        return rc;
    if (rc > 0) {
        c->adjacent = false;
        return used < n ? read_part(c, p + used, (uint32_t)(n - used), false) : 0;
    }
    return read_part(c, p, n, false);
}

/* a run of letters and digits: a digit run is a number, a letter run a word, each read apart */
static int read_alnum(rd_ctx *c, const uint8_t *p, uint32_t n)
{
    uint32_t a = 0;
    int rc;

    while (a < n) {
        uint32_t b = a + 1;
        bool dig = es_is_digit(c->d, p[a]);

        while (b < n && es_is_digit(c->d, p[b]) == dig)
            b++;
        if (dig) {
            if ((rc = read_digits(c, p + a, b - a)) < 0)
                return rc;
        } else if (a > 0 && (rc = es_try_abbrev(c->fe, p + a, b - a, p[a - 1] == '1' && (a == 1 || !es_is_digit(c->d, p[a - 2])))) != 0) {
            if (rc < 0)
                return rc;
            c->adjacent = false;
        } else if (b < n && es_is_digit(c->d, p[b]) && (rc = es_spell_letters(c->fe, p + a, b - a)) != 0) {
            if (rc < 0)
                return rc;                  /* letters that stand before digits are named, letter by letter */
            c->adjacent = false;
        } else if ((rc = read_part(c, p + a, b - a, false)) < 0) {
            return rc;
        }
        a = b;
    }
    return 0;
}

static int read_part(rd_ctx *c, const uint8_t *p, uint32_t n, bool whole)
{
    uint8_t *low;
    int rc;

    (void)whole;
    /* A long run of digits is read a number at a time by going round again, so its length costs no
       stack. */
    for (;;) {
        if (n == 0)
            return 0;
        if (p != c->tok->s || n != c->tok->body) {      /* the front end looked the whole token up */
            if ((rc = clarus_front_main(c->fe, p, n)) != 0) {
                c->adjacent = false;
                return rc < 0 ? rc : 0;
            }
        }
        {
            bool dig = false, let = false;

            for (uint32_t k = 0; k < n; k++) {
                dig = dig || es_is_digit(c->d, p[k]);
                let = let || es_is_letter(c->d, p[k]);
            }
            if (dig && let)
                return read_alnum(c, p, n);
            if (dig && !let) {
                size_t used = 0;
                unsigned consumed = 0;

                rc = es_try_number(c->fe, p, n, false, &used, &consumed);
                if (rc < 0)
                    return rc;
                if (rc > 0) {
                    c->adjacent = false;
                    if (used >= n)
                        return 0;
                    p += used;                  /* what the number left: round again, not a call */
                    n -= (uint32_t)used;
                    continue;
                }
            }
        }
        {
            bool all_letters = true, spelled = false;

            for (uint32_t k = 0; k < n; k++)
                all_letters = all_letters && es_is_letter(c->d, p[k]);
            if (all_letters && n <= 7) {
                rc = es_try_roman(c->fe, p, n);
                if (rc < 0)
                    return rc;
                if (rc > 0) {
                    c->adjacent = false;
                    return 0;
                }
            }
            if (all_letters) {
                rc = es_try_letters(c->fe, p, n, &spelled);
                if (rc < 0)
                    return rc;
                if (spelled) {
                    c->adjacent = false;
                    return 0;
                }
            }
        }
        low = clarus_arena_alloc(clarus_front_arena(c->fe), n, 1);
        if (low == NULL)
            return CLARUS_E_NOMEM;
        for (uint32_t k = 0; k < n; k++)
            low[k] = es_lower(c->d, p[k]);
        rc = clarus_front_emit_word(c->fe, low, n, 0);
        if (rc < 0)
            return rc;
        c->adjacent = false;
        return 0;
    }
}

/* the letters of a piece named one by one, its digits read as numbers (a piece of an address) */
static int read_spelled(rd_ctx *c, const uint8_t *p, uint32_t n)
{
    uint32_t a = 0;
    int rc;

    while (a < n) {
        uint32_t b = a + 1;
        bool dig = es_is_digit(c->d, p[a]);

        while (b < n && es_is_digit(c->d, p[b]) == dig)
            b++;
        if (dig) {
            if ((rc = read_digits(c, p + a, b - a)) < 0)
                return rc;
        } else if ((rc = es_spell_letters(c->fe, p + a, b - a)) < 0) {
            return rc;
        }
        c->adjacent = false;
        a = b;
    }
    return 0;
}

/* A break, unless the last thing before it is a break or nothing: two that meet make one pause. */
static int one_break_text(rd_ctx *c, int kind, const char *mark, const char *text)
{
    if (c->adjacent)
        return 0;
    c->adjacent = true;
    return clarus_front_emit_break_text(c->fe, kind, CLARUS_MS_MODEL, mark, text);
}

static const char *dash_text(const uint8_t *s, uint32_t a, uint32_t b, char out[12])
{
    uint32_t n = b - a;

    if (n == 0 || n > 8)
        return "-";
    for (uint32_t k = 0; k < n; k++)
        if (s[a + k] != '-')
            return "-";
    memcpy(out, s + a, n);
    out[n] = 0;
    return out;
}

/* Expands token core s[a..b), splitting on internal punctuation delimiters. */
static int read_cut(rd_ctx *c, const uint8_t *s, uint32_t a, uint32_t b, bool whole)
{
    const clarus_langdata *d = c->d;
    uint32_t run = a, p = a;
    bool cut = false, after_at = false;
    char dt[12];
    int rc;

    while (p < b) {
        uint8_t ch = s[p];
        uint32_t q = p + 1;

        if (is_alnum(d, ch)) {
            p++;
            continue;
        }
        if (p > run) {
            /* the piece of an e-mail address that stands before the @ is named letter by letter (convention K1) */
            if (ES_CONV(ES_CV_K1) && ch == '@' && q < b && is_alnum(d, s[q]))
                rc = read_spelled(c, s + run, p - run);
            else
                rc = read_part(c, s + run, p - run, false);
            if (rc < 0)
                return rc;
        }
        cut = true;
        if (ch == '@' && q < b && is_alnum(d, s[q]))
            after_at = true;
        if (is_dash(ch) && after_at && q < b && is_alnum(d, s[q]) && p > a && is_alnum(d, s[p - 1])) {
            /* a hyphen in the domain is said, by the orthography's name of the mark (Ortografia ch. III) */
            rc = clarus_front_emit_text(c->fe, (const uint8_t *)"guion", 5, SKIP_ALL);
            c->adjacent = false;
        } else if (is_dash(ch)) {               /* a hyphen joins; two, or an em dash, break */
            bool em = false;

            for (q = p; q < b && is_dash(s[q]); q++)
                em = em || s[q] == B_EMDASH;
            rc = q - p >= 2 || em ? one_break_text(c, CLARUS_BK_COMMA, NULL, dash_text(s, p, q, dt)) : 0;
        } else if (ch == '/') {
            rc = named(c->fe, ch);
            c->adjacent = false;
        } else if (is_mark(ch)) {
            rd_group g;

            for (q = p; q < b && is_mark(s[q]); q++)
                ;
            if (q == p + 1 && p > 0 && q < b && is_alnum(d, s[p - 1]) && is_alnum(d, s[q]) &&
                (ch == '.' || ch == '!' || ch == '?' || ch == ':')) {
                rc = named(c->fe, ch);
                c->adjacent = false;
            } else {
                group_of(s, p, q, &g);
                rc = one_break_text(c, g.kind == G_SEMI ? CLARUS_BK_SEMICOLON : CLARUS_BK_COMMA, g.text, NULL);
            }
        } else if (is_opener(ch)) {
            char bt[2] = { (char)ch, 0 };

            rc = one_break_text(c, CLARUS_BK_COMMA, NULL, bt);
        } else if (is_closer(ch)) {
            if (q < b && is_alnum(d, s[q])) {
                rc = named(c->fe, ch);
                c->adjacent = false;
            } else if (q < b && is_mark(s[q])) {
                rc = 0;
            } else {
                char bt[2] = { (char)ch, 0 };

                rc = one_break_text(c, CLARUS_BK_COMMA, NULL, bt);
            }
        } else if (is_dquote(ch) || is_squote(ch)) {
            rc = 0;
        } else if (is_inv(ch)) {
            rc = q < b ? one_break_text(c, CLARUS_BK_COMMA, NULL, ch == B_IQUEST ? "\xBF" : "\xA1") : 0;
        } else {
            clarus_buf name = CLARUS_BUF_INIT;

            rc = es_char_name(c->fe, ch, 0, &name);
            if (rc == 0 && name.len != 0)
                rc = clarus_front_emit_text(c->fe, name.p, name.len, SKIP_ALL);
            clarus_buf_free(&name);
            if (rc >= 0)
                c->adjacent = false;
        }
        if (rc < 0)
            return rc;
        p = q;
        run = p;
    }
    if (p > run)
        return read_part(c, s + run, p - run, whole && !cut && run == a);
    return 0;
}

static bool after_mark(const clarus_front *fe)
{
    clarus_tok pt;
    uint32_t k;

    if (clarus_front_peek(fe, -1, &pt) != 1 || pt.len == 0)
        return false;
    k = pt.len;
    if (is_opener(pt.s[k - 1]))
        return true;
    while (k > 1 && (is_dquote(pt.s[k - 1]) || is_squote(pt.s[k - 1]) || is_closer(pt.s[k - 1])))
        k--;
    return is_mark(pt.s[k - 1]) || is_closer(pt.s[pt.len - 1]);
}

/* What stands after the core of a token: the break its marks make, or the end of the sentence. `more` says
   a token follows it, and nt is that token. */
static int tail_marks(clarus_front *fe, rd_ctx *c, const clarus_tok *tok, bool replaced, bool more, const clarus_tok *nt)
{
    rd_tok r;
    rd_group g;
    char tt[24];

    rd_parse(tok->s, tok->len, &r);
    group_of(tok->s, r.cend, tok->len, &g);
    switch (g.kind) {
    case G_NONE:
        if (g.nbracket == 0)
            return 0;
        {
            char bt[2] = { g.closer, 0 };

            return one_break_text(c, CLARUS_BK_COMMA, NULL, bt);
        }
    case G_STOP:
    case G_QX:
        if (replaced)
            return brk(fe, CLARUS_BK_SENTENCE, g.text, tail_text(tok, r.lead, r.cend, g.kind, more, tt));
        {
            int e = decide(fe, tok, more ? nt : NULL, true);

            return e < 0 ? e : 0;
        }
    case G_SEMI:
        return one_break_text(c, CLARUS_BK_SEMICOLON, g.text, tail_text(tok, r.lead, r.cend, g.kind, more, tt));
    default:
        return one_break_text(c, CLARUS_BK_COMMA, g.text, tail_text(tok, r.lead, r.cend, g.kind, more, tt));
    }
}

/* does a number begin here: a digit, a currency sign, a sign before a digit, a fraction sign */
static bool number_start(const clarus_langdata *d, const uint8_t *s, uint32_t n)
{
    uint8_t b = n > 0 ? s[0] : 0;

    return n > 0 && (es_is_digit(d, b) || b == B_EURO || b == '$' || b == 0xA3 || b == 0xA5 || b == 0xA2 ||
                     b == 0xBD || b == 0xBC || b == 0xBE ||
                     ((b == '-' || b == '+') && n > 1 && es_is_digit(d, s[1])));
}

int es_expand(clarus_front *fe, const clarus_tok *tok)
{
    const clarus_langdata *d = clarus_front_data(fe);
    rd_ctx c;
    rd_tok r;
    bool replaced = (tok->flags & CLARUS_TK_REPLACED) != 0;
    char tt2[12];
    clarus_tok nt;
    bool more;
    int rc;

    if (tok->len == 0)
        return 0;
    more = !replaced && clarus_front_peek(fe, 1, &nt) == 1;
    if (tok->len == 1 && is_squote(tok->s[0]))
        return named(fe, '\'');
    memset(&c, 0, sizeof c);
    c.fe = fe;
    c.d = d;
    c.tok = tok;
    c.adjacent = !replaced && ((tok->flags & CLARUS_TK_FIRST) != 0 || after_mark(fe));
    rd_parse(tok->s, tok->len, &r);

    /* an inverted mark that stands alone, at the end of the text, is said */
    if (tok->len == 1 && is_inv(tok->s[0]) && !more && !replaced)
        return named(fe, tok->s[0]);

    for (uint32_t k = 0; k < r.lead; k++) {
        if (is_opener(tok->s[k])) {
            char bt[2] = { (char)tok->s[k], 0 };

            if ((rc = one_break_text(&c, CLARUS_BK_COMMA, NULL, bt)) < 0)
                return rc;
        }
        if (is_inv(tok->s[k]) && (rc = one_break_text(&c, CLARUS_BK_COMMA, NULL, tok->s[k] == B_IQUEST ? "\xBF" : "\xA1")) < 0)
            return rc;
    }

    if (r.cend > r.lead) {
        uint32_t from = r.lead, to = r.cend;
        bool lead_break = false, trail_break = false;

        if (!replaced && es_is_initialism(d, tok->s + r.lead, r.cend - r.lead)) {
            if ((rc = es_read_initialism(fe, tok->s + r.lead, r.cend - r.lead)) < 0)
                return rc;
            c.adjacent = false;
            goto marks;
        }

        if (!replaced && (rc = es_try_abbrev(fe, tok->s + r.lead, r.cend - r.lead, -1)) != 0) {
            if (rc < 0)
                return rc;
            c.adjacent = false;
            goto marks;
        }
        if (!replaced && number_start(d, tok->s + r.lead, r.cend - r.lead)) {
            size_t used = 0;
            unsigned consumed = 0;
            bool whole_token = r.lead == 0 && r.cend == tok->len;

            rc = es_try_number(fe, tok->s + r.lead, r.cend - r.lead, whole_token && more, &used, &consumed);
            if (rc < 0)
                return rc;
            if (rc > 0) {
                c.adjacent = false;
                if (consumed > 0) {                 /* the reading took the next tokens in: their marks are written here */
                    clarus_tok last, after;
                    bool more2;

                    if (clarus_front_peek(fe, (int)consumed, &last) != 1)
                        return CLARUS_E_INTERNAL;
                    if ((rc = clarus_front_consume(fe, consumed)) < 0)
                        return rc;
                    more2 = clarus_front_peek(fe, 1, &after) == 1;
                    return tail_marks(fe, &c, &last, false, more2, &after);
                }
                from += (uint32_t)used;
                if (from >= to)
                    goto marks;
            }
        }

        while (from < to && is_dash(tok->s[from])) {
            lead_break = lead_break || tok->s[from] == B_EMDASH || (from + 1 < to && is_dash(tok->s[from + 1]));
            from++;
        }
        while (to > from && is_dash(tok->s[to - 1])) {
            trail_break = trail_break || tok->s[to - 1] == B_EMDASH || (to - 1 > from && is_dash(tok->s[to - 2]));
            to--;
        }
        if (from == to)
            rc = one_break_text(&c, CLARUS_BK_COMMA, NULL, dash_text(tok->s, r.lead, r.cend, tt2));
        else if ((rc = lead_break ? one_break_text(&c, CLARUS_BK_COMMA, NULL, dash_text(tok->s, r.lead, from, tt2)) : 0) >= 0)
            rc = read_cut(&c, tok->s, from, to, from == r.lead && to == r.cend);
        if (rc < 0)
            return rc;
        if (trail_break && from != to &&
            (rc = one_break_text(&c, CLARUS_BK_COMMA, NULL, dash_text(tok->s, to, r.cend, tt2))) < 0)
            return rc;
    }

marks:
    return tail_marks(fe, &c, tok, replaced, more, &nt);
}
