/*
 * lang/pl/src/pl_reader.c -- Polish tokenizer and sentence boundary detector.
 *
 * Contract: pl.h. Punctuation and symbol names come from Unicode CLDR (lang/plpl/data/text-sym.tsv),
 * and letter names from standard Polish orthography (lang/plpl/data/text-letter.tsv).
 *
 * WHAT IS DONE HERE
 *
 *   pl_expand takes one token of the front end and reads it: openers in front of it (a bracket
 *   breaks, a quotation mark does nothing), the core, and the marks and closers behind it. A token
 *   whose core is a number is offered to the number reader (pl_num.c); what is left is cut where a
 *   mark stands between letters (a stop, an exclamation mark, a question mark, a colon, a slash:
 *   read aloud by name; a comma, a semicolon, a bracket: a break; a hyphen: two words with no
 *   pause) and each part is read as a word, or, where it has no vowel, letter by letter.
 *
 *   The one-letter prepositions w and z and the negation nie are written apart and spoken as the
 *   first syllable of the next word: pl_expand emits them as one word with it (the next token is
 *   consumed). A preposition before a token that is not read as a word (a lone mark) is not merged
 *   and is read as the letter it is.
 *
 *   pl_sentence_end: a full stop or a colon followed by white space ends a sentence, whatever the
 *   case of the next word, except the stop after a single letter and between the letters of a
 *   dotted initialism; ! and ? end it before a word that does not begin with a small letter, and
 *   otherwise leave a comma's pause inside the sentence.
 */
#include <string.h>

#include "lang/langdata.h"
#include "pack/schema.h"
#include "pl.h"
#include "text/dict.h"

enum {
    B_EURO = 0x80, B_ELLIPSIS = 0x85, B_LSQUO = 0x91, B_RSQUO = 0x92, B_LDQUO = 0x93, B_RDQUO = 0x94,
    B_ENDASH = 0x96, B_EMDASH = 0x97, B_LAQUO = 0xAB, B_RAQUO = 0xBB, B_SHY = 0xAD,
    GROUP_MAX = 16,
    SKIP_ALL = (1u << CLARUS_DICT_MAIN) | (1u << CLARUS_DICT_ROOT) | (1u << CLARUS_DICT_ABBV)
};

/* ---- tables ---------------------------------------------------------------------------------- */

const clarus_pk_table *pl_table(const clarus_langdata *d, const char *section, size_t *size)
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

int pl_name_of(const clarus_langdata *d, uint8_t ch, bool letter, clarus_buf *out)
{
    size_t size, len = 0;
    const clarus_pk_table *t = pl_table(d, letter ? "table/letter" : "table/sym", &size);
    int row;
    const uint8_t *name;

    if (t == NULL || (row = clarus_pk_table_find(t, size, &ch, 1)) < 0)
        return 0;
    name = clarus_pk_table_cell(t, size, (uint32_t)row, 1, &len);
    if (name == NULL || len == 0)
        return 0;
    return clarus_buf_append(out, name, len) == 0 ? 1 : 0;
}

int pl_ready(const clarus_langdata *d)
{
    size_t size;

    if (d == NULL || d->inv.facts == NULL || (d->inv.facts->id >> 16) != 17u)
        return CLARUS_E_DATA;
    if (pl_table(d, "table/sym", &size) == NULL || pl_table(d, "table/letter", &size) == NULL ||
        pl_table(d, "table/func", &size) == NULL || pl_table(d, "table/num", &size) == NULL ||
        pl_table(d, "table/month", &size) == NULL || pl_table(d, "table/unit", &size) == NULL ||
        pl_table(d, "table/money", &size) == NULL || pl_table(d, "table/gov", &size) == NULL)
        return CLARUS_E_DATA;
    return 0;
}

/* ---- bytes ------------------------------------------------------------------------------------ */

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

/* Round brackets break; a square or curly bracket stands for one when it is attached to a word and is
   silent when it stands alone. */
static bool is_opener(uint8_t b) { return b == '(' || b == '[' || b == '{'; }
static bool is_closer(uint8_t b) { return b == ')' || b == ']' || b == '}'; }
static bool is_dash(uint8_t b) { return b == '-' || b == B_ENDASH || b == B_EMDASH; }

/* ---- a token taken apart ---------------------------------------------------------------------- */

/* [0, lead) openers and quotation marks; [lead, cend) the core; [cend, aend) the marks attached to the
   core; the rest of the tail follows to len. */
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
    while (i < len && (is_opener(s[i]) || is_dquote(s[i]) || is_squote(s[i])))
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

void pl_tok_core(const clarus_tok *t, uint32_t *a, uint32_t *b)
{
    rd_tok r;

    rd_parse(t->s, t->len, &r);
    *a = r.lead;
    *b = r.cend;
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

/* What the plan shows of the characters a token's tail made a pause of: on a token that is nothing but
   marks and the quotation marks round them, from the first mark to the end as written; on a comma's
   tail with text still to come, the last mark; on any other tail the last byte, and the ellipsis
   character three stops. `more` is whether a token follows. */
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

/* A single letter, or a dotted initialism (a letter, a stop, a letter, ... with every piece one
   letter): its stop is no sentence end and makes no pause. */
static bool silent_stop(const clarus_langdata *d, const rd_tok *r)
{
    const uint8_t *c = r->s + r->lead;
    uint32_t n = r->cend - r->lead;

    if (n == 1 && is_letter(d, c[0]))
        return true;
    if (n >= 3 && (n & 1u) == 1u) {
        for (uint32_t k = 0; k < n; k++)
            if ((k & 1u) != 0 ? c[k] != '.' : !is_letter(d, c[k]))
                return false;
        return true;
    }
    return false;
}

/* A day of the month written as a number and a stop before the name of a month (5. maja): the stop belongs to the
   ordinal. */
static bool day_before_month(const clarus_langdata *d, const rd_tok *r, const clarus_tok *next, const clarus_front *fe)
{
    uint32_t n = r->cend - r->lead;
    unsigned v = 0;

    if (n < 1 || n > 2)
        return false;
    for (uint32_t k = 0; k < n; k++) {
        if (!is_digit(d, r->s[r->lead + k]))
            return false;
        v = v * 10 + (unsigned)(r->s[r->lead + k] - '0');
    }
    return v >= 1 && v <= 31 && pl_is_month_token(fe, next);
}

/* The token that decides whether a mark ends the sentence: the one after tok, or the one after a token
   of dashes that follows it (a dash alone is passed over, `Nie? - Tak.`: the sentence ends). */
static bool begins_small_letter(const clarus_langdata *d, const clarus_tok *next)
{
    return next->len != 0 && is_letter(d, next->s[0]) && !is_upper(d, next->s[0]);
}

/* A single full stop, exclamation mark, question mark or colon tight against a pronunciation annotation
   is read aloud and the pronunciation goes on in the same sentence. Returns how many marks. */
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

/* emit: the break the mark makes is made here (pl_expand asks for it; pl_sentence_end only decides). */
static int decide(clarus_front *fe, const clarus_tok *tok, const clarus_tok *next, bool emit)
{
    const clarus_langdata *d = clarus_front_data(fe);
    char tt[24];
    rd_tok r;
    rd_group g;
    int rc, e;

    rd_parse(tok->s, tok->len, &r);
    if (tight_pron_marks(tok, &r) != 0)
        return CLARUS_SE_NO;
    group_of(tok->s, r.cend, tok->len, &g);
    if (g.kind == G_SEMI && g.n == 1)
        return CLARUS_SE_YES;                      /* a semicolon closes the stretch, with a comma's melody */
    if (g.kind != G_STOP && g.kind != G_QX)
        return CLARUS_SE_NO;
    if (g.kind == G_STOP && g.n == 1 && g.text[0] == '.' && r.cend > r.lead && silent_stop(d, &r))
        return CLARUS_SE_NO;                       /* a single letter's stop, an initialism's: no break at all */
    if (g.kind == G_STOP && g.n == 1 && g.text[0] == '.' && next != NULL && day_before_month(d, &r, next, fe))
        return CLARUS_SE_NO;                       /* 5. maja: the stop of an ordinal */
    if (g.kind == G_STOP && g.n == 1 && g.text[0] == '.' && next != NULL &&
        (begins_small_letter(d, next) || is_digit(d, next->s[0])) && pl_is_abbr_dot(fe, tok))
        return CLARUS_SE_NO;                       /* pon. rano: the stop of an abbreviation of CLDR's */
    if (g.kind == G_QX)
        rc = next == NULL ? ((tok->flags & CLARUS_TK_BEFORE_PRON) ? CLARUS_SE_YES : CLARUS_SE_WAIT)
                          : begins_small_letter(d, next) ? CLARUS_SE_NO : CLARUS_SE_YES;
    else
        rc = CLARUS_SE_YES;
    if (emit && (e = brk(fe, rc == CLARUS_SE_NO ? CLARUS_BK_COMMA : CLARUS_BK_SENTENCE, g.text,
                         tail_text(tok, r.lead, r.cend, g.kind, next != NULL, tt))) < 0)
        return e;
    return rc;
}

int pl_sentence_end(clarus_front *fe, const clarus_tok *tok, const clarus_tok *next)
{
    return decide(fe, tok, next, false);
}

/* ---- reading a core --------------------------------------------------------------------------- */

typedef struct rd_ctx {
    clarus_front          *fe;
    const clarus_langdata *d;
    const clarus_tok      *tok;
    unsigned            off;                    /* tokens consumed after the one `expand` was given */
    bool                adjacent;               /* the last thing before this point is a break, or nothing */
    uint8_t             prefix[8];              /* a preposition to merge with the first word emitted */
    uint32_t            nprefix;
} rd_ctx;

/* A word to the front end, with the pending preposition in front of it. */
static int emit_word(rd_ctx *c, const uint8_t *s, size_t n, unsigned flags)
{
    uint8_t buf[128];
    int rc;

    if (c->nprefix != 0 && n + c->nprefix < sizeof buf) {
        memcpy(buf, c->prefix, c->nprefix);
        memcpy(buf + c->nprefix, s, n);
        s = buf;
        n += c->nprefix;
        c->nprefix = 0;
        flags &= ~(unsigned)CLARUS_EW_LETTER;
    }
    rc = clarus_front_emit_word(c->fe, s, n, flags);
    c->adjacent = false;
    return rc < 0 ? rc : 0;
}

/* The name of a mark or a symbol, said. */
static int named(clarus_front *fe, uint8_t ch)
{
    clarus_buf name = CLARUS_BUF_INIT;
    int rc = 0;

    if (pl_name_of(clarus_front_data(fe), ch, false, &name) == 1)
        rc = clarus_front_emit_text(fe, name.p, name.len, SKIP_ALL);
    clarus_buf_free(&name);
    return rc < 0 ? rc : 0;
}

/* A letter said by its name, as a word of its own. */
static int spell_letter(rd_ctx *c, uint8_t b)
{
    clarus_buf name = CLARUS_BUF_INIT;
    int rc = 0;
    uint8_t l = lower_of(c->d, b);

    if (pl_name_of(c->d, l, true, &name) == 1)
        rc = emit_word(c, name.p, name.len, CLARUS_EW_LETTER | CLARUS_EW_NO_ROOT);
    clarus_buf_free(&name);
    return rc;
}

/* A part of a core with no vowel is spelled: its letters one by one. */
static int spell_part(rd_ctx *c, const uint8_t *p, uint32_t n)
{
    int rc = 0;

    for (uint32_t k = 0; k < n && rc == 0; k++) {
        if (is_letter(c->d, p[k]))
            rc = spell_letter(c, p[k]);
        else if (is_digit(c->d, p[k]))
            rc = named(c->fe, p[k]);
    }
    return rc;
}

/* Is an all-caps token containing a vowel read as a word? Decided phonotactically: read as a word
   when its letter sequence can form Polish syllables, and spelled out otherwise. Vowels are a e i o u
   and Polish accented vowels. */
static bool caps_word(const uint8_t *s, size_t n)
{
    size_t i = 0, first, last;
    bool v[64];

    if (n < 2 || n > 64)
        return false;
    for (size_t k = 0; k < n; k++)
        v[k] = s[k] == 'a' || s[k] == 'e' || s[k] == 'i' || s[k] == 'o' || s[k] == 'u' || s[k] == PL_O_ACUTE ||
               s[k] == PL_A_OGONEK || s[k] == PL_E_OGONEK;
    while (i < n && !v[i])
        i++;
    if (i == n)
        return false;
    first = i;
    last = n;
    while (last > 0 && !v[last - 1])
        last--;
    if (first > 2 || (first == 2 && !(strchr("pbtdkgfvcszx", s[0]) != NULL && strchr("rlw", s[1]) != NULL) &&
                       !(s[0] == 's' && strchr("ptkmnl", s[1]) != NULL) && !(s[0] == 'z' && strchr("bdgmnlw", s[1]) != NULL)))
        return false;                           /* an initial cluster Polish does not begin a word with */
    if (n - last >= 2)
        return false;                           /* a final cluster of two or more is not a word's */
    if (n == 2 && v[0] && v[1])
        return false;
    for (size_t k = 0; k + 2 < n; k++)
        if (v[k] && v[k + 1] && v[k + 2])
            return false;
    for (size_t k = first; k < last;) {         /* a cluster inside the word of more than two consonants */
        size_t e = k;

        while (e < last && !v[e])
            e++;
        if (e - k > 3)
            return false;
        k = e + 1;
    }
    return true;
}

/* One part of a core: looked up in the main dictionaries if it is a part and not the whole core, then
   read as a word in small letters, or spelled if it has no vowel. */
static int read_part(rd_ctx *c, const uint8_t *p, uint32_t n, bool whole)
{
    uint8_t low[128];
    uint32_t m = 0;
    int rc;

    if (n == 0)
        return 0;
    if (p != c->tok->s || n != c->tok->body) {      /* the front end looked the whole token up */
        if ((rc = clarus_front_main(c->fe, p, n)) != 0) {
            c->adjacent = false;
            return rc < 0 ? rc : 0;
        }
    }
    (void)whole;
    {
        bool anydigit = false;

        for (uint32_t k = 0; k < n; k++)
            anydigit = anydigit || is_digit(c->d, p[k]);
        if (anydigit) {
            clarus_tok t;

            memset(&t, 0, sizeof t);
            t.s = p;
            t.len = t.body = n;
            t.flags = c->tok->flags;
            rc = pl_try_number(c->fe, &t, c->nprefix != 0 ? c->prefix : NULL, c->nprefix, c->off);
            if (rc > 0) {
                c->nprefix = 0;
                c->adjacent = false;
                return 0;
            }
            if (rc < 0 && rc != CLARUS_E_NOSYS)
                return rc;
        }
    }
    for (uint32_t k = 0; k < n && m < sizeof low; k++) {
        if (is_squote(p[k]))
            continue;                               /* an apostrophe inside a word vanishes */
        low[m++] = lower_of(c->d, p[k]);
    }
    if (m == 0)
        return 0;
    {
        bool caps = n >= 2;

        for (uint32_t k = 0; k < n && caps; k++)
            caps = is_upper(c->d, p[k]);
        if (!pl_has_vowel(low, m) || (caps && !caps_word(low, m)))
            return spell_part(c, low, m);
    }
    return emit_word(c, low, m, 0);
}

/* A break, unless the last thing before it is a break (or nothing): two that meet make one pause, the
   first. mark is what the report prints after the word, or NULL for a bracket or a dash. */
static int one_break_text(rd_ctx *c, int kind, const char *mark, const char *text)
{
    if (c->adjacent)
        return 0;
    c->adjacent = true;
    return clarus_front_emit_break_text(c->fe, kind, CLARUS_MS_MODEL, mark, text);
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

static int silent_break(rd_ctx *c, const char *text)
{
    (void)text;
    return one_break_text(c, CLARUS_BK_COMMA, NULL, NULL);
}

/* The core s[a..b), cut where a mark stands between letters or digits. */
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
            rc = q - p >= 2 || em ? silent_break(c, dash_text(s, p, q, false, dt)) : 0;
        } else if (ch == B_SHY) {
            rc = 0;
        } else if (ch == '/') {
            rc = named(c->fe, ch);
            c->adjacent = false;
        } else if (is_mark(ch)) {
            rd_group g;

            for (q = p; q < b && is_mark(s[q]); q++)
                ;
            if (q == p + 1 && p > a && q < b && is_alnum(d, s[p - 1]) && is_alnum(d, s[q]) &&
                (ch == '.' || ch == '!' || ch == '?' || ch == ':')) {
                rc = named(c->fe, ch);          /* ala.ma: a mark between letters is read aloud */
                c->adjacent = false;
            } else {
                group_of(s, p, q, &g);
                rc = one_break_text(c, g.kind == G_SEMI ? CLARUS_BK_SEMICOLON : CLARUS_BK_COMMA, g.text, NULL);
            }
        } else if (is_opener(ch) && ch == '(') {
            rc = silent_break(c, "(");
        } else if (is_closer(ch) && ch == ')') {
            if (q < b && is_alnum(d, s[q])) {   /* tight against a following letter: named */
                rc = named(c->fe, ch);
                c->adjacent = false;
            } else if (q < b && is_mark(s[q])) {
                rc = 0;                         /* the mark's break is the one */
            } else {
                rc = silent_break(c, ")");
            }
        } else if (is_opener(ch) || is_closer(ch)) {
            rc = silent_break(c, "[");          /* a square or curly bracket inside a word breaks as a round one */
        } else if (is_dquote(ch)) {
            rc = 0;                             /* a quotation mark inside a word cuts it in two words */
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

/* ---- the one-letter prepositions and nie, merged with the next word ------------------------------ */

static bool core_is(const clarus_langdata *d, const uint8_t *s, uint32_t n, const char *w)
{
    size_t l = strlen(w);

    if (n != l)
        return false;
    for (size_t k = 0; k < l; k++)
        if (lower_of(d, s[k]) != (uint8_t)w[k])
            return false;
    return true;
}

/* Is the token a plain word of letters (with marks only behind it), whose letters are at most `max`? */
static bool word_token(const clarus_langdata *d, const clarus_tok *t, uint8_t *low, size_t cap, uint32_t *m_out)
{
    uint32_t i = 0, m = 0;
    rd_tok r;

    rd_parse(t->s, t->len, &r);
    if (r.lead != 0 || r.cend == r.lead)
        return false;
    for (i = r.lead; i < r.cend; i++) {
        if (!is_letter(d, t->s[i]) || m + 1 >= cap)
            return false;
        low[m++] = lower_of(d, t->s[i]);
    }
    *m_out = m;
    return true;
}

static int read_token(clarus_front *fe, const clarus_tok *tok, unsigned off, const uint8_t *prefix, size_t nprefix);

/* A number written in groups of three digits parted by single spaces (10 000, 1 234 567): how many of the tokens
   after tok are groups of it (their digits are appended to buf, which begins with tok's), and the last of them. A group
   may be followed by marks only if it is the last. 0 if tok is not the first group of such a number. */
static unsigned spaced_groups(const clarus_langdata *d, const clarus_front *fe, const clarus_tok *tok, uint8_t *buf, size_t cap,
                              size_t *nbuf, clarus_tok *last)
{
    unsigned k = 0;
    size_t m = tok->len;
    rd_tok r;

    if (tok->len == 0 || tok->len > 3 || (tok->flags & CLARUS_TK_REPLACED) != 0 || tok->s[0] == '0')
        return 0;
    for (uint32_t i = 0; i < tok->len; i++)
        if (!is_digit(d, tok->s[i]))
            return 0;
    memcpy(buf, tok->s, tok->len);
    for (int i = 1; i <= 4; i++) {
        clarus_tok t;
        uint32_t j;

        if (clarus_front_peek(fe, i, &t) != 1 || t.len < 3 || m + 3 > cap)
            break;
        for (j = 0; j < 3; j++)
            if (!is_digit(d, t.s[j]))
                break;
        if (j < 3 || (t.len > 3 && is_digit(d, t.s[3])))
            break;
        rd_parse(t.s, t.len, &r);
        if (t.len > 3 && r.cend > 3)
            break;                              /* more than marks behind the digits */
        memcpy(buf + m, t.s, 3);
        m += 3;
        k++;
        *last = t;
        if (t.len > 3)
            break;
    }
    *nbuf = m;
    return k;
}

/* Read a one-letter preposition, or "nie" before a monosyllabic word, together with the following token.
   Returns 1 if handled here. */
static int try_merge(clarus_front *fe, const clarus_tok *tok, const rd_tok *r, int *rc_out)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const uint8_t *core = tok->s + r->lead;
    uint32_t n = r->cend - r->lead;
    bool prep = core_is(d, core, n, "w") || core_is(d, core, n, "z");
    bool nie = core_is(d, core, n, "nie");
    clarus_tok nx;
    uint8_t low[64];
    uint32_t m;
    uint8_t pre[8];

    if ((!prep && !nie) || r->lead != 0 || tok->len != r->cend || (tok->flags & CLARUS_TK_REPLACED) != 0)
        return 0;                               /* a comma, a quotation mark or a hyphen prevents it */
    if (clarus_front_peek(fe, 1, &nx) != 1 || nx.len == 0 || (nx.flags & CLARUS_TK_REPLACED) != 0)
        return 0;
    if (prep) {
        if (!is_alnum(d, nx.s[0]) || (!is_digit(d, nx.s[0]) && !(is_letter(d, nx.s[0]))))
            return 0;
    } else {
        if (!word_token(d, &nx, low, sizeof low, &m) || !pl_has_vowel(low, m) ||
            pl_count_syllables(low, m) != 1 || pl_is_weak_word(d, low, m))
            return 0;
    }
    for (uint32_t k = 0; k < n; k++)
        pre[k] = lower_of(d, core[k]);
    if (clarus_front_consume(fe, 1) != 0)
        return 0;
    *rc_out = read_token(fe, &nx, 1, pre, n);
    return 1;
}

/* ---- pl_expand -------------------------------------------------------------------------------- */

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

/* A token that is nothing but brackets, quotation marks and marks alone: silent unless it holds a mark. */
static int read_token(clarus_front *fe, const clarus_tok *tok, unsigned off, const uint8_t *prefix, size_t nprefix)
{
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

    if (tok->len == 0)
        return 0;
    more = !replaced && clarus_front_peek(fe, 1, &nt) == 1;
    memset(&c, 0, sizeof c);
    c.fe = fe;
    c.d = d;
    c.tok = tok;
    c.off = off;
    c.adjacent = !replaced && ((tok->flags & CLARUS_TK_FIRST) != 0 || after_mark(fe));
    if (prefix != NULL && nprefix < sizeof c.prefix) {
        memcpy(c.prefix, prefix, nprefix);
        c.nprefix = (uint32_t)nprefix;
    }
    rd_parse(tok->s, tok->len, &r);

    if (tok->len == 1 && is_squote(tok->s[0]))
        return named(fe, '\'');                 /* a lone apostrophe is named */

    for (uint32_t k = 0; k < r.lead; k++)       /* a bracket breaks, a quotation mark does nothing */
        if (tok->s[k] == '(' && (rc = silent_break(&c, "(")) < 0)
            return rc;

    if (r.cend > r.lead) {
        uint32_t from = r.lead, to = r.cend;
        bool lead_break = false, trail_break = false;
        clarus_tok core;

        {   /* 10 000: the groups of a number written with spaces are one number */
            uint8_t jb[24];
            size_t jn = 0;
            clarus_tok lt;
            unsigned kj = tok->len == r.cend && r.lead == 0 ? spaced_groups(d, fe, tok, jb, sizeof jb, &jn, &lt) : 0;

            if (kj != 0 && clarus_front_consume(fe, kj) == 0) {
                clarus_tok jt;

                memset(&jt, 0, sizeof jt);
                jt.s = jb;
                jt.len = jt.body = (uint32_t)jn;
                jt.flags = tok->flags;
                rc = pl_try_number(fe, &jt, c.nprefix != 0 ? c.prefix : NULL, c.nprefix, off);
                if (rc < 0)
                    return rc;
                c.nprefix = 0;
                c.adjacent = false;
                if (lt.len > 3) {               /* the marks behind the last group */
                    clarus_tok mt = lt;

                    mt.s = lt.s + 3;
                    mt.len = lt.len - 3;
                    mt.body = 0;
                    mt.flags &= ~(unsigned)CLARUS_TK_FIRST;
                    return read_token(fe, &mt, 0, NULL, 0);
                }
                return 0;
            }
        }
        memset(&core, 0, sizeof core);
        core.s = tok->s + r.lead;
        core.len = r.aend - r.lead;
        core.body = r.cend - r.lead;
        core.flags = tok->flags;
        rc = c.nprefix == 0 ? pl_try_unit(fe, &core) : 0;
        if (rc == 0)
            rc = pl_try_abbr(fe, &core, c.nprefix != 0 ? c.prefix : NULL, c.nprefix);
        if (rc == 0)
            rc = pl_try_number(fe, &core, c.nprefix != 0 ? c.prefix : NULL, c.nprefix, off);
        if (rc > 0) {
            c.nprefix = 0;
            c.adjacent = false;
        } else if (rc < 0 && rc != CLARUS_E_NOSYS) {
            return rc;
        } else {
            while (from < to && is_dash(tok->s[from])) {
                lead_break = lead_break || tok->s[from] == B_EMDASH || (from + 1 < to && is_dash(tok->s[from + 1]));
                from++;
            }
            while (to > from && is_dash(tok->s[to - 1])) {
                trail_break = trail_break || tok->s[to - 1] == B_EMDASH || (to - 1 > from && is_dash(tok->s[to - 2]));
                to--;
            }
            if (from == to)                     /* nothing but dashes: spaced, they break */
                rc = silent_break(&c, dash_text(tok->s, r.lead, r.cend, true, tt2));
            else if ((rc = lead_break ? silent_break(&c, dash_text(tok->s, r.lead, from, true, tt2)) : 0) >= 0)
                rc = read_cut(&c, tok->s, from, to, from == r.lead && to == r.cend);
            if (rc < 0)
                return rc;
            if (trail_break && from != to && (rc = silent_break(&c, dash_text(tok->s, to, r.cend, false, tt2))) < 0)
                return rc;
        }
    }
    if (c.nprefix != 0) {                       /* the preposition found nothing to join: it is read as the letter */
        uint8_t l = c.prefix[0];

        c.nprefix = 0;
        if ((rc = spell_letter(&c, l)) < 0)
            return rc;
    }

    group_of(tok->s, r.cend, tok->len, &g);     /* what stands behind the core */
    switch (g.kind) {
    case G_NONE:
        return g.nbracket != 0 ? silent_break(&c, ")") : 0;
    case G_STOP:
    case G_QX:
        if ((nm = tight_pron_marks(tok, &r)) != 0) {
            rc = 0;
            for (uint32_t m = 0; m < nm && rc >= 0; m++)
                rc = named(fe, tok->s[r.cend + m]);
            return rc < 0 ? rc : 0;
        }
        if (replaced)                           /* nobody asks pl_sentence_end about it */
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

int pl_expand(clarus_front *fe, const clarus_tok *tok)
{
    rd_tok r;
    int rc = 0;

    if (tok->len == 0)
        return 0;
    rd_parse(tok->s, tok->len, &r);
    if (r.cend > r.lead && try_merge(fe, tok, &r, &rc))
        return rc;
    return read_token(fe, tok, 0, NULL, 0);
}

/* ---- the name of a character -------------------------------------------------------------------- */

int pl_char_name(clarus_front *fe, uint8_t ch, int mode, clarus_buf *out)
{
    const clarus_langdata *d = clarus_front_data(fe);
    uint8_t l = lower_of(d, ch);

    if (is_letter(d, ch))
        return pl_name_of(d, l, true, out) == 1 ? 0 : CLARUS_E_NOSYS;
    if (is_digit(d, ch))
        return pl_digit_word(d, ch, out) == 1 ? 0 : CLARUS_E_NOSYS;
    if (mode == 1 && ch != '\'')
        return 0;                               /* the spelling mode: marks and symbols are silent */
    return pl_name_of(d, ch, false, out) == 1 ? 0 : CLARUS_E_NOSYS;
}
