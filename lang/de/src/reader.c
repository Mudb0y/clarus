/*
 * lang/de/src/reader.c -- German sentence segmentation and token expansion.
 *
 * Handles sentence boundaries on periods, question marks, exclamation marks, and colons (disambiguating
 * single-letter initials, dotted initialisms, abbreviations, and ordinal periods via sentence-opening
 * capitalized closed-class words), punctuation breaks, abbreviations, numbers (num.c), and mixed
 * alphanumeric/letter/address tokens (token.c).
 */
#include <string.h>

#include "de.h"

/* ---- characters of Windows-1252 ------------------------------------------------------------------- */

bool de_is_upper(int c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7);
}

int de_lower(int c)
{
    if (c >= 'A' && c <= 'Z')
        return c + 32;
    if (c >= 0xC0 && c <= 0xDE && c != 0xD7)
        return c + 32;
    return c;
}

static bool is_letter(int c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= 0xC0 && c != 0xD7 && c != 0xF7);
}

static bool is_digit(int c)
{
    return c >= '0' && c <= '9';
}

/* a mark that opens or closes a quotation */
static bool quote_mark(int c)
{
    return c == '"' || c == '\'' || c == 0x84 || c == 0x93 || c == 0x94 || c == 0x82 || c == 0x91 || c == 0x92 ||
           c == 0xAB || c == 0xBB;
}

/* The small letters of the first word of a token as written, after quotation marks and brackets; *n 0 if
   the token does not begin with a letter. */
static size_t first_word(const clarus_tok *t, uint8_t *out, size_t max)
{
    size_t i = 0, n = 0;

    while (i < t->len && (quote_mark(t->s[i]) || t->s[i] == '(' || t->s[i] == '['))
        i++;
    while (i < t->len && is_letter(t->s[i]) && n < max)
        out[n++] = (uint8_t)de_lower(t->s[i++]);
    return n;
}

static bool first_is_capital(const clarus_tok *t)
{
    size_t i = 0;

    while (i < t->len && (quote_mark(t->s[i]) || t->s[i] == '(' || t->s[i] == '['))
        i++;
    return i < t->len && de_is_upper(t->s[i]);
}

static bool first_is_small(const clarus_tok *t)
{
    size_t i = 0;

    while (i < t->len && (quote_mark(t->s[i]) || t->s[i] == '(' || t->s[i] == '['))
        i++;
    return i < t->len && is_letter(t->s[i]) && !de_is_upper(t->s[i]);
}

/* ---- what ends a sentence ------------------------------------------------------------------------- */

/* Returns true if the token body is a numeric string with optional sign and '.' / ',' separators. */
static bool numeric_body(const clarus_tok *t)
{
    uint32_t i = 0;

    if (t->body == 0)
        return false;
    if (t->s[0] == '-' || t->s[0] == '+')
        i = 1;
    if (i >= t->body)
        return false;
    for (; i < t->body; i++)
        if (!is_digit(t->s[i]) && t->s[i] != '.' && t->s[i] != ',')
            return false;
    return is_digit(t->s[t->body - 1]);
}

/* With the abbreviation dictionary enabled, an entry with a trailing period does not end a sentence. */
static bool abbreviation(const clarus_front *fe, const clarus_tok *t)
{
    uint8_t key[40];
    size_t n = 0, len;

    if (!clarus_front_state(fe)->abbreviations || t->body == 0 || t->body + 1 > sizeof key)
        return false;
    for (uint32_t i = 0; i < t->body; i++)
        key[n++] = t->s[i];
    key[n++] = '.';
    return de_abbreviation(clarus_front_data(fe), key, n, &len) != NULL;
}

/* A single letter, or letters and full stops that are the letters of an initialism. */
static bool initial_body(const clarus_tok *t)
{
    uint32_t letters = 0;

    for (uint32_t i = 0; i < t->body; i++) {
        if (is_letter(t->s[i]))
            letters++;
        else if (t->s[i] != '.')
            return false;
    }
    if (t->body == 0 || letters == 0)
        return false;
    if (letters == 1)
        return true;
    /* a dotted initialism: every letter followed by a stop within the body */
    for (uint32_t i = 0; i < t->body; i++)
        if (is_letter(t->s[i]) && i + 1 < t->body && t->s[i + 1] != '.')
            return false;
    return true;
}

/* Returns true if `next` is a capitalized sentence-opening closed-class word from table/func. */
static bool opener(const clarus_front *fe, const clarus_tok *next)
{
    uint8_t w[32];
    size_t n;

    if (next == NULL || !first_is_capital(next))
        return false;
    n = first_word(next, w, sizeof w);
    return n != 0 && de_is_opener(clarus_front_data(fe), w, n);
}

int de_sentence_end(clarus_front *fe, const clarus_tok *tok, const clarus_tok *next)
{
    const uint8_t *tail = tok->s + tok->body;
    uint32_t tn = tok->len - tok->body;
    uint8_t last;
    bool dots = tn > 0;

    if (tn == 0)
        return CLARUS_SE_NO;
    last = tail[tn - 1];
    for (uint32_t i = 0; i < tn; i++)
        if (tail[i] != '.')
            dots = false;
    if (last == ',' || last == ';')
        return CLARUS_SE_NO;
    if (dots && tn >= 3)
        return CLARUS_SE_NO;                       /* an ellipsis breaks and goes on */
    if (last != '.' && last != '!' && last != '?' && last != ':')
        return CLARUS_SE_NO;
    if (next == NULL)
        return CLARUS_SE_WAIT;
    if (last == ':')
        return CLARUS_SE_YES;
    if (last == '!' || last == '?')
        return first_is_small(next) ? CLARUS_SE_NO : CLARUS_SE_YES;
    if (tn == 1 && (initial_body(tok) || numeric_body(tok) || abbreviation(fe, tok)))
        return opener(fe, next) ? CLARUS_SE_YES : CLARUS_SE_NO;
    return CLARUS_SE_YES;
}

/* The full stop of the token is an ordinal's: a number and a stop that does not end the sentence. */
bool de_ordinal_stop(const clarus_front *fe, const clarus_tok *tok, const clarus_tok *next)
{
    uint32_t tn = tok->len - tok->body;

    return tn == 1 && tok->s[tok->body] == '.' && numeric_body(tok) && next != NULL && !opener(fe, next);
}

/* ---- the marks a token carries ------------------------------------------------------------------- */

int de_marks(clarus_front *fe, const uint8_t *p, uint32_t n)
{
    char m[16];
    bool strong = false, semi = false, dots = n > 0;

    if (n == 0)
        return 0;
    if (n > 15)
        n = 15;
    memcpy(m, p, n);
    m[n] = 0;
    for (uint32_t i = 0; i < n; i++) {
        if (p[i] != '.')
            dots = false;
        if (p[i] == '.' || p[i] == '?' || p[i] == '!' || p[i] == ':')
            strong = true;
        else if (p[i] == ';')
            semi = true;
    }
    return clarus_front_emit_break(fe, dots && n >= 2 ? CLARUS_BK_COMMA : strong ? CLARUS_BK_SENTENCE : semi ? CLARUS_BK_SEMICOLON
                                                                                                    : CLARUS_BK_COMMA,
                                CLARUS_MS_MODEL, m);
}

/* ---- a token ------------------------------------------------------------------------------------- */

/* A dash that stands alone: between two numbers it is named, anywhere else it is a break. */
static int dash_alone(clarus_front *fe, const clarus_tok *tok)
{
    clarus_tok prev, next;
    const uint8_t *pl;
    size_t pn;

    if (clarus_front_peek(fe, -1, &prev) == 1 && clarus_front_peek(fe, 1, &next) == 1 && prev.len > 0 &&
        is_digit(prev.s[prev.len - 1]) && next.len > 0 && is_digit(next.s[0]))
        return de_say_mark_key(fe, "s:bindestrich");
    (void)tok;
    if (clarus_front_prev_word(fe, &pl, &pn) == 0 && pl != NULL)
        return clarus_front_emit_break(fe, CLARUS_BK_COMMA, CLARUS_MS_MODEL, NULL) < 0 ? CLARUS_E_INTERNAL : 0;
    return 0;
}

/* Looks up `c` (with trailing period if present) in table/abbr when abbreviation expansion is enabled. */
static int try_abbreviation(clarus_front *fe, const clarus_tok *tok, const clarus_tok *c, bool *stop_used)
{
    const clarus_text_state *ts = clarus_front_state(fe);
    uint8_t key[40];
    size_t n = 0, len;
    const uint8_t *ex;

    *stop_used = false;
    if (!ts->abbreviations || c->len == 0 || c->len + 1 > sizeof key)
        return 0;
    memcpy(key, c->s, c->len);
    n = c->len;
    if (tok->len > tok->body && tok->s[tok->body] == '.' && c->len == tok->body) {
        key[n++] = '.';
        if ((ex = de_abbreviation(clarus_front_data(fe), key, n, &len)) != NULL) {
            *stop_used = true;
            return clarus_front_emit_text(fe, ex, len, DE_SKIP_DICT) < 0 ? CLARUS_E_INTERNAL : 1;
        }
        n--;
    }
    if ((ex = de_abbreviation(clarus_front_data(fe), key, n, &len)) != NULL)
        return clarus_front_emit_text(fe, ex, len, DE_SKIP_DICT) < 0 ? CLARUS_E_INTERNAL : 1;
    return 0;
}

int de_expand(clarus_front *fe, const clarus_tok *tok)
{
    uint32_t b = 0, e = tok->body;
    const uint8_t *pl, *tail = tok->s + tok->body;
    uint32_t tn = tok->len - tok->body;
    size_t pn;
    bool open_bracket = false, close_bracket = false;
    uint8_t core[256];
    clarus_tok c, nx;
    bool have_next, silent_stop = false, read_ok = false;
    int rc;

    /* a dash alone */
    if (tok->body == 1 && (tok->s[0] == '-' || tok->s[0] == 0x96 || tok->s[0] == 0x97) && tn == 0)
        return dash_alone(fe, tok);
    if (tok->body == 1 && (tok->s[0] == '-' || tok->s[0] == 0x96 || tok->s[0] == 0x97))
        return dash_alone(fe, tok) < 0 ? CLARUS_E_INTERNAL : 0;
    while (b < e && (quote_mark(tok->s[b]) || tok->s[b] == '(' || tok->s[b] == '[')) {
        if (tok->s[b] == '(' || tok->s[b] == '[')
            open_bracket = true;
        b++;
    }
    while (e > b && (quote_mark(tok->s[e - 1]) || tok->s[e - 1] == ')' || tok->s[e - 1] == ']')) {
        if (tok->s[e - 1] == ')' || tok->s[e - 1] == ']')
            close_bracket = true;
        e--;
    }
    if (open_bracket && clarus_front_prev_word(fe, &pl, &pn) == 0 && pl != NULL) {
        rc = clarus_front_emit_break_text(fe, CLARUS_BK_COMMA, CLARUS_MS_MODEL, NULL, "(");
        if (rc < 0)
            return rc;
    }
    if (tok->body > 1 && tok->s[0] == '^' && tn == 0) {
        /* the name of a letter or a digit that the spelling modes made of a character (symbol.c) */
        uint8_t w[DE_MAX_WORD * 2];
        size_t k = 0;

        for (uint32_t i = 0; i < tok->body && k < sizeof w; i++)
            w[k++] = (uint8_t)de_lower(tok->s[i]);
        return clarus_front_emit_word(fe, w, k, CLARUS_EW_LETTER | CLARUS_EW_NO_ROOT) < 0 ? CLARUS_E_INTERNAL : 0;
    }
    have_next = clarus_front_peek(fe, 1, &nx) == 1;
    if (tn == 1 && tail[0] == '.' && b == 0 && e == tok->body && !close_bracket)
        silent_stop = de_sentence_end(fe, tok, have_next ? &nx : NULL) == CLARUS_SE_NO;
    c = *tok;
    c.s = tok->s + b;
    c.len = e - b;
    c.body = e - b;
    if (e > b && c.len < sizeof core) {
        memcpy(core, c.s, c.len);
        c.s = core;
    }
    if (e > b && c.len >= sizeof core)
        return CLARUS_E_NOSYS;
    if (e > b) {
        bool stop_used = false;
        int stopflags = (tn >= 1 && tail[0] == '.' ? 2 : 0) | (silent_stop && numeric_body(tok) ? 1 : 0);

        if (have_next && !silent_stop && tn == 1 && tail[0] == '.')
            stopflags &= ~1;
        rc = try_abbreviation(fe, tok, &c, &stop_used);
        if (rc == 0)
            rc = de_try_number(fe, &c, stopflags);
        if (rc == 0)
            rc = de_try_sign(fe, &c);
        if (rc < 0)
            return rc;
        if (rc > 0) {
            read_ok = true;
            if (stop_used)
                silent_stop = true;
        } else if (de_is_address(c.s, c.len)) {
            rc = de_read_run_as(fe, c.s, c.len, true);
        } else if (de_dotted_initials(c.s, c.len)) {
            rc = de_spell(fe, c.s, c.len);
        } else {
            rc = de_read_run(fe, c.s, c.len);
        }
        if (rc < 0)
            return rc;
        (void)read_ok;
    }
    if (close_bracket) {
        rc = clarus_front_emit_break_text(fe, CLARUS_BK_COMMA, CLARUS_MS_MODEL, NULL, ")");
        if (rc < 0)
            return rc;
    }
    if (silent_stop)
        return 0;
    rc = de_marks(fe, tail, tn);
    return rc < 0 ? rc : 0;
}
