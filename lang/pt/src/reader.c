/*
 * lang/pt/src/reader.c -- Brazilian Portuguese tokenizer and sentence boundary detector.
 *
 * . ? ! : end a sentence, semicolon ends a stretch with a shorter pause, and commas/brackets/spaced
 * dashes insert internal breaks; ! or ? before a lowercase word does not end the sentence. Internal
 * hyphens split tokens into separate words, apostrophes inside words are dropped, internal
 * periods/colons/slashes are spoken, and quotes/guillemets make no break or sound. Token normalization
 * delegates numbers and abbreviations/symbols to num.c and abbrev.c.
 */
#include <string.h>

#include "lang/langdata.h"
#include "pack/schema.h"
#include "pt.h"
#include "pt_int.h"

enum { B_ELLIPSIS = 0x85, B_LSQUO = 0x91, B_RSQUO = 0x92, B_LDQUO = 0x93, B_RDQUO = 0x94, B_ENDASH = 0x96,
       B_EMDASH = 0x97, B_LAQUO = 0xAB, B_RAQUO = 0xBB };

bool pt_is_letter(const clarus_langdata *d, uint8_t b)
{
    return d->charset != NULL && d->charset[b].klass == CLARUS_CH_LETTER;
}

bool pt_is_digit(const clarus_langdata *d, uint8_t b)
{
    return d->charset != NULL && d->charset[b].klass == CLARUS_CH_DIGIT;
}

uint8_t pt_lower(const clarus_langdata *d, uint8_t b)
{
    return d->charset != NULL ? d->charset[b].lower : b;
}

static bool is_squote(uint8_t b) { return b == '\'' || b == B_LSQUO || b == B_RSQUO; }

static bool is_dquote(uint8_t b)
{
    return b == '"' || b == B_LDQUO || b == B_RDQUO || b == B_LAQUO || b == B_RAQUO;
}

static bool is_opener(uint8_t b) { return b == '(' || b == '[' || b == '{' || b == '<'; }
static bool is_closer(uint8_t b) { return b == ')' || b == ']' || b == '}' || b == '>'; }
static bool is_dash(uint8_t b) { return b == '-' || b == B_ENDASH || b == B_EMDASH; }
static bool is_mark(uint8_t b)
{
    return b == '.' || b == ',' || b == ';' || b == ':' || b == '!' || b == '?' || b == B_ELLIPSIS;
}

/* The first byte of a token that is not an opener or a quotation mark. */
static int first_significant(const clarus_tok *t)
{
    for (uint32_t i = 0; i < t->len; i++)
        if (!is_opener(t->s[i]) && !is_dquote(t->s[i]) && !is_squote(t->s[i]))
            return t->s[i];
    return 0;
}

/* ---- sentence ends --------------------------------------------------------------------------- */

int pt_sentence_end(clarus_front *fe, const clarus_tok *tok, const clarus_tok *next)
{
    const clarus_langdata *d = clarus_front_data(fe);
    bool stop = false, qx = false, other = false, dots_only = true;
    uint32_t nd = 0;

    for (uint32_t i = tok->body; i < tok->len; i++) {
        uint8_t c = tok->s[i];

        if (c == '.') nd++;
        else if (c == B_ELLIPSIS) nd += 3;
        else if (c == '!' || c == '?') qx = true, dots_only = false;
        else if (c == ':' || c == ';') other = true, dots_only = false;
        else if (c == ',') dots_only = false;
    }
    if (nd == 0 && !qx && !other)
        return CLARUS_SE_NO;
    if (next != NULL && nd == 1 && !qx && !other && pt_abbrev_dotted(fe, tok)) {
        int c = first_significant(next);

        if (c != 0 && (pt_is_digit(d, (uint8_t)c) || (pt_is_letter(d, (uint8_t)c) && pt_lower(d, (uint8_t)c) == (uint8_t)c)))
            return CLARUS_SE_NO;                                   /* a month or a day written short, and the text goes on */
    }
    if (dots_only && nd >= 2 && !qx && !other)
        return CLARUS_SE_NO;                                       /* an ellipsis ends nothing */
    stop = nd != 0 || other || qx;
    if (!stop)
        return CLARUS_SE_NO;
    if (qx && !other && nd == 0) {
        int c;

        if (next == NULL)
            return CLARUS_SE_WAIT;
        c = first_significant(next);
        if (c != 0 && pt_is_letter(d, (uint8_t)c) && pt_lower(d, (uint8_t)c) == (uint8_t)c)
            return CLARUS_SE_NO;                                   /* a lower-case word follows */
        return CLARUS_SE_YES;
    }
    return next != NULL ? CLARUS_SE_YES : CLARUS_SE_WAIT;
}

/* ---- token expansion ------------------------------------------------------------------------- */

int pt_expand(clarus_front *fe, const clarus_tok *tok)
{
    const clarus_langdata *d = clarus_front_data(fe);
    const uint8_t *s = tok->s;
    uint32_t i = 0, j = tok->len, n = tok->len;
    int rc;

    /* a spaced dash (a token of nothing but dashes) is a break of a comma's size */
    if (n > 0) {
        bool dashes = true;

        for (uint32_t k = 0; k < n; k++)
            if (!is_dash(s[k]))
                dashes = false;
        if (dashes) {
            char t[2] = { (char)s[n - 1], 0 };

            return (tok->flags & CLARUS_TK_FIRST) != 0 ? 0 : pt_brk(fe, CLARUS_BK_COMMA, NULL, t);
        }
    }
    if (pt_emoticon(s, 0, n))
        return 0;                                       /* a face in characters says nothing */
    if (n == 1 && (s[0] == '<' || s[0] == '>'))
        return pt_core(fe, tok, 0, 1);                  /* an angle bracket standing alone is the sign */
    /* openers: brackets break, quotation marks do nothing */
    while (i < n && (is_opener(s[i]) || is_dquote(s[i]) || is_squote(s[i]) || s[i] == 0xBF || s[i] == 0xA1)) {
        if (is_opener(s[i]) && (tok->flags & CLARUS_TK_FIRST) == 0) {
            char t[2] = { (char)s[i], 0 };

            if ((rc = pt_brk(fe, CLARUS_BK_COMMA, NULL, t)) != 0)
                return rc;
        }
        i++;
    }
    /* what stands behind the core: marks, closers and quotation marks */
    while (j > i && (is_mark(s[j - 1]) || is_closer(s[j - 1]) || is_dquote(s[j - 1]) ||
                     is_squote(s[j - 1])))
        j--;
    if (i >= j)
        return pt_tail(fe, tok, i);                     /* nothing but marks */
    (void)d;
    if ((rc = pt_address(fe, tok, i, j)) < 0 || (rc == 0 && (rc = pt_fmt_core(fe, tok, i, j)) < 0))
        return rc;
    if (rc > 0)
        return pt_tail(fe, tok, j);
    if ((rc = pt_abbrev(fe, tok, i, j)) < 0)
        return rc;
    if (rc > 0) {
        clarus_tok nx;

        /* the full stop of an abbreviation read with it is taken, unless the text ends there */
        return pt_tail(fe, tok, rc == 2 && clarus_front_peek(fe, 1, &nx) == 1 ? j + 1 : j);
    }
    if ((rc = pt_core(fe, tok, i, j)) != 0)
        return rc;
    return pt_tail(fe, tok, j);
}

