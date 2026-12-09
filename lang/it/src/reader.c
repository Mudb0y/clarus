/*
 * lang/it/src/reader.c -- Italian sentence segmentation, token expansion, and apostrophe elision.
 *
 * Spoken character/mark names come from table/sym (CLDR).
 *   it_expand handles leading brackets/quotes, offers tokens to it_try_number and it_try_abbrev,
 *   splits remaining tokens on internal punctuation (spoken marks vs. comma/semicolon/dash breaks),
 *   and merges elided articles/prepositions across apostrophe+space before vowels (`l' amico`).
 *   it_sentence_end ends sentences on `.` or `:` unconditionally (except silent periods on single
 *   capital letters or dotted initialisms) and on `!`/`?` before uppercase letters, digits, or currency.
 */
#include <string.h>

#include "it.h"
#include "lang/langdata.h"
#include "pack/schema.h"
#include "text/dict.h"

enum {
    B_EURO = 0x80, B_ELLIPSIS = 0x85, B_LSQUO = 0x91, B_RSQUO = 0x92, B_LDQUO = 0x93, B_RDQUO = 0x94,
    B_ENDASH = 0x96, B_EMDASH = 0x97, B_LAQUO = 0xAB, B_RAQUO = 0xBB,
    GROUP_MAX = 16,
    SKIP_ALL = (1u << CLARUS_DICT_MAIN) | (1u << CLARUS_DICT_ROOT) | (1u << CLARUS_DICT_ABBV)
};

static bool is_letter(const clarus_langdata *d, uint8_t b)
{
    if (d != NULL && d->charset != NULL)
        return d->charset[b].klass == CLARUS_CH_LETTER;
    return clarus_is_alpha(b);
}

static bool is_digit(const clarus_langdata *d, uint8_t b)
{
    if (d != NULL && d->charset != NULL)
        return d->charset[b].klass == CLARUS_CH_DIGIT;
    return clarus_is_digit(b);
}

static bool is_alnum(const clarus_langdata *d, uint8_t b) { return is_letter(d, b) || is_digit(d, b); }

static bool is_upper(const clarus_langdata *d, uint8_t b)
{
    if (d != NULL && d->charset != NULL)
        return (d->charset[b].flags & CLARUS_CHF_UPPER) != 0;
    return clarus_is_upper(b);
}

static uint8_t lower_of(const clarus_langdata *d, uint8_t b)
{
    if (d != NULL && d->charset != NULL)
        return d->charset[b].lower;
    return clarus_is_upper(b) ? (uint8_t)(b + 32) : b;
}

static bool is_mark(uint8_t b)
{
    return b == '.' || b == ',' || b == ';' || b == ':' || b == '!' || b == '?' || b == B_ELLIPSIS;
}

static bool is_squote(uint8_t b) { return b == '\'' || b == B_LSQUO || b == B_RSQUO; }

static bool is_dquote(uint8_t b)
{
    return b == '"' || b == B_LDQUO || b == B_RDQUO || b == B_LAQUO || b == B_RAQUO;
}

/* Parentheses only: text/input.c normalizes aside brackets to round parentheses. */
static bool is_opener(uint8_t b) { return b == '('; }
static bool is_closer(uint8_t b) { return b == ')'; }
static bool is_dash(uint8_t b) { return b == '-' || b == B_ENDASH || b == B_EMDASH; }

static bool is_currency(uint8_t b)
{
    return b == '$' || b == 0xA2 || b == 0xA3 || b == 0xA4 || b == 0xA5 || b == B_EURO;
}

/* A vowel letter, or h (silent, so that an elision stands before it): what an elided word precedes. */
static bool is_vowel_letter(uint8_t b)
{
    switch (b) {
    case 'a': case 'e': case 'i': case 'o': case 'u': case 'h':
    case 0xE0: case 0xE8: case 0xE9: case 0xEC: case 0xF2: case 0xF9:
    case 'A': case 'E': case 'I': case 'O': case 'U': case 'H':
    case 0xC0: case 0xC8: case 0xC9: case 0xCC: case 0xD2: case 0xD9:
        return true;
    default:
        return false;
    }
}

/* ---- the tables ------------------------------------------------------------------------------- */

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

int it_reader_ready(const clarus_langdata *d)
{
    size_t size;

    if (table_of(d, "table/sym", &size) == NULL)
        return CLARUS_E_DATA;
    return it_num_ready(d) != 0 ? CLARUS_E_DATA : it_letters_ready(d);
}

/* The words a character is read as, from the table of names; NULL if it has none. */
static const uint8_t *char_words(const clarus_langdata *d, uint8_t ch, size_t *len)
{
    size_t size;
    const clarus_pk_table *t = table_of(d, "table/sym", &size);
    int row;

    if (t == NULL || (row = clarus_pk_table_find(t, size, &ch, 1)) < 0)
        return NULL;
    return clarus_pk_table_cell(t, size, (uint32_t)row, 1, len);
}

int it_sym_name(const clarus_langdata *d, uint8_t ch, clarus_buf *out)
{
    size_t n = 0;
    const uint8_t *name = char_words(d, ch, &n);

    if (name == NULL || n == 0)
        return 0;
    return clarus_buf_append(out, name, n) != 0 ? CLARUS_E_NOMEM : 1;
}

/* ---- numbers (num.c) and abbreviations (abbrev.c) ----------------------------------------------- */

/* ---- a token taken apart ------------------------------------------------------------------------ */

/* [0, lead) openers; [lead, cend) the core; [cend, aend) the marks attached to the core; the rest
   of the tail follows to len. */
typedef struct rd_tok {
    const uint8_t *s;
    uint32_t       len, lead, cend, aend;
} rd_tok;

static void rd_parse(const clarus_langdata *d, const uint8_t *s, uint32_t len, rd_tok *r)
{
    uint32_t i = 0, j;
    bool quoted = false;

    memset(r, 0, sizeof *r);
    r->s = s;
    r->len = len;
    while (i < len && (is_opener(s[i]) || is_dquote(s[i])))
        i++;
    j = len;
    while (j > i && (is_mark(s[j - 1]) || is_closer(s[j - 1]) || is_dquote(s[j - 1]) || is_squote(s[j - 1])))
        j--;
    if (i < len && j > i && is_squote(s[i]) && j < len) {
        for (uint32_t k = j; k < len; k++)
            quoted = quoted || is_squote(s[k]);
    }
    if (quoted && j > i + 1)
        i++;
    else
        quoted = false;
    if (!quoted) {                              /* po' and l' : the apostrophe is the word's */
        while (j < len && is_squote(s[j]) && j > i && is_alnum(d, s[j - 1]))
            j++;
    }
    r->lead = i;
    r->cend = j > i ? j : i;
    r->aend = r->cend;
    while (r->aend < len && is_mark(s[r->aend]))
        r->aend++;
}

/* The group of marks in the tail, as the report prints it, and what kind of group it is. */
typedef enum { G_NONE = 0, G_COMMA, G_SEMI, G_ELLIPSIS, G_STOP, G_QX } group_kind;

typedef struct rd_group {
    group_kind kind;
    char       text[GROUP_MAX + 4];
    uint32_t   n;
    uint32_t   nbracket;                        /* closing brackets in the stretch looked at */
} rd_group;

static void group_of(const uint8_t *s, uint32_t from, uint32_t to, rd_group *g)
{
    uint32_t nq = 0, nx = 0, nc = 0, ns = 0, nm = 0, nd = 0, ne = 0;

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

/* Formats the punctuation tail text stored on a break: all marks for mark-only tokens, the final
   mark on commas with following tokens, or the final byte (`...` for Windows-1252 ellipsis). */
static const char *tail_text(const clarus_tok *tok, uint32_t lead, uint32_t cend, group_kind kind, bool more,
                             char out[24])
{
    uint32_t n = tok->len, from = n;

    if (n == 0)
        return NULL;
    if (cend == lead) {                         /* no core: the marks as written */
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

/* ---- is the stop silent ------------------------------------------------------------------------- */

/* Single uppercase letter or dotted initialism: its period is silent and does not end the sentence. */
static bool silent_stop(const clarus_langdata *d, const rd_tok *r)
{
    const uint8_t *c = r->s + r->lead;
    uint32_t n = r->cend - r->lead;

    if (n == 1 && is_letter(d, c[0]) && is_upper(d, c[0]))
        return true;
    if (n >= 3 && (n & 1u) == 1u) {
        for (uint32_t k = 0; k < n; k++)
            if ((k & 1u) != 0 ? c[k] != '.' : !is_letter(d, c[k]))
                return false;
        return true;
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

/* Returns true if the next token starts (after quotes/openers) with a capital letter, digit, or currency sign. */
static bool begins_sentence(const clarus_langdata *d, const clarus_tok *next)
{
    uint32_t k = skip_openers(next);

    if (k >= next->len)
        return false;
    return is_digit(d, next->s[k]) || is_upper(d, next->s[k]) || is_currency(next->s[k]);
}

/* ---- the decision, and the break of a sentence mark ----------------------------------------------- */

/* Is the token nothing but dashes, quotation marks and opening brackets? It is looked through. */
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

/* A single mark tight against a pronunciation annotation is read aloud and the sentence goes on. */
static uint32_t tight_pron_marks(const clarus_tok *tok, const rd_tok *r)
{
    uint32_t n;

    if ((tok->flags & CLARUS_TK_TIGHT_PRON) == 0 || r->cend <= r->lead || tok->len <= r->cend)
        return 0;
    n = tok->len - r->cend;
    if (n == 1)
        return strchr(".!?:", tok->s[r->cend]) != NULL ? 1 : 0;
    return n == 2 && tok->s[r->cend] == '?' && tok->s[r->cend + 1] == '!' ? 2 : 0;
}

/* emit: the break the mark makes is made here (it_expand asks for it; it_sentence_end only decides). */
static int decide(clarus_front *fe, const clarus_tok *tok, const clarus_tok *next, bool emit)
{
    const clarus_langdata *d = clarus_front_data(fe);
    clarus_tok store;
    char tt[24];
    rd_tok r;
    rd_group g;
    int rc, e;

    rd_parse(d, tok->s, tok->len, &r);
    if (tight_pron_marks(tok, &r) != 0)
        return CLARUS_SE_NO;
    group_of(tok->s, r.cend, tok->len, &g);
    if (g.kind == G_STOP || g.kind == G_QX)
        next = deciding_token(fe, next, &store);
    if (g.kind == G_SEMI && g.n == 1)
        return CLARUS_SE_YES;                      /* a semicolon closes the stretch, with a comma's melody */
    if (g.kind != G_STOP && g.kind != G_QX)
        return CLARUS_SE_NO;
    if (g.kind == G_STOP && g.n == 1 && g.text[0] == '.' && silent_stop(d, &r)) {
        if (next != NULL)
            return CLARUS_SE_NO;                   /* the stop of an initial is silent and ends nothing */
        rc = CLARUS_SE_WAIT;                       /* the end of the text ends the sentence */
        if (emit && (e = brk(fe, CLARUS_BK_SENTENCE, g.text, tail_text(tok, r.lead, r.cend, g.kind, false, tt))) < 0)
            return e;
        return rc;
    }
    if (g.kind == G_QX)                         /* a pronunciation that follows is a word that does not begin with a small letter */
        rc = next == NULL ? ((tok->flags & CLARUS_TK_BEFORE_PRON) ? CLARUS_SE_YES : CLARUS_SE_WAIT)
                          : begins_sentence(d, next) ? CLARUS_SE_YES : CLARUS_SE_NO;
    else
        rc = CLARUS_SE_YES;
    if (emit && (e = brk(fe, rc == CLARUS_SE_NO ? CLARUS_BK_COMMA : CLARUS_BK_SENTENCE, g.text,
                         tail_text(tok, r.lead, r.cend, g.kind, next != NULL, tt))) < 0)
        return e;
    return rc;
}

int it_sentence_end(clarus_front *fe, const clarus_tok *tok, const clarus_tok *next)
{
    return decide(fe, tok, next, false);
}

/* ---- reading a core ------------------------------------------------------------------------------ */

/* A character said aloud as the words of its name. */
static int named(clarus_front *fe, uint8_t ch)
{
    size_t n;
    const uint8_t *name = char_words(clarus_front_data(fe), ch, &n);
    int rc;

    if (name == NULL || n == 0)
        return 0;
    rc = clarus_front_emit_text(fe, name, n, SKIP_ALL);
    return rc < 0 ? rc : 0;
}

typedef struct rd_ctx {
    clarus_front          *fe;
    const clarus_langdata *d;
    const clarus_tok      *tok;
    bool                adjacent;               /* the last thing before this point is a break, or nothing */
} rd_ctx;

/* One part of a core: looked up, offered to the other readers if it is a part and not the whole
   core, and read as a plain word in small letters. */
static int read_part(rd_ctx *c, const uint8_t *p, uint32_t n, bool whole)
{
    uint8_t *low;
    clarus_tok t;
    int rc;
    bool all_apos = true;

    for (uint32_t k = 0; k < n; k++)
        all_apos = all_apos && is_squote(p[k]);
    if (n == 0 || all_apos)
        return 0;
    if (p != c->tok->s || n != c->tok->body) {      /* the front end looked the whole token up */
        if ((rc = clarus_front_main(c->fe, p, n)) != 0) {
            c->adjacent = false;
            return rc < 0 ? rc : 0;
        }
    }
    if (!whole) {
        memset(&t, 0, sizeof t);
        t.s = p;
        t.len = t.body = n;
        t.flags = c->tok->flags;
        if ((rc = it_try_number(c->fe, &t, false)) == 0)
            rc = it_try_abbrev(c->fe, &t);
        if (rc > 0) {
            c->adjacent = false;
            return 0;
        }
        if (rc < 0 && rc != CLARUS_E_NOSYS)
            return rc;
    }
    if (n > 1 && memchr(p, '\'', n) != NULL) {  /* an apostrophe in a part with digits in it: the parts on both sides */
        uint32_t nd0 = 0;

        for (uint32_t k = 0; k < n; k++)
            nd0 += is_digit(c->d, p[k]);
        if (nd0 != 0) {
            for (uint32_t k = 0; k < n;) {
                uint32_t e = k;

                while (e < n && !is_squote(p[e]))
                    e++;
                if (e > k && (rc = read_part(c, p + k, e - k, false)) < 0)
                    return rc;
                k = e + 1;
            }
            return 0;
        }
    }
    {                                           /* letters and digits in one part: each kind by its own rule */
        uint32_t k = 0, nd = 0, nl = 0;

        for (; k < n; k++) {
            nd += is_digit(c->d, p[k]);
            nl += is_letter(c->d, p[k]);
        }
        if (nd != 0 && memchr(p, '\'', n) == NULL && nl != 0) {
            for (k = 0; k < n;) {
                uint32_t e = k + 1;
                bool dg = is_digit(c->d, p[k]);

                while (e < n && is_digit(c->d, p[e]) == dg && (dg || is_letter(c->d, p[e]) || is_squote(p[e])))
                    e++;
                if ((rc = read_part(c, p + k, e - k, false)) < 0)
                    return rc;
                k = e;
            }
            return 0;
        }
    }
    {                                           /* a token of letters said letter by letter (spell.c) */
        uint8_t plain[96];
        uint32_t np = 0;
        bool upper = true;

        for (uint32_t k = 0; k < n && np < sizeof plain; k++) {
            if (is_squote(p[k]))
                continue;
            plain[np++] = it_base_letter(p[k]);
            upper = upper && is_upper(c->d, p[k]);
        }
        if (np > 0 && np < sizeof plain && memchr(plain, 0, np) == NULL && it_spelled_token(c->d, plain, np, upper)) {
            c->adjacent = false;
            return it_spell(c->fe, p, n);
        }
    }
    low = clarus_arena_alloc(clarus_front_arena(c->fe), n, 1);
    if (low == NULL)
        return CLARUS_E_NOMEM;
    for (uint32_t k = 0; k < n; k++)
        low[k] = is_squote(p[k]) ? (uint8_t)'\'' : lower_of(c->d, p[k]);
    rc = clarus_front_emit_word(c->fe, low, n, 0);
    if (rc < 0)
        return rc;
    c->adjacent = false;
    return 0;
}

/* Emits a break unless already adjacent to a break or utterance start (`mark` is printed in reports,
   or NULL for parentheses/dashes). */
static int one_break_text(rd_ctx *c, int kind, const char *mark, const char *text)
{
    if (c->adjacent)
        return 0;
    c->adjacent = true;
    return clarus_front_emit_break_text(c->fe, kind, CLARUS_MS_MODEL, mark, text);
}

static int silent_break_text(rd_ctx *c, const char *text)
{
    (void)text;
    return one_break_text(c, CLARUS_BK_COMMA, NULL, NULL);
}

/* The text a run of dashes leaves in the plan: a run that stands on its own or opens a token is shown as
   written, and a dash joined to what comes before it leaves a single hyphen. */
static const char *dash_text(const uint8_t *s, uint32_t a, uint32_t b, bool opens, char out[12])
{
    uint32_t n = b - a;

    if (!opens || n == 0 || n > 8)
        return "-";
    for (uint32_t k = 0; k < n; k++)
        if (s[a + k] != '-')
            return "-";
    memcpy(out, s + a, n);
    out[n] = 0;
    return out;
}

/* A character that is not a letter, a digit or a mark of the reader: said by its name if it has one. */
static int other_name(clarus_front *fe, uint8_t ch)
{
    clarus_buf name = CLARUS_BUF_INIT;
    int rc = it_char_name(fe, ch, 0, &name);

    if (rc == 0 && name.len != 0)
        rc = clarus_front_emit_text(fe, name.p, name.len, SKIP_ALL);
    clarus_buf_free(&name);
    return rc < 0 && rc != CLARUS_E_NOSYS ? rc : 0;
}

/* Splits token core s[a..b) on internal delimiters; `whole` is true when unsplit. */
static int read_cut(rd_ctx *c, const uint8_t *s, uint32_t a, uint32_t b, bool whole)
{
    const clarus_langdata *d = c->d;
    uint32_t run = a, p = a;
    bool cut = false;
    char dt[12];
    int rc;

    while (p < b) {
        uint8_t ch = s[p];
        uint32_t q = p + 1;

        if (is_alnum(d, ch) || is_squote(ch)) {
            p++;
            continue;
        }
        if (p > run && (rc = read_part(c, s + run, p - run, false)) < 0)
            return rc;
        cut = true;
        if (is_dash(ch)) {                      /* a hyphen joins; two, or an em dash, break */
            bool em = false;

            for (q = p; q < b && is_dash(s[q]); q++)
                em = em || s[q] == B_EMDASH;
            rc = q - p >= 2 || em ? silent_break_text(c, dash_text(s, p, q, false, dt)) : 0;
        } else if (ch == '/' || ch == '\\' || ch == '_') {
            rc = named(c->fe, ch);
            c->adjacent = false;
        } else if (is_mark(ch)) {
            rd_group g;

            for (q = p; q < b && is_mark(s[q]); q++)
                ;
            if (q == p + 1 && p > a && q < b && is_alnum(d, s[p - 1]) && is_alnum(d, s[q]) &&
                (ch == '.' || ch == '!' || ch == '?' || ch == ':')) {
                rc = named(c->fe, ch);          /* no.mamma : a mark between letters is read aloud */
                c->adjacent = false;
            } else {
                group_of(s, p, q, &g);
                rc = one_break_text(c, g.kind == G_SEMI ? CLARUS_BK_SEMICOLON : CLARUS_BK_COMMA, g.text, NULL);
            }
        } else if (is_opener(ch)) {
            rc = silent_break_text(c, "(");
        } else if (is_closer(ch)) {
            if (q < b && is_alnum(d, s[q])) {   /* tight against a following letter: named */
                rc = named(c->fe, ch);
                c->adjacent = false;
            } else if (q < b && is_mark(s[q])) {
                rc = 0;                         /* the mark's break is the one */
            } else {
                rc = silent_break_text(c, ")");
            }
        } else if (is_dquote(ch)) {
            rc = 0;
        } else {
            rc = other_name(c->fe, ch);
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

/* ---- it_expand -------------------------------------------------------------------------------------- */

/* Does the token before this one end in a mark, a bracket, or a mark and the quotation marks and
   closing brackets behind it? Then a bracket or a dash that begins this token adds no pause of its own. */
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

int it_expand(clarus_front *fe, const clarus_tok *tok)
{
    const clarus_langdata *d = clarus_front_data(fe);
    rd_ctx c;
    rd_tok r;
    rd_group g;
    bool replaced = (tok->flags & CLARUS_TK_REPLACED) != 0;
    char tt[24], tt2[12];
    clarus_tok nt, merged;
    bool more;
    uint32_t nm;
    int rc;

    if (tok->len == 0)
        return 0;
    if (tok->len == 1 && is_squote(tok->s[0]))
        return named(fe, '\'');                 /* a lone apostrophe says apostrophe */
    more = !replaced && clarus_front_peek(fe, 1, &nt) == 1;
    rd_parse(d, tok->s, tok->len, &r);
    /* merge elided article/preposition across apostrophe + space before a vowel (`l' amico`) */
    if (more && r.aend == r.cend && r.cend == tok->len && r.cend > r.lead + 1 && is_squote(tok->s[tok->len - 1]) &&
        is_letter(d, tok->s[tok->len - 2]) && nt.len != 0 && is_vowel_letter(nt.s[0]) &&
        (tok->flags & CLARUS_TK_TIGHT_PRON) == 0) {
        uint8_t *buf = clarus_arena_alloc(clarus_front_arena(fe), (size_t)tok->len + nt.len, 1);

        if (buf != NULL && clarus_front_consume(fe, 1) == 0) {
            memcpy(buf, tok->s, tok->len);
            memcpy(buf + tok->len, nt.s, nt.len);
            memset(&merged, 0, sizeof merged);
            merged.s = buf;
            merged.len = tok->len + nt.len;
            merged.body = tok->body + nt.body;
            merged.src_off = tok->src_off;
            merged.flags = tok->flags | (nt.flags & CLARUS_TK_CHUNK_LAST);
            tok = &merged;
            more = clarus_front_peek(fe, 1, &nt) == 1;
            rd_parse(d, tok->s, tok->len, &r);
        }
    }
    memset(&c, 0, sizeof c);
    c.fe = fe;
    c.d = d;
    c.tok = tok;
    c.adjacent = !replaced && ((tok->flags & CLARUS_TK_FIRST) != 0 || after_mark(fe));

    for (uint32_t k = 0; k < r.lead; k++)       /* a bracket breaks, a quotation mark does nothing */
        if (is_opener(tok->s[k]) && (rc = silent_break_text(&c, "(")) < 0)
            return rc;

    if (r.cend > r.lead) {
        clarus_tok core;
        uint32_t from = r.lead, to = r.cend;
        bool lead_break = false, trail_break = false;

        memset(&core, 0, sizeof core);
        core.s = tok->s + r.lead;
        core.len = r.aend - r.lead;
        core.body = r.cend - r.lead;
        core.flags = tok->flags;
        rc = it_try_number(fe, &core, !replaced && core.len == core.body);
        if (rc == 0)
            rc = it_try_abbrev(fe, &core);
        if (rc > 0) {
            c.adjacent = false;
        } else if (rc < 0 && rc != CLARUS_E_NOSYS) {
            return rc;
        } else {
            /* a hyphen at the start or the end of a word is silent; two, or an em dash, break */
            while (from < to && is_dash(tok->s[from])) {
                lead_break = lead_break || tok->s[from] == B_EMDASH || (from + 1 < to && is_dash(tok->s[from + 1]));
                from++;
            }
            while (to > from && is_dash(tok->s[to - 1])) {
                trail_break = trail_break || tok->s[to - 1] == B_EMDASH || (to - 1 > from && is_dash(tok->s[to - 2]));
                to--;
            }
            if (from == to)                     /* nothing but dashes: spaced, they break */
                rc = silent_break_text(&c, dash_text(tok->s, r.lead, r.cend, true, tt2));
            else if ((rc = lead_break ? silent_break_text(&c, dash_text(tok->s, r.lead, from, true, tt2)) : 0) >= 0)
                rc = read_cut(&c, tok->s, from, to, from == r.lead && to == r.cend);
            if (rc < 0)
                return rc;
            if (trail_break && from != to && (rc = silent_break_text(&c, dash_text(tok->s, to, r.cend, false, tt2))) < 0)
                return rc;
        }
    }

    group_of(tok->s, r.cend, tok->len, &g);     /* what stands behind the core */
    switch (g.kind) {
    case G_NONE:
        return g.nbracket != 0 ? silent_break_text(&c, ")") : 0;
    case G_STOP:
    case G_QX:
        if ((nm = tight_pron_marks(tok, &r)) != 0) {
            rc = 0;
            for (uint32_t m = 0; m < nm && rc >= 0; m++)
                rc = named(fe, tok->s[r.cend + m]);
            return rc < 0 ? rc : 0;
        }
        if (replaced)                           /* nobody asks it_sentence_end about it */
            return brk(fe, CLARUS_BK_SENTENCE, g.text, tail_text(tok, r.lead, r.cend, g.kind, more, tt));
        {
            int e = decide(fe, tok, more ? &nt : NULL, true);

            return e < 0 ? e : 0;
        }
    case G_SEMI:
        return one_break_text(&c, CLARUS_BK_SEMICOLON, g.text, tail_text(tok, r.lead, r.cend, g.kind, more, tt));
    default:
        return one_break_text(&c, CLARUS_BK_COMMA, g.text, tail_text(tok, r.lead, r.cend, g.kind, more, tt));
    }
}

/* ---- the name of a character -------------------------------------------------------------------- */

int it_char_name(clarus_front *fe, uint8_t ch, int mode, clarus_buf *out)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const uint8_t *nm;
    size_t n = 0;
    uint8_t klass;

    if (d == NULL || d->charset == NULL)
        return 0;
    klass = d->charset[ch].klass;
    if (klass == CLARUS_CH_SPACE)
        return 0;
    if (klass == CLARUS_CH_LETTER) {               /* the spelling modes: a letter by its name, a digit by its number */
        int rc = mode == 0 ? 0 : it_letter_name(d, ch, out);

        return rc < 0 ? rc : 0;
    }
    if (klass == CLARUS_CH_DIGIT)
        return mode == 0 ? 0 : it_number_text(d, (uint64_t)(ch - '0'), out);
    if (mode == 1 || (klass == CLARUS_CH_MARK && mode == 0))
        return 0;                               /* a mark is a pause, in the spelling mode nothing is said */
    nm = char_words(d, ch, &n);
    if (nm == NULL || n == 0)
        return 0;
    return clarus_buf_append(out, nm, n) == 0 ? 0 : CLARUS_E_NOMEM;
}
