/*
 * lang/fi/src/reader.c -- Finnish sentence segmentation and token expansion.
 *
 * Spoken mark and symbol names come from table/sym (CLDR speech annotations).
 *   fi_expand emits leading marks (brackets break, quotes are silent), tries numbers and
 *   abbreviations (num.c, abbrev.c), and splits remaining tokens on internal delimiters (`.`, `,`,
 *   `;`, `:`, `-`, `'`, `/`, `\`, `!`, `?`). Consonantal runs without vowels are spelled by letter.
 *   fi_sentence_end ends sentences on `.`, `:`, `!`, or `?` (disambiguating `!`/`?` by the next
 *   word's case, keeping periods after single initials and dotted initialisms silent, and treating
 *   number + `.` before lowercase as an ordinal); `;` closes the stretch.
 */
#include <stdio.h>
#include <string.h>

#include "fi.h"
#include "lang/langdata.h"
#include "pack/schema.h"
#include "text/dict.h"

enum {
    GROUP_MAX = 16,
    SKIP_ALL = (1u << CLARUS_DICT_MAIN) | (1u << CLARUS_DICT_ROOT) | (1u << CLARUS_DICT_ABBV)
};

static bool is_alnum(const clarus_langdata *d, uint8_t b) { return fi_is_letter(d, b) || fi_is_digit(d, b); }

static bool is_mark(uint8_t b)
{
    return b == '.' || b == ',' || b == ';' || b == ':' || b == '!' || b == '?' || b == FI_B_ELLIPSIS;
}

static bool is_squote(uint8_t b) { return b == '\'' || b == FI_B_LSQUO || b == FI_B_RSQUO; }

static bool is_dquote(uint8_t b)
{
    return b == '"' || b == FI_B_LDQUO || b == FI_B_RDQUO || b == FI_B_LAQUO || b == FI_B_RAQUO;
}

static bool is_opener(uint8_t b) { return b == '('; }
static bool is_closer(uint8_t b) { return b == ')'; }
static bool is_dash(uint8_t b) { return b == '-' || b == FI_B_ENDASH || b == FI_B_EMDASH; }

/* ---- the vocabulary ----------------------------------------------------------------------------- */

const uint8_t *fi_sym_name(const clarus_langdata *d, uint8_t ch, size_t *len);
static const uint8_t *sym_name(const clarus_langdata *d, uint8_t ch, size_t *len)
{
    size_t size;
    const clarus_pk_table *t = fi_table(d, "sym", &size);
    int row;

    if (t == NULL || (row = clarus_pk_table_find(t, size, &ch, 1)) < 0)
        return NULL;
    return clarus_pk_table_cell(t, size, (uint32_t)row, 1, len);
}

int fi_char_name(clarus_front *fe, uint8_t ch, int mode, clarus_buf *out)
{
    size_t n;
    const uint8_t *name = sym_name(clarus_front_data(fe), ch, &n);

    (void)mode;
    if (name == NULL)
        return 0;
    return clarus_buf_append(out, name, n);
}

const uint8_t *fi_sym_name(const clarus_langdata *d, uint8_t ch, size_t *len)
{
    return sym_name(d, ch, len);
}

static int named(clarus_front *fe, uint8_t ch)
{
    size_t n;
    const uint8_t *name = sym_name(clarus_front_data(fe), ch, &n);
    int rc;

    if (name == NULL)
        return 0;
    rc = clarus_front_emit_text(fe, name, n, SKIP_ALL);
    return rc < 0 ? rc : 0;
}

/* The name of a character, said, for the other readers of the language (num.c, abbrev.c). */
int fi_say_char(clarus_front *fe, uint8_t ch);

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

    memset(r, 0, sizeof *r);
    r->s = s;
    r->len = len;
    while (i < len && (is_opener(s[i]) || is_dquote(s[i])))
        i++;
    j = len;
    while (j > i && (is_mark(s[j - 1]) || is_closer(s[j - 1]) || is_dquote(s[j - 1]) || is_squote(s[j - 1])))
        j--;
    while (j < len && is_squote(s[j]) && j > i && is_alnum(d, s[j - 1]))
        j++;                                    /* an apostrophe closing a word is the word's */
    r->lead = i;
    r->cend = j > i ? j : i;
    r->aend = r->cend;
    while (r->aend < len && is_mark(s[r->aend]))
        r->aend++;
}

typedef enum { G_NONE = 0, G_COMMA, G_SEMI, G_ELLIPSIS, G_STOP, G_QX } group_kind;

typedef struct rd_group {
    group_kind kind;
    char       text[GROUP_MAX + 4];
    uint32_t   n;
    uint32_t   nbracket;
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
        if (c == FI_B_ELLIPSIS) {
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

/* What the plan shows of the characters a token's tail made a pause of: on a token that is
   nothing but marks and the quotation marks round them, from the first mark to the end as written;
   on a comma's tail with text still to come, the last mark; on any other tail the last byte, and
   the ellipsis character three stops (the same observation as the plan of every language the
   shared front end reads). `more` is whether a token follows. */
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
            if (memchr(out, FI_B_ELLIPSIS, n - from) == NULL)
                return out;
        }
    }
    from = n - 1;
    if (kind == G_COMMA && more)
        while (from > cend && !is_mark(tok->s[from]))
            from--;
    if (tok->s[from] == FI_B_ELLIPSIS)
        return "...";
    out[0] = (char)tok->s[from];
    out[1] = 0;
    return out;
}

static int brk(clarus_front *fe, int kind, const char *mark, const char *text)
{
    return clarus_front_emit_break_text(fe, kind, CLARUS_MS_MODEL, mark, text);
}

/* ---- is the stop silent, and what follows it ------------------------------------------------------ */

/* Single capital letter or dotted uppercase initialism (A., E.U.): its period does not end a sentence. */
static bool initial_stop(const clarus_langdata *d, const rd_tok *r)
{
    const uint8_t *c = r->s + r->lead;
    uint32_t n = r->cend - r->lead;

    if (n == 1 && fi_is_letter(d, c[0]) && fi_is_upper(d, c[0]))
        return true;
    if (n >= 3 && (n & 1u) == 1u) {
        for (uint32_t k = 0; k < n; k++)
            if ((k & 1u) != 0 ? c[k] != '.' : !(fi_is_letter(d, c[k]) && fi_is_upper(d, c[k])))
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

/* Returns true if the next token begins (after openers/quotes) with an uppercase letter, digit, or sign. */
static bool begins_sentence(const clarus_langdata *d, const clarus_tok *next)
{
    uint32_t k = skip_openers(next);

    if (k >= next->len)
        return false;
    return !fi_is_letter(d, next->s[k]) || fi_is_upper(d, next->s[k]);
}

static bool begins_capital(const clarus_langdata *d, const clarus_tok *next)
{
    uint32_t k = skip_openers(next);

    return k < next->len && fi_is_upper(d, next->s[k]);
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

/* Is the core a whole number of digits, and the tail only its stop: a candidate ordinal? */
static bool number_stop(const clarus_langdata *d, const clarus_tok *tok, const rd_tok *r)
{
    if (r->cend <= r->lead || tok->len != r->cend + 1 || tok->s[r->cend] != '.')
        return false;
    for (uint32_t k = r->lead; k < r->cend; k++)
        if (!fi_is_digit(d, tok->s[k]))
            return false;
    return true;
}

/* A mark standing tight against a pronunciation annotation that follows is no sentence end. */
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

/* Does the stop after the number in tok belong to an ordinal, given the next token? (num.c asks.) */
bool fi_stop_is_ordinal(const clarus_langdata *d, const clarus_tok *tok, const clarus_tok *next);
bool fi_stop_is_ordinal(const clarus_langdata *d, const clarus_tok *tok, const clarus_tok *next)
{
    rd_tok r;

    rd_parse(d, tok->s, tok->len, &r);
    return number_stop(d, tok, &r) && next != NULL && !begins_capital(d, next);
}

/* emit: the break the mark makes is made here (fi_expand asks for it; fi_sentence_end only decides). */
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
        return CLARUS_SE_YES;
    if (g.kind != G_STOP && g.kind != G_QX)
        return CLARUS_SE_NO;
    if (g.kind == G_STOP && g.n == 1 && g.text[0] == '.') {
        if (number_stop(d, tok, &r)) {
            /* a number and its stop: an ordinal unless the sentence goes on with a capital, or ends */
            if (next == NULL)
                rc = CLARUS_SE_WAIT;
            else if (begins_capital(d, next))
                rc = CLARUS_SE_YES;
            else
                return CLARUS_SE_NO;
            if (rc != CLARUS_SE_NO && emit &&
                (e = brk(fe, CLARUS_BK_SENTENCE, g.text, tail_text(tok, r.lead, r.cend, g.kind, next != NULL, tt))) < 0)
                return e;
            return rc;
        }
        if (initial_stop(d, &r)) {
            if (next == NULL)
                rc = CLARUS_SE_WAIT;
            else
                return CLARUS_SE_NO;
            if (emit && (e = brk(fe, CLARUS_BK_SENTENCE, g.text, tail_text(tok, r.lead, r.cend, g.kind, false, tt))) < 0)
                return e;
            return rc;
        }
    }
    if (g.kind == G_QX)
        rc = next == NULL ? ((tok->flags & CLARUS_TK_BEFORE_PRON) ? CLARUS_SE_YES : CLARUS_SE_WAIT)
                          : begins_sentence(d, next) ? CLARUS_SE_YES : CLARUS_SE_NO;
    else
        rc = CLARUS_SE_YES;
    if (emit && (e = brk(fe, rc == CLARUS_SE_NO ? CLARUS_BK_COMMA : CLARUS_BK_SENTENCE, g.text,
                         tail_text(tok, r.lead, r.cend, g.kind, next != NULL, tt))) < 0)
        return e;
    return rc;
}

int fi_sentence_end(clarus_front *fe, const clarus_tok *tok, const clarus_tok *next)
{
    return decide(fe, tok, next, false);
}

/* ---- reading a core --------------------------------------------------------------------------- */

typedef struct rd_ctx {
    clarus_front          *fe;
    const clarus_langdata *d;
    const clarus_tok      *tok;
    bool                adjacent;       /* the last thing before this point is a break, or nothing */
    bool                hyphen;         /* the next word follows a hyphen that joined it            */
    const uint8_t      *after;          /* what follows the part being read in its token, after a hyphen */
    size_t              after_n;
} rd_ctx;

/* A letter said by its name, as the name's words; the index of the last word emitted, or an error. */
static int say_name(clarus_front *fe, const char *name, unsigned flags)
{
    size_t n = strlen(name);
    const char *p = name, *e;
    int rc = 0, last = 0;

    while (n > 0 && rc >= 0) {
        e = memchr(p, ' ', n);
        size_t k = e != NULL ? (size_t)(e - p) : n;

        if (k > 0) {
            rc = clarus_front_emit_word(fe, (const uint8_t *)p, k, flags);
            if (rc >= 0) {
                fi_note(fe, rc, FI_WF_LETTER);
                last = rc;
            }
        }
        p += k + (e != NULL ? 1 : 0);
        n -= k + (e != NULL ? 1 : 0);
    }
    return rc < 0 ? rc : last;
}

/* The name of a letter of the alphabet (a closed class of thirty: the standard names of the
   Finnish alphabet as Karlsson 2018 gives them, notices/cite/karlsson-2018.txt), by the letter's base. */
static const char *letter_name(uint8_t c)
{
    static const char *const names[26] = {
        "aa", "bee", "see", "dee", "ee", "\344f", "gee", "hoo", "ii", "jii", "koo", "\344l", "\344m",
        "\344n", "oo", "pee", "kuu", "\344r", "\344s", "tee", "uu", "vee", "kaksoisvee", "\344ks", "yy", "tset"
    };
    if (c >= 'a' && c <= 'z')
        return names[c - 'a'];
    return NULL;
}

const char *fi_letter_name(uint8_t c)
{
    return letter_name(c);
}

/* The small letter a byte stands for in the alphabet of 26, for a letter's name: accented
   letters are their base letter (the alphabet table's `base` column). */
static uint8_t alpha_of(const clarus_langdata *d, uint8_t c)
{
    c = fi_lower(d, c);
    if (c >= 'a' && c <= 'z')
        return c;
    if (d != NULL && d->charset != NULL) {
        uint8_t b = fi_lower(d, d->charset[c].base);
        if (b >= 'a' && b <= 'z')
            return b;
    }
    return 0;
}

static bool is_vowel(const clarus_langdata *d, uint8_t c)
{
    c = fi_lower(d, c);
    if (strchr("aeiouy", c) != NULL || c == 0xE4 || c == 0xF6 || c == 0xE5)
        return true;
    return alpha_of(d, c) != 0 && strchr("aeiouy", alpha_of(d, c)) != NULL;
}

/* Does a name or a word take the front vowels in its endings? By its last vowel of the two harmonies; a name of
   neutral vowels only (bee, ii) takes them (Karlsson 2018, vowel harmony). */
static bool fi_all_letters(const clarus_langdata *d, const uint8_t *s, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (!fi_is_letter(d, s[i]))
            return false;
    return n > 0;
}

static bool front_harmony(const uint8_t *w, size_t n)
{
    for (size_t i = n; i > 0; i--) {
        uint8_t c = w[i - 1];

        if (c == 'a' || c == 'o' || c == 'u')
            return false;
        if (c == 0xE4 || c == 0xF6 || c == 'y')
            return true;
    }
    return true;
}

/* Spells s[0..n) letter by letter; an optional case suffix after a colon (`BBC:n`) attaches to the last letter name. */
static int spell(rd_ctx *c, const uint8_t *s, size_t n, const uint8_t *tail, size_t tn)
{
    int first = -1, last = -1;

    for (size_t k = 0; k < n; k++) {
        uint8_t ch = fi_lower(c->d, s[k]);
        const char *name;
        char buf[40];
        int rc;

        if (ch == 0xE4)
            name = "\344\344";
        else if (ch == 0xF6)
            name = "\366\366";
        else if (ch == 0xE5)
            name = "ruotsalainen oo";
        else
            name = letter_name(alpha_of(c->d, ch));
        if (name == NULL)
            continue;
        if (k + 1 == n && tn > 0) {
            size_t m = strlen(name);

            memcpy(buf, name, m < 24 ? m : 24);
            m = m < 24 ? m : 24;
            if (strchr("aeiouy\344\366", (unsigned char)buf[m - 1]) == NULL && m < sizeof buf - 1)
                buf[m++] = (char)0xE4;              /* a name that ends in a consonant takes the vowel */
            {
                bool front = front_harmony((const uint8_t *)buf, m);

                for (size_t q = 0; q < tn && m < sizeof buf - 1; q++) {
                    uint8_t t = fi_lower(c->d, tail[q]);

                    if (t == 'a' || t == 0xE4)
                        t = front ? 0xE4 : 'a';
                    buf[m++] = (char)t;
                }
            }
            buf[m] = 0;
            name = buf;
        }
        rc = say_name(c->fe, name, CLARUS_EW_LETTER);
        if (rc < 0)
            return rc;
        if (first < 0) {
            first = rc;
            for (const char *q = name; *q != 0; q++)
                first -= *q == ' ';
        }
        last = rc;
    }
    if (first >= 0 && last > first) {           /* the letters of one token are a run: first, ones between, last */
        for (int w = first; w <= last; w++)
            fi_note(c->fe, w, FI_WF_SPELL);
        fi_note(c->fe, first, FI_WF_NUM_FIRST);
        fi_note(c->fe, last, FI_WF_NUM_LAST);
    }
    c->adjacent = false;
    return 0;
}

/* Returns true if a 2-5 letter uppercase token is phonotactically pronounceable as a Finnish word
   (not all vowels; legal onset cluster; empty, single non-h consonant, or geminate coda). */
static bool pronounceable(const clarus_langdata *d, const uint8_t *low, size_t m)
{
    size_t first = 0, last = m, i = 0;
    bool conv = fi_conv(11);

    while (i < m && is_vowel(d, low[i]))
        i++;
    if (i == m)
        return false;                           /* vowels only */
    while (first < m && !is_vowel(d, low[first]))
        first++;
    if (first == m)
        return false;
    while (last > first + 1 && !is_vowel(d, low[last - 1]))
        last--;
    if (first > (conv ? 3u : 1u) || (first >= 2 && !fi_onset_ok(low, first)))
        return false;
    switch (m - last) {
    case 0:
        return true;
    case 1:
        return !conv || low[last] != 'h';
    case 2:
        return conv && low[last] == low[last + 1];
    default:
        return false;
    }
}

/* The letters s[0..n) said by their names, as one run of words (for the other readers of the language). */
int fi_spell(clarus_front *fe, const uint8_t *s, size_t n);
int fi_spell(clarus_front *fe, const uint8_t *s, size_t n)
{
    rd_ctx c;

    memset(&c, 0, sizeof c);
    c.fe = fe;
    c.d = clarus_front_data(fe);
    return spell(&c, s, n, NULL, 0);
}

/* Names a lone accented letter outside the Finnish alphabet as letter + diacritic mark, or expands
   ligatures (`æ`, `œ`, `ß`) and stroked `ø`. */
static int say_accented(rd_ctx *c, uint8_t ch)
{
    size_t size, len = 0;
    const clarus_pk_table *t = fi_table(c->d, "accent", &size);
    const uint8_t *base, *mark;
    int row, rc;
    size_t ml = 0, nl;
    const uint8_t *nm;

    if (ch == 0xDF || ch == 0xC6 || ch == 0xE6 || ch == 0x8C || ch == 0x9C || ch == 0xD8 || ch == 0xF8) {
        const char *w = ch == 0xDF ? "\344s \344s" : ch == 0xD8 || ch == 0xF8 ? letter_name('o') :
                        (ch == 0xC6 || ch == 0xE6) ? "aa ee" : "oo ee";

        rc = say_name(c->fe, w, CLARUS_EW_LETTER);
        c->adjacent = false;
        return rc < 0 ? rc : 1;
    }
    if (t == NULL || (row = clarus_pk_table_find(t, size, &ch, 1)) < 0)
        return 0;
    base = clarus_pk_table_cell(t, size, (uint32_t)row, 1, &len);
    mark = clarus_pk_table_cell(t, size, (uint32_t)row, 2, &ml);
    if (base == NULL || len != 1 || mark == NULL || ml != 1)
        return 0;
    rc = say_name(c->fe, letter_name(base[0]), CLARUS_EW_LETTER);
    if (rc < 0)
        return rc;
    nm = sym_name(c->d, mark[0], &nl);
    if (nm != NULL && (rc = clarus_front_emit_text(c->fe, nm, nl, SKIP_ALL)) < 0)
        return rc;
    c->adjacent = false;
    return 1;
}

/* One run of letters (and the apostrophes and colons that join it), as a word in small letters. */
static int read_word(rd_ctx *c, const uint8_t *p, uint32_t n)
{
    uint8_t *low;
    uint32_t m = 0, colon = n;
    bool vowel = false, caps = true, spelled;
    int rc;

    for (uint32_t k = 0; k < n; k++)
        if (p[k] == ':' && k > 0 && k + 1 < n) {
            colon = k;
            break;
        }
    low = clarus_arena_alloc(clarus_front_arena(c->fe), n + 1, 1);
    if (low == NULL)
        return CLARUS_E_NOMEM;
    for (uint32_t k = 0; k < colon; k++) {
        if (is_squote(p[k]))
            continue;
        low[m] = fi_lower(c->d, p[k]);
        caps = caps && fi_is_upper(c->d, p[k]);
        vowel = vowel || is_vowel(c->d, low[m]);
        m++;
    }
    if (m == 0)
        return 0;
    if (m == 1 && colon == n && ((uint8_t)p[0] >= 0xC0 || p[0] == 0x8C || p[0] == 0x9C) && (rc = say_accented(c, p[0])) != 0)
        return rc < 0 ? rc : 0;
    spelled = !vowel || m == 1 || (caps && colon < n && m >= 2) || (caps && m <= 5 && !pronounceable(c->d, low, m));
    if (colon < n && fi_all_letters(c->d, p + colon + 1, n - colon - 1)) {
        const uint8_t *tail = p + colon + 1;
        size_t tn = n - colon - 1;

        if (spelled)
            return spell(c, low, m, tail, tn);
        for (size_t q = 0; q < tn && m < n; q++)
            low[m++] = fi_lower(c->d, tail[q]);
    } else if (colon < n) {                      /* not an ending: the colon is said, the rest is a word of its own */
        if (spelled)
            rc = spell(c, low, m, NULL, 0);
        else
            rc = clarus_front_emit_word(c->fe, low, m, 0) < 0 ? CLARUS_E_NOMEM : 0;
        if (rc < 0)
            return rc;
        c->adjacent = false;
        rc = named(c->fe, ':');
        if (rc < 0)
            return rc;
        return read_word(c, p + colon + 1, n - colon - 1);
    }
    if (spelled)
        return spell(c, low, m, NULL, 0);
    rc = clarus_front_emit_word(c->fe, low, m, 0);
    if (rc < 0)
        return rc;
    if (c->hyphen) {
        fi_note(c->fe, rc, FI_WF_HYPHEN2);
        c->hyphen = false;
    }
    c->adjacent = false;
    return 0;
}

/* Expands one segment of a token: checks dictionaries, numbers, and abbreviations if not `whole`, then
   splits transitions between digits and letters. */
static int read_part(rd_ctx *c, const uint8_t *p, uint32_t n, bool whole)
{
    clarus_tok t;
    uint32_t i = 0;
    bool all_apos = true;
    int rc;

    for (uint32_t k = 0; k < n; k++)
        all_apos = all_apos && is_squote(p[k]);
    if (n == 0 || all_apos)
        return 0;
    if (p != c->tok->s || n != c->tok->body) {
        if ((rc = clarus_front_main(c->fe, p, n)) != 0) {
            c->adjacent = false;
            return rc < 0 ? rc : 0;
        }
    }
    if (!whole) {
        fi_unit *un = fi_unit_of(c->fe);

        if (un != NULL) {
            un->after = c->after;
            un->after_n = c->after_n;
            un->whole = false;
        }
        memset(&t, 0, sizeof t);
        t.s = p;
        t.len = t.body = n;
        t.flags = c->tok->flags;
        if ((rc = fi_try_number(c->fe, &t)) == 0 && (rc = fi_try_abbrev(c->fe, &t)) == 0)
            rc = CLARUS_E_NOSYS;
        if (rc > 0) {
            c->adjacent = false;
            return 0;
        }
        if (rc < 0 && rc != CLARUS_E_NOSYS)
            return rc;
    }
    while (i < n) {
        uint32_t j = i;
        bool dig = fi_is_digit(c->d, p[i]);

        while (j < n && fi_is_digit(c->d, p[j]) == dig)
            j++;
        if (dig && n != j - i) {                /* digits joined to letters: the number alone */
            memset(&t, 0, sizeof t);
            t.s = p + i;
            t.len = t.body = j - i;
            t.flags = c->tok->flags;
            rc = fi_try_number(c->fe, &t);
            if (rc < 0 && rc != CLARUS_E_NOSYS)
                return rc;
            if (rc > 0) {
                c->adjacent = false;
                i = j;
                continue;
            }
        }
        rc = dig ? read_word(c, p + i, j - i) : read_word(c, p + i, j - i);
        if (rc < 0)
            return rc;
        i = j;
    }
    return 0;
}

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

/* Splits token core s[a..b) on internal punctuation delimiters; `whole` is true when unsplit. */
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
        if (ch == ':' && p > run && p + 1 < b && fi_is_letter(d, s[p - 1]) && fi_is_letter(d, s[p + 1])) {
            p++;                                /* talo:puisto is the one word talopuisto */
            continue;
        }
        c->after = is_dash(ch) && p + 1 < b ? s + p + 1 : NULL;
        c->after_n = c->after != NULL ? b - (p + 1) : 0;
        if (p > run && (rc = read_part(c, s + run, p - run, false)) < 0)
            return rc;
        c->after = NULL;
        c->after_n = 0;
        cut = true;
        if (is_dash(ch)) {                      /* a hyphen joins; two, or an em dash, break */
            bool em = false;

            for (q = p; q < b && is_dash(s[q]); q++)
                em = em || s[q] == FI_B_EMDASH;
            if (q - p >= 2 || em)
                rc = silent_break_text(c, dash_text(s, p, q, false, dt));
            else {
                rc = 0;
                if (ch == '-' && p > a && q < b && is_alnum(d, s[p - 1]) && is_alnum(d, s[q]))
                    c->hyphen = true;
            }
        } else if (ch == '/' || ch == '\\') {
            rc = named(c->fe, ch);
            c->adjacent = false;
        } else if (is_mark(ch)) {
            rd_group g;

            for (q = p; q < b && is_mark(s[q]); q++)
                ;
            if (q == p + 1 && p > a && q < b && is_alnum(d, s[p - 1]) && is_alnum(d, s[q]) &&
                (ch == '.' || ch == '!' || ch == '?' || ch == ':')) {
                rc = named(c->fe, ch);          /* talo.puisto: a mark between letters is said */
                c->adjacent = false;
            } else {
                group_of(s, p, q, &g);
                rc = one_break_text(c, g.kind == G_SEMI ? CLARUS_BK_SEMICOLON : CLARUS_BK_COMMA, g.text, NULL);
            }
        } else if (is_opener(ch)) {
            rc = silent_break_text(c, "(");
        } else if (is_closer(ch)) {
            if (q < b && (is_alnum(d, s[q]) || !(is_mark(s[q]) || is_closer(s[q]) || is_dquote(s[q])))) {
                /* tight against a following letter or sign: named */
                rc = named(c->fe, ch);
                c->adjacent = false;
            } else if (q < b && is_mark(s[q])) {
                rc = 0;
            } else {
                rc = silent_break_text(c, ")");
            }
        } else if (is_dquote(ch)) {
            rc = 0;
        } else {
            rc = named(c->fe, ch);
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

/* ---- fi_expand ---------------------------------------------------------------------------------- */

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

int fi_expand(clarus_front *fe, const clarus_tok *tok_in)
{
    const clarus_tok *tok = tok_in;
    const clarus_langdata *d = clarus_front_data(fe);
    rd_ctx c;
    rd_tok r;
    rd_group g;
    bool replaced = (tok->flags & CLARUS_TK_REPLACED) != 0;
    char tt[24], tt2[12];
    clarus_tok nt;
    bool more;
    uint32_t nm;
    int rc;

    if ((tok->flags & CLARUS_TK_FIRST) != 0 || clarus_front_user(fe) == NULL) {
        fi_unit *u = clarus_arena_alloc(clarus_front_arena(fe), sizeof *u, 8);

        if (u == NULL)
            return CLARUS_E_NOMEM;
        memset(u, 0, sizeof *u);
        clarus_front_set_user(fe, u);
    }
    {
        fi_unit *un = fi_unit_of(fe);

        if (un != NULL) {
            un->ncons = 0;
            un->skip = 0;
        }
    }
    if (tok->len == 0)
        return 0;
    if (tok->len == 1 && is_squote(tok->s[0]))
        return named(fe, '\'');
    more = !replaced && clarus_front_peek(fe, 1, &nt) == 1;
    memset(&c, 0, sizeof c);
    c.fe = fe;
    c.d = d;
    c.tok = tok;
    c.adjacent = !replaced && ((tok->flags & CLARUS_TK_FIRST) != 0 || after_mark(fe));
    rd_parse(d, tok->s, tok->len, &r);

    for (uint32_t k = 0; k < r.lead; k++)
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
        core.src_off = tok->src_off + r.lead;
        core.flags = tok->flags;
        {
            fi_unit *un = fi_unit_of(fe);

            if (un != NULL) {
                un->after = NULL;
                un->after_n = 0;
                un->whole = true;
            }
        }
        if ((rc = fi_try_number(fe, &core)) == 0)
            rc = fi_try_abbrev(fe, &core);
        if (rc > 0) {
            c.adjacent = false;
        } else if (rc < 0 && rc != CLARUS_E_NOSYS) {
            return rc;
        } else {
            while (from < to && is_dash(tok->s[from])) {
                lead_break = lead_break || tok->s[from] == FI_B_EMDASH || (from + 1 < to && is_dash(tok->s[from + 1]));
                from++;
            }
            while (to > from && is_dash(tok->s[to - 1])) {
                trail_break = trail_break || tok->s[to - 1] == FI_B_EMDASH || (to - 1 > from && is_dash(tok->s[to - 2]));
                to--;
            }
            if (from == to)
                rc = silent_break_text(&c, dash_text(tok->s, r.lead, r.cend, true, tt2));
            else if ((rc = lead_break ? silent_break_text(&c, dash_text(tok->s, r.lead, from, true, tt2)) : 0) >= 0)
                rc = read_cut(&c, tok->s, from, to, from == r.lead && to == r.cend);
            if (rc < 0)
                return rc;
            if (trail_break && from != to && (rc = silent_break_text(&c, dash_text(tok->s, to, r.cend, false, tt2))) < 0)
                return rc;
        }
    }

    {
        fi_unit *un = fi_unit_of(fe);

        if (un != NULL && un->ncons > 0) {      /* the reading took in tokens: the last one's marks are the tail */
            tok = &un->last;
            rd_parse(d, tok->s, tok->len, &r);
            more = clarus_front_peek(fe, 1, &nt) == 1;
            un->ncons = 0;
        }
    }
    group_of(tok->s, r.cend, tok->len, &g);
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
        if (replaced)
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
