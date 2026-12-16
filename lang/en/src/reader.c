/*
 * lang/en/src/reader.c -- English tokenization and sentence boundary detection.
 *
 * Contract: en.h. Reads text-punct-names.tsv, table/func (text-func.tsv), and table/abbr
 * (text-abbr-gpo.tsv).
 *
 * Token expansion (`en_expand`):
 *   Processes leading openers (brackets insert comma breaks; quotes are silent), delegates the
 *   token core to `en_try_number` and `en_try_abbrev`, and splits unhandled cores on internal
 *   punctuation (comma/semicolon breaks, joining hyphens, double-hyphen/em-dash breaks, spoken
 *   internal symbols), checking main dictionaries via `clarus_front_main`. Trailing punctuation breaks
 *   are handled here so courtesy-title and initialism stops follow the same logic.
 *
 * Sentence boundary detection (`en_sentence_end`):
 *   `!` and `?` depend on the following token (lowercase/non-starter keeps the sentence going);
 *   courtesy titles (table/abbr class `courtesy`, GPO Style Manual 9.29) keep their stop silent;
 *   single letters and dotted initialisms keep their stop silent unless followed by a capitalized
 *   closed-class sentence opener (non-light/non-saying table/func entry). Look-ahead skips
 *   intervening dash tokens (`?" - "Yes`).
 *
 * Edge cases:
 *   - Combined dots + comma/semicolon (`etc.,`) emits a comma or semicolon break.
 *   - Single-letter/initialism check requires Titlecase (`J. THEN` stays silent); courtesy titles
 *     match exact table keys (`MR.` differs from `mr.`).
 *   - `!` or `?` only ends a sentence before an uppercase letter, digit, or currency sign (after
 *     skipping quotes/opening brackets).
 *   - Leading brackets or dashes at `CLARUS_TK_FIRST` emit no opening break.
 */
#include <string.h>

#include "en.h"
#include "lang/langdata.h"
#include "pack/schema.h"
#include "text/dict.h"

/* ---- bytes ---------------------------------------------------------------------------------- */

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

/* Round parentheses only (matched bracketed asides are normalized upstream in text/input.c; any
   remaining unmatched `[` / `{` / `<` passes as a literal symbol to abbrev.c). */
static bool is_opener(uint8_t b) { return b == '('; }
static bool is_closer(uint8_t b) { return b == ')'; }
static bool is_dash(uint8_t b) { return b == '-' || b == B_ENDASH || b == B_EMDASH; }

static bool is_currency(uint8_t b)
{
    return b == '$' || b == 0xA2 || b == 0xA3 || b == 0xA4 || b == 0xA5 || b == B_EURO;
}

/* ---- the tables ----------------------------------------------------------------------------- */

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

int en_reader_ready(const clarus_langdata *d)
{
    size_t size;

    if (table_of(d, "table/punct-names", &size) == NULL)
        return CLARUS_E_DATA;
    return 0;
}

/* The class column of a row of a table, compared with a name. */
static bool cell_is(const clarus_pk_table *t, size_t size, int row, uint32_t col, const char *name)
{
    size_t n = 0;
    const uint8_t *c = row < 0 ? NULL : clarus_pk_table_cell(t, size, (uint32_t)row, col, &n);

    return c != NULL && n == strlen(name) && memcmp(c, name, n) == 0;
}

/* Is w[0..n) (small letters) a word that opens a sentence: a word of a closed class of the
   function-word table, the lexical verbs (classes light and saying) apart? */
static bool opener_word(const clarus_langdata *d, const uint8_t *w, size_t n)
{
    size_t size;
    const clarus_pk_table *t = table_of(d, "table/func", &size);
    int row;

    if (t == NULL || n == 0 || (row = clarus_pk_table_find(t, size, w, n)) < 0)
        return false;
    return !cell_is(t, size, row, 1, "light") && !cell_is(t, size, row, 1, "saying");
}

/* Is c[0..n) a courtesy title of the table of abbreviations, exactly as written? */
static bool courtesy_title(const clarus_langdata *d, const uint8_t *c, size_t n)
{
    size_t size;
    const clarus_pk_table *t = table_of(d, "table/abbr", &size);

    return t != NULL && n != 0 && cell_is(t, size, clarus_pk_table_find(t, size, c, n), 1, "courtesy");
}

/* The words a mark inside a token is read as, from the table; NULL if it has none. */
static const uint8_t *mark_name(const clarus_langdata *d, uint8_t mark, size_t *len)
{
    size_t size;
    const clarus_pk_table *t = table_of(d, "table/punct-names", &size);
    int row;

    if (t == NULL || (row = clarus_pk_table_find(t, size, &mark, 1)) < 0)
        return NULL;
    return clarus_pk_table_cell(t, size, (uint32_t)row, 1, len);
}

/* ---- a token taken apart ---------------------------------------------------------------------- */

/* [0, lead) openers; [lead, cend) the core; [cend, aend) the marks attached to the core; the rest
   of the tail follows to len. */
typedef struct rd_tok {
    const uint8_t *s;
    uint32_t       len, lead, cend, aend;
    bool           literal;
} rd_tok;

static void rd_parse(const clarus_langdata *d, const uint8_t *s, uint32_t len, rd_tok *r)
{
    uint32_t i = 0, j;
    bool quoted = false;

    memset(r, 0, sizeof *r);
    r->s = s;
    r->len = len;
    /* A quoted command argument such as "-" or the traditional man-page
       spelling `.' names the mark. Keep it out of the sentence-ending tail,
       but leave any punctuation after the closing quote there. */
    while (i < len && is_opener(s[i]))
        i++;
    if (len - i >= 3 && (is_dquote(s[i]) || is_squote(s[i]) || s[i] == '`') &&
        (s[i + 1] == '-' || s[i + 1] == '.')) {
        uint32_t end = i + 2;

        if (s[i + 1] == '-' && s[end] == '-')
            end++;
        if (end < len && (is_dquote(s[i]) ? is_dquote(s[end]) : is_squote(s[end]))) {
            uint32_t k = end + 1;

            while (k < len && (is_mark(s[k]) || is_closer(s[k])))
                k++;
            if (k == len) {
                r->lead = i + 1;
                r->cend = r->aend = end;
                r->literal = true;
                return;
            }
        }
    }
    while (i < len && (is_opener(s[i]) || is_dquote(s[i])))
        i++;
    j = len;
    while (j > i && (is_mark(s[j - 1]) || is_closer(s[j - 1]) || is_dquote(s[j - 1]) || is_squote(s[j - 1])))
        j--;
    if (i < len && j > i && is_squote(s[i]) && j < len) {
        for (uint32_t k = j; k < len; k++)
            quoted = quoted || is_squote(s[k]);
    }
    if (i + 1 < len && is_squote(s[i]) && (is_upper(d, s[i + 1]) || s[i + 1] == '-'))
        quoted = true;                          /* 'Hello is an opening quotation mark; 'tis is a word */
    if (quoted && j > i + 1)
        i++;
    else
        quoted = false;
    if (!quoted && i < j && s[i] != '-') {      /* cats' and goin', but not a flag ending a quotation */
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

/* Select emitted break surface text from a token tail: pure mark+quote tails keep the whole span
   (`...`, `..."`), continuing comma tails take the last mark (`,"`, `,)` -> `,`), other tails take
   their trailing byte (`!"` -> `"`, `?!` -> `!`, `.)` -> `)`, `..` -> `.`), and 0x85 expands to `...`. */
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

/* ---- abbreviation stop classification --------------------------------------------------------- */

/* en_abbr_stop_class and EN_STOP_* live in en.h (implemented in abbrev.c). */

/* ---- is the stop silent ----------------------------------------------------------------------- */

/* A courtesy title: 1, the stop is silent whatever follows. A single letter, or a dotted initialism
   (letter, stop, letter, ... with every piece one letter): 2, silent unless an opener follows.
   Anything else: 0. */
static int silent_stop(const clarus_langdata *d, const rd_tok *r)
{
    const uint8_t *c = r->s + r->lead;
    uint32_t n = r->cend - r->lead;

    if (courtesy_title(d, c, n))
        return 1;
    if (n == 1 && is_letter(d, c[0]))
        return 2;
    if (n >= 3) {
        bool single = (n & 1u) == 1u;
        bool degree = true, has_single = false, has_two = false;
        uint32_t k = 0, pieces = 0;

        if (single) {
            for (uint32_t j = 0; j < n; j++)
                if ((j & 1u) != 0 ? c[j] != '.' : !is_letter(d, c[j]))
                    single = false;
        }
        if (single)
            return 2;
        while (k < n && degree) {
            uint32_t rl = 0;

            while (k + rl < n && is_letter(d, c[k + rl]))
                rl++;
            if (rl == 1) {
                if (!is_upper(d, c[k])) {
                    degree = false;
                    break;
                }
                has_single = true;
            } else if (rl == 2) {
                bool title = is_upper(d, c[k]) && !is_upper(d, c[k + 1]);
                bool lead_ll = pieces == 0 && c[k] == 'L' && c[k + 1] == 'L';

                if (!title && !lead_ll) {
                    degree = false;
                    break;
                }
                has_two = true;
            } else {
                degree = false;
                break;
            }
            pieces++;
            k += rl;
            if (k < n) {
                if (c[k] != '.' || k + 1 == n)
                    degree = false;
                k++;
            }
        }
        if (degree && pieces >= 2 && has_single && has_two)
            return 2;
    }
    return 0;
}

static uint32_t skip_openers(const clarus_tok *t)
{
    uint32_t k = 0;

    while (k < t->len && (is_opener(t->s[k]) || is_dquote(t->s[k]) || is_squote(t->s[k])))
        k++;
    return k;
}

/* True if `next` starts with an uppercase letter, digit, or currency sign after skipping openers. */
static bool begins_sentence(const clarus_langdata *d, const clarus_tok *next)
{
    uint32_t k = skip_openers(next);

    if (k >= next->len)
        return false;
    return is_digit(d, next->s[k]) || is_upper(d, next->s[k]) || is_currency(next->s[k]);
}

/* Does the next token begin, after quotation marks and opening brackets, with a capital letter? */
static bool begins_capital(const clarus_langdata *d, const clarus_tok *next)
{
    uint32_t k = skip_openers(next);

    return k < next->len && is_upper(d, next->s[k]);
}

/* The stop class of the core of tok (the token without its lead and its marks). */
static int abbr_stop_class(clarus_front *fe, const clarus_tok *tok, const rd_tok *r)
{
    clarus_tok core;

    memset(&core, 0, sizeof core);
    core.s = tok->s + r->lead;
    core.len = r->aend - r->lead;
    core.body = r->cend - r->lead;
    core.flags = tok->flags;
    return en_abbr_stop_class(fe, &core);
}

/* Does the next token begin with a capitalised sentence opener: a first capital, small letters
   after it, and the letters up to the first thing that is not a letter in the set? */
static bool begins_opener(const clarus_langdata *d, const clarus_tok *next)
{
    uint8_t w[24];
    uint32_t k = skip_openers(next), n = 0;

    if (k >= next->len || !is_upper(d, next->s[k]))
        return false;
    while (k < next->len && is_letter(d, next->s[k])) {
        if (n != 0 && is_upper(d, next->s[k]))
            return false;                       /* THEN is not Then */
        if (n >= sizeof w)
            return false;
        w[n++] = lower_of(d, next->s[k++]);
    }
    return opener_word(d, w, n);
}

/* ---- the decision, and the break of a sentence mark ----------------------------------------- */

/* True if token consists solely of dashes plus quotes/opening brackets (`?" - "Yes`). */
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

/* The token that decides whether a mark ends the sentence: the one after tok, or the one after a
   token of dashes that follows it, as clarus_front_peek has it. *store is the room for the copy.
   NULL if the text ends. */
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

/* Single `.!? :` or `?!` adjacent to a tight pronunciation annotation on a word token is read
   aloud without breaking the sentence (spaced punctuation remains a normal sentence end). Returns
   mark count (0 if none) starting at tok->s[r->cend]. */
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

/* emit: the break the mark makes is made here (en_expand asks for it; en_sentence_end only decides). */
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
    if (g.kind == G_STOP && g.n == 1 && g.text[0] == '.') {
        int silent = silent_stop(d, &r);
        int stop_class = EN_STOP_NONE;

        if (silent == 1)
            return CLARUS_SE_NO;
        if (silent == 0 && r.cend > r.lead && clarus_front_state(fe) != NULL && clarus_front_state(fe)->abbreviations != 0)
            stop_class = abbr_stop_class(fe, tok, &r);
        if (stop_class != EN_STOP_NONE) {
            /* expanded abbreviation dot: suppressed before lowercase/digits; ends sentence before
               capitals depending on stop class and opener check */
            if (next == NULL)
                rc = CLARUS_SE_WAIT;
            else if (!begins_capital(d, next))
                return CLARUS_SE_NO;
            else
                rc = begins_opener(d, next) || stop_class == EN_STOP_PLAIN ? CLARUS_SE_YES : CLARUS_SE_NO;
            if (rc != CLARUS_SE_NO && emit && (e = brk(fe, CLARUS_BK_SENTENCE, g.text, tail_text(tok, r.lead, r.cend, g.kind, next != NULL, tt))) < 0)
                return e;
            return rc;
        }
        if (silent == 2) {
            if (next == NULL)
                rc = CLARUS_SE_WAIT;
            else if (begins_opener(d, next))
                rc = CLARUS_SE_YES;
            else
                return CLARUS_SE_NO;
            if (emit && (e = brk(fe, CLARUS_BK_SENTENCE, g.text, tail_text(tok, r.lead, r.cend, g.kind, next != NULL, tt))) < 0)
                return e;
            return rc;
        }
    }
    if (g.kind == G_QX)         /* a pronunciation that follows is a word that does not begin with a small letter */
        rc = next == NULL ? ((tok->flags & CLARUS_TK_BEFORE_PRON) ? CLARUS_SE_YES : CLARUS_SE_WAIT)
                          : begins_sentence(d, next) ? CLARUS_SE_YES : CLARUS_SE_NO;
    else
        rc = CLARUS_SE_YES;
    if (emit && (e = brk(fe, rc == CLARUS_SE_NO ? CLARUS_BK_COMMA : CLARUS_BK_SENTENCE, g.text, tail_text(tok, r.lead, r.cend, g.kind, next != NULL, tt))) < 0)
        return e;
    return rc;
}

int en_sentence_end(clarus_front *fe, const clarus_tok *tok, const clarus_tok *next)
{
    return decide(fe, tok, next, false);
}

/* ---- reading a core --------------------------------------------------------------------------- */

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

/* The name of a character that is another package's to name (a symbol), if it has one. */
static int other_name(clarus_front *fe, uint8_t ch)
{
    clarus_buf name = CLARUS_BUF_INIT;
    int rc = en_char_name(fe, ch, 0, &name);

    if (rc == 0 && name.len != 0)
        rc = clarus_front_emit_text(fe, name.p, name.len, SKIP_ALL);
    clarus_buf_free(&name);
    return rc < 0 && rc != CLARUS_E_NOSYS ? rc : 0;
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
        if ((rc = en_try_number(c->fe, &t)) == 0 && (rc = en_try_abbrev(c->fe, &t)) == 0)
            rc = CLARUS_E_NOSYS;
        if (rc > 0) {
            c->adjacent = false;
            return 0;
        }
        if (rc < 0 && rc != CLARUS_E_NOSYS)
            return rc;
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

/* Emit a break unless immediately preceded by another break (`no, (mama)`, `((no))`, `no. -- mama`).
   `mark` is the trailing punctuation string, or NULL for brackets/dashes. */
static int one_break_text(rd_ctx *c, int kind, const char *mark, const char *text)
{
    if (c->adjacent)
        return 0;
    c->adjacent = true;
    return clarus_front_emit_break_text(c->fe, kind, CLARUS_MS_MODEL, mark, text);
}


#ifndef EN_SILENT_BREAK_TEXT
#define EN_SILENT_BREAK_TEXT 0
#endif

/* Emit a silent comma break (bracket or dash) carrying optional surface text when enabled. */
static int silent_break_text(rd_ctx *c, const char *text)
{
    return one_break_text(c, CLARUS_BK_COMMA, NULL, EN_SILENT_BREAK_TEXT ? text : NULL);
}

/* Normalize dash runs for emitted break text: standalone or token-leading runs keep their width
   (`-`, `--`, `---`), while trailing/internal runs collapse to `-` (`x--y`, `x-- y`). */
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

/* The name of a mark or a bracket in the mode that names every mark (a table of EN-ABBR's), said. */
static int named_in_full(clarus_front *fe, uint8_t ch)
{
    clarus_buf name = CLARUS_BUF_INIT;
    int rc = en_char_name(fe, ch, 2, &name);

    if (rc == 0 && name.len != 0)
        rc = clarus_front_emit_text(fe, name.p, name.len, SKIP_ALL);
    clarus_buf_free(&name);
    return rc < 0 && rc != CLARUS_E_NOSYS ? rc : 0;
}

/* Fallback readout of a malformed annotation token starting at `` `[ `` up to closing `]`,
   speaking embedded marks aloud without inserting breaks. Writes resume offset to `*end`. */
static int read_refused(rd_ctx *c, const uint8_t *s, uint32_t p, uint32_t b, uint32_t *end)
{
    uint32_t i = p + 2, run = i;
    int rc;

    if ((rc = other_name(c->fe, '`')) < 0 || (rc = named_in_full(c->fe, '[')) < 0)
        return rc;
    c->adjacent = false;
    for (;; i++) {
        bool stop = i >= b || s[i] == ']';

        if (stop || !(is_alnum(c->d, s[i]) || is_squote(s[i]))) {
            if (i > run && (rc = read_part(c, s + run, i - run, false)) < 0)
                return rc;
            if (stop)
                break;
            if (mark_name(c->d, s[i], &(size_t){ 0 }) != NULL)
                rc = named(c->fe, s[i]);
            else if (is_mark(s[i]))
                rc = named_in_full(c->fe, s[i]);
            else
                rc = other_name(c->fe, s[i]);
            if (rc < 0)
                return rc;
            c->adjacent = false;
            run = i + 1;
        }
    }
    *end = i < b ? i + 1 : b;
    c->adjacent = false;
    return 0;
}

/* Split token core s[a..b) on internal punctuation/dashes/brackets. `whole` indicates full core. */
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
        if (ch == '`' && p + 1 < b && s[p + 1] == '[') {
            rc = read_refused(c, s, p, b, &q);
        } else if (is_dash(ch)) {               /* a hyphen joins; two, or an en/em dash, break */
            bool dash_brk = false;

            for (q = p; q < b && is_dash(s[q]); q++)
                dash_brk = dash_brk || s[q] == B_EMDASH || s[q] == B_ENDASH;
            rc = q - p >= 2 || dash_brk ? silent_break_text(c, dash_text(s, p, q, false, dt)) : 0;
        } else if (ch == '/') {
            rc = named(c->fe, ch);
            c->adjacent = false;
        } else if (is_mark(ch)) {
            rd_group g;

            for (q = p; q < b && is_mark(s[q]); q++)
                ;
            if (q == p + 1 && p > a && q < b && is_alnum(d, s[p - 1]) &&
                (is_alnum(d, s[q]) || (q + 1 < b && s[q] == '`' && s[q + 1] == '[')) &&
                (ch == '.' || ch == '!' || ch == '?' || ch == ':')) {
                rc = named(c->fe, ch);          /* no.Mama : a mark between letters is read aloud */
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

/* ---- en_expand -------------------------------------------------------------------------------- */

/* Does the token before this one end in a mark, a bracket, or a mark and the quotation marks and
   closing brackets behind it? Then a bracket or a dash that begins this token adds no pause of its
   own: the pause of the mark is the one (`?" - "Yes`, `no. -- mama`). Tokens as the reader has them,
   which stop at a control item. */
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

/* A token with no letter or digit in it, a colon or a semicolon, and something that is not a mark. */
static bool looks_like_face(const clarus_langdata *d, const clarus_tok *tok)
{
    bool colon = false, other = false;

    for (uint32_t k = 0; k < tok->len; k++) {
        uint8_t b = tok->s[k];

        if (is_alnum(d, b))
            return false;
        colon = colon || b == ':' || b == ';';
        other = other || !is_mark(b);
    }
    return colon && other;
}

/* True if leading single `-` before s[from+1..to) marks a CLI flag or diff line rather than a
   plain hyphenated word like `-word` (punct.tsv). */
static bool meaningful_lead_dash(const clarus_langdata *d, const uint8_t *s, uint32_t from, uint32_t to)
{
    uint32_t rest = to - (from + 1);

    if (rest == 0)
        return false;
    if (rest == 1 && is_letter(d, s[from + 1]))
        return true;
    if (is_upper(d, s[from + 1]))
        return true;
    for (uint32_t k = from + 1; k < to; k++)
        if (!is_letter(d, s[k]) || is_upper(d, s[k]))
            return true;
    return false;
}

/* A terminal "(s)" on a word marks an optional plural, not an aside
   containing the letter S. Leave expressions such as x(s) alone. */
static bool optional_plural(const clarus_langdata *d, const rd_tok *r)
{
    if (r->cend - r->lead < 4 || r->cend >= r->len ||
        memcmp(r->s + r->cend - 2, "(s)", 3) != 0)
        return false;
    for (uint32_t i = r->lead; i < r->cend - 2; i++)
        if (!is_letter(d, r->s[i]))
            return false;
    return true;
}

/* In descriptions of names that "start with ." the dot is also a
   sentence boundary. Say its name after "with", leaving the stop in
   place. Other spaced sentence stops remain silent. */
static bool introduces_dot(const clarus_front *fe, const clarus_langdata *d, const clarus_tok *tok)
{
    static const char *const verbs[] = {
        "start", "starts", "starting", "begin", "begins", "beginning", "end", "ends", "ending"
    };
    clarus_tok prev;

    if (tok->len != 4 || memcmp(tok->s, "with", 4) != 0 || clarus_front_peek(fe, -1, &prev) != 1)
        return false;
    for (size_t i = 0; i < sizeof verbs / sizeof verbs[0]; i++) {
        const char *v = verbs[i];
        if (prev.len == strlen(v) && lower_of(d, prev.s[0]) == v[0] &&
            memcmp(prev.s + 1, v + 1, prev.len - 1) == 0)
            return true;
    }
    return false;
}

int en_expand(clarus_front *fe, const clarus_tok *tok)
{
    const clarus_langdata *d = clarus_front_data(fe);
    rd_ctx c;
    rd_tok r;
    rd_group g;
    bool replaced = (tok->flags & CLARUS_TK_REPLACED) != 0;
    bool stripped = false;
    char tt[24], tt2[12];
    clarus_tok nt, clean;
    bool more;
    uint32_t nm;
    int rc;

    if (tok->len == 0)
        return 0;
    if (memchr(tok->s, 0xAD, tok->len) != NULL) {
        uint8_t *buf = clarus_arena_alloc(clarus_front_arena(fe), tok->len, 1);
        uint32_t nlen = 0, nbody = 0;

        if (buf == NULL)
            return CLARUS_E_NOMEM;
        for (uint32_t k = 0; k < tok->len; k++) {
            if (tok->s[k] == 0xAD)
                continue;
            if (k < tok->body)
                nbody++;
            buf[nlen++] = tok->s[k];
        }
        if (nlen == 0)
            return 0;
        clean = *tok;
        clean.s = buf;
        clean.len = nlen;
        clean.body = nbody;
        stripped = true;
    }
    if (tok->len == 1 && is_squote(tok->s[0]))
        return named(fe, '\'');                 /* a lone apostrophe says apostrophe */
    more = !replaced && clarus_front_peek(fe, 1, &nt) == 1;
    memset(&c, 0, sizeof c);
    c.fe = fe;
    c.d = d;
    c.tok = tok;
    if (stripped)
        tok = &clean;
    c.adjacent = !replaced && ((tok->flags & CLARUS_TK_FIRST) != 0 || after_mark(fe));
    rd_parse(d, tok->s, tok->len, &r);

    if (!replaced && (looks_like_face(d, tok) || (tok->len == 2 && tok->s[0] == ':' && tok->s[1] == ':'))) {
        /* a face (`:)`, `;-)`) is one thing, for the symbol reader, which is offered the token whole
           before the marks are taken apart */
        clarus_tok whole;

        memset(&whole, 0, sizeof whole);
        whole.s = tok->s;
        whole.len = whole.body = tok->len;
        whole.flags = tok->flags;
        if ((rc = en_try_abbrev(fe, &whole)) > 0)
            return 0;
        if (rc < 0 && rc != CLARUS_E_NOSYS)
            return rc;
    }

    if (!replaced && tok->len >= 3 && is_opener(tok->s[0]) && is_closer(tok->s[tok->len - 1])) {
        /* offer bracketed numeric tokens such as `(914)` whole to `en_try_number` (area codes) */
        clarus_tok whole;

        memset(&whole, 0, sizeof whole);
        whole.s = tok->s;
        whole.len = whole.body = tok->len;
        whole.flags = tok->flags;
        if ((rc = en_try_number(fe, &whole)) > 0)
            return 0;
        if (rc < 0 && rc != CLARUS_E_NOSYS)
            return rc;
    }

    for (uint32_t k = 0; k < r.lead; k++)       /* a bracket breaks, a quotation mark does nothing */
        if (is_opener(tok->s[k]) && (rc = silent_break_text(&c, "(")) < 0)
            return rc;

    if (r.literal) {
        for (uint32_t i = r.lead; i < r.cend; i++) {
            const char *name = tok->s[i] == '-' ? "dash" : "dot";

            if ((rc = clarus_front_emit_text(fe, (const uint8_t *)name, strlen(name), SKIP_ALL)) < 0)
                return rc;
        }
        c.adjacent = false;
    } else if (optional_plural(d, &r)) {
        uint32_t n = r.cend - r.lead - 2;
        uint8_t *plural = clarus_arena_alloc(clarus_front_arena(fe), n + 1, 1);

        if (plural == NULL)
            return CLARUS_E_NOMEM;
        memcpy(plural, tok->s + r.lead, n);
        plural[n] = 's';
        if ((rc = read_part(&c, plural, n + 1, false)) < 0)
            return rc;
        r.cend++;                               /* consume the closing parenthesis */
    } else if (r.cend > r.lead) {
        clarus_tok core;
        uint32_t from = r.lead, to = r.cend;
        bool lead_break = false, trail_break = false;

        memset(&core, 0, sizeof core);
        core.s = tok->s + r.lead;
        core.len = r.aend - r.lead;
        core.body = r.cend - r.lead;
        core.flags = tok->flags;
        /* malformed annotation tokens bypass number/abbreviation readers and speak literally */
        rc = 0;
        for (uint32_t k = r.lead; k + 1 < r.cend && rc == 0; k++)
            if (tok->s[k] == '`' && tok->s[k + 1] == '[')
                rc = CLARUS_E_NOSYS;
        /* Quotation marks or brackets can hide a hyphenated dictionary key from the
           whole-token lookup. Offer the enclosed compound before splitting at the hyphen. */
        if (rc == 0 && (stripped || ((core.s != tok->s || core.body != tok->body) &&
                                     memchr(core.s, '-', core.body) != NULL)))
            rc = clarus_front_main(fe, core.s, core.body);
        if (rc == 0 && (rc = en_try_number(fe, &core)) == 0)
            rc = en_try_abbrev(fe, &core);
        if (rc > 0) {
            c.adjacent = false;
        } else if (rc < 0 && rc != CLARUS_E_NOSYS) {
            return rc;
        } else {
            uint32_t nd = 0;

            while (from + nd < to && tok->s[from + nd] == '-')
                nd++;
            if (nd == to - from && nd == 3 && (tok->flags & CLARUS_TK_FIRST) != 0 && more &&
                memchr(nt.s, '/', nt.body) != NULL) {
                for (uint32_t k = 0; k < 3; k++)
                    if ((rc = clarus_front_emit_text(fe, (const uint8_t *)"dash", 4, SKIP_ALL)) < 0)
                        return rc;
                c.adjacent = false;
                from = to;
            } else if (nd >= 2 && from + nd < to) {
                for (uint32_t k = 0; k < nd; k++)
                    if ((rc = clarus_front_emit_text(fe, (const uint8_t *)"dash", 4, SKIP_ALL)) < 0)
                        return rc;
                c.adjacent = false;
                from += nd;
            } else if (nd == 1 && meaningful_lead_dash(d, tok->s, from, to)) {
                if ((rc = clarus_front_emit_text(fe, (const uint8_t *)"dash", 4, SKIP_ALL)) < 0)
                    return rc;
                c.adjacent = false;
                from += 1;
            }
            /* a hyphen at the start or the end of a word is silent; two, or an en/em dash, break */
            while (from < to && is_dash(tok->s[from])) {
                lead_break = lead_break || tok->s[from] == B_EMDASH || tok->s[from] == B_ENDASH ||
                             (from + 1 < to && is_dash(tok->s[from + 1]));
                from++;
            }
            while (to > from && is_dash(tok->s[to - 1])) {
                trail_break = trail_break || tok->s[to - 1] == B_EMDASH || tok->s[to - 1] == B_ENDASH ||
                              (to - 1 > from && is_dash(tok->s[to - 2]));
                to--;
            }
            if (from == to) {                   /* nothing but dashes: spaced, they break */
                if (nd != 3 || r.lead != from)
                    rc = silent_break_text(&c, dash_text(tok->s, r.lead, r.cend, true, tt2));
                else
                    rc = 0;
            } else if ((rc = lead_break ? silent_break_text(&c, dash_text(tok->s, r.lead, from, true, tt2)) : 0) >= 0) {
                rc = read_cut(&c, tok->s, from, to, !stripped && from == r.lead && to == r.cend);
            }
            if (rc < 0)
                return rc;
            if (trail_break && from != to && (rc = silent_break_text(&c, dash_text(tok->s, to, r.cend, false, tt2))) < 0)
                return rc;
        }
    }

    if (more && nt.len == 1 && nt.s[0] == '.' && introduces_dot(fe, d, tok))
        return clarus_front_emit_text(fe, (const uint8_t *)"dot", 3, SKIP_ALL);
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
        if (replaced)                           /* nobody asks en_sentence_end about it */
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
