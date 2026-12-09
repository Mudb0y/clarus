/*
 * ssml/ssml_scan.c -- non-validating XML/SSML token scanner.
 *
 * Recognises start, end, and empty-element tags with quoted attributes, character data, XML
 * comments, processing instructions, CDATA sections, and DTD declarations without reading any
 * external DTD.
 *
 * Unclosed or stray syntax behaviour:
 *   - stray "<" or ">" that does not begin valid markup emits as character data;
 *   - an incomplete/unclosed tag emits SSML_TOK_BAD while preserving previously emitted text;
 *   - "</name" lacking ">" emits as character data;
 *   - strict XML entity and comment termination rules apply.
 *
 * Allocates only via ssml_text.
 */
#include <stdlib.h>
#include <string.h>

#include "ssml/ssml_int.h"

/* ---- ssml_text -------------------------------------------------------------------------------- */

void ssml_text_put(ssml_text *t, const void *bytes, size_t n)
{
    if (t->oom || n == 0)
        return;
    if (n > t->cap - t->len) {
        size_t   want = t->cap < 256 ? 256 : t->cap;
        uint8_t *p;
        if (n > SIZE_MAX / 4 - t->len) {
            t->oom = true;
            return;
        }
        while (want - t->len < n)
            want *= 2;
        p = realloc(t->p, want);
        if (p == NULL) {
            t->oom = true;
            return;
        }
        t->p = p;
        t->cap = want;
    }
    memcpy(t->p + t->len, bytes, n);
    t->len += n;
}

void ssml_text_putc(ssml_text *t, int byte)
{
    uint8_t b = (uint8_t)byte;
    ssml_text_put(t, &b, 1);
}

void ssml_text_free(ssml_text *t)
{
    free(t->p);
    t->p = NULL;
    t->len = t->cap = 0;
    t->oom = false;
}

/* ---- characters ------------------------------------------------------------------------------- */

bool ssml_is_space(int c)
{
    return c == ' ' || (c >= '\t' && c <= '\r');
}

bool ssml_ieq(const uint8_t *s, size_t n, const char *word)
{
    size_t i;
    if (strlen(word) != n)
        return false;
    for (i = 0; i < n; i++) {
        int a = s[i], b = (unsigned char)word[i];
        if (clarus_is_upper(a))
            a += 'a' - 'A';
        if (clarus_is_upper(b))
            b += 'a' - 'A';
        if (a != b)
            return false;
    }
    return true;
}

static bool is_cont(const uint8_t *s, size_t n, size_t i)
{
    return i < n && (s[i] & 0xC0) == 0x80;
}

size_t ssml_char_len(const uint8_t *s, size_t n)
{
    uint8_t c = s[0];
    if (c >= 0xC2 && c <= 0xDF)
        return is_cont(s, n, 1) ? 2 : 1;
    if (c >= 0xE0 && c <= 0xEF) {
        if (!is_cont(s, n, 1) || !is_cont(s, n, 2))
            return 1;
        if ((c == 0xE0 && s[1] < 0xA0) || (c == 0xED && s[1] > 0x9F))
            return 1;                   /* an overlong form; a surrogate */
        return 3;
    }
    if (c >= 0xF0 && c <= 0xF4) {
        if (!is_cont(s, n, 1) || !is_cont(s, n, 2) || !is_cont(s, n, 3))
            return 1;
        if ((c == 0xF0 && s[1] < 0x90) || (c == 0xF4 && s[1] > 0x8F))
            return 1;                   /* an overlong form; beyond U+10FFFF */
        return 4;
    }
    return 1;
}

/* White space inside a tag: XML's four. */
static bool tag_space(int c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

/*
 * Name start/continuation characters (bytes >= 0x80 accepted raw; digits and '-' are also
 * tolerated at name start so tokens like "<3" and "<-" are treated consistently as markup).
 */
static bool name_start(int c)
{
    return clarus_is_alpha(c) || clarus_is_digit(c) || c == '_' || c == ':' || c == '-' || c >= 0x80;
}

static bool name_char(int c)
{
    return name_start(c) || c == '.';
}

/* ---- references ------------------------------------------------------------------------------- */

static size_t utf8_put(uint32_t cp, uint8_t *out)
{
    if (cp < 0x80) {
        out[0] = (uint8_t)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (uint8_t)(0xC0 | (cp >> 6));
        out[1] = (uint8_t)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (uint8_t)(0xE0 | (cp >> 12));
        out[1] = (uint8_t)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (uint8_t)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (uint8_t)(0xF0 | (cp >> 18));
    out[1] = (uint8_t)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (uint8_t)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (uint8_t)(0x80 | (cp & 0x3F));
    return 4;
}

/* The scalar value the digits of a numeric reference give, or 0 for digits that give none:
   nothing at all, a capital X, a stray letter, nought, a surrogate, anything past U+10FFFF. */
static uint32_t scalar_of(const uint8_t *s, size_t n)
{
    uint32_t v = 0, base = 10;
    size_t   i = 0;
    if (n > 0 && s[0] == 'x') {
        base = 16;
        i = 1;
    }
    if (i == n)
        return 0;
    for (; i < n; i++) {
        uint32_t d;
        if (clarus_is_digit(s[i]))
            d = (uint32_t)(s[i] - '0');
        else if (base == 16 && s[i] >= 'a' && s[i] <= 'f')
            d = (uint32_t)(s[i] - 'a') + 10;
        else if (base == 16 && s[i] >= 'A' && s[i] <= 'F')
            d = (uint32_t)(s[i] - 'A') + 10;
        else
            return 0;
        v = v * base + d;
        if (v > 0x10FFFF)
            return 0;
    }
    if (v >= 0xD800 && v <= 0xDFFF)
        return 0;
    return v;
}

/*
 * A reference at s[0] == '&': how many bytes it takes, with what it stands for in buf[0..*len);
 * or 0 if this "&" is ordinary text. A numeric reference is "&#", letters and digits, and ";": one
 * whose digits name no scalar value takes its bytes and stands for nothing (A3.3: "drops an invalid
 * one"), and one that never reaches its semicolon is not a reference at all.
 */
static size_t reference(const uint8_t *s, size_t n, uint8_t *buf, size_t *len)
{
    static const struct { const char *text; uint8_t ch; } named[] = {
        { "&amp;", '&' }, { "&lt;", '<' }, { "&gt;", '>' }, { "&apos;", '\'' }, { "&quot;", '"' }
    };
    size_t i, k;
    for (i = 0; i < CLARUS_COUNT(named); i++) {
        size_t m = strlen(named[i].text);
        if (n >= m && memcmp(s, named[i].text, m) == 0) {
            buf[0] = named[i].ch;
            *len = 1;
            return m;
        }
    }
    if (n < 3 || s[1] != '#')
        return 0;
    for (k = 2; k < n && (clarus_is_alpha(s[k]) || clarus_is_digit(s[k])); k++)
        ;
    if (k >= n || s[k] != ';')
        return 0;
    {
        uint32_t cp = scalar_of(s + 2, k - 2);
        *len = cp != 0 ? utf8_put(cp, buf) : 0;
    }
    return k + 1;
}

void ssml_decode(const uint8_t *raw, size_t n, ssml_text *out)
{
    size_t i = 0, from = 0;
    while (i < n) {
        uint8_t buf[4];
        size_t  len = 0, used;
        if (raw[i] != '&' || (used = reference(raw + i, n - i, buf, &len)) == 0) {
            i++;
            continue;
        }
        ssml_text_put(out, raw + from, i - from);
        ssml_text_put(out, buf, len);
        i += used;
        from = i;
    }
    ssml_text_put(out, raw + from, n - from);
}

/* ---- markup ----------------------------------------------------------------------------------- */

typedef enum { M_NONE, M_BANG, M_PI, M_START, M_END } markup;

/* What the "<" at d[i] begins, going by the one or two bytes after it. */
static markup markup_at(const uint8_t *d, size_t n, size_t i)
{
    if (i + 1 >= n)
        return M_NONE;
    if (d[i + 1] == '!')
        return M_BANG;
    if (d[i + 1] == '?')
        return M_PI;
    if (d[i + 1] == '/')
        return i + 2 < n && name_start(d[i + 2]) ? M_END : M_NONE;
    return name_start(d[i + 1]) ? M_START : M_NONE;
}

/* The first occurrence of pat in d[from..n), or n. */
static size_t find(const uint8_t *d, size_t n, size_t from, const char *pat)
{
    size_t m = strlen(pat), i;
    for (i = from; i + m <= n; i++)
        if (d[i] == (uint8_t)pat[0] && memcmp(d + i, pat, m) == 0)
            return i;
    return n;
}

static bool starts(const uint8_t *d, size_t n, size_t i, const char *pat)
{
    size_t m = strlen(pat);
    return i + m <= n && memcmp(d + i, pat, m) == 0;
}

/* "<!" at d[i]: a comment, a CDATA section, a document type declaration, or anything else that
   begins so, which ends at its first ">". Returns the kind; *end is where the next piece begins. */
static ssml_tok_kind scan_bang(const uint8_t *d, size_t n, size_t i, ssml_tok *t, size_t *end)
{
    size_t k;
    if (starts(d, n, i, "<!--")) {
        k = find(d, n, i + 4, "-->");
        if (k == n)
            return SSML_TOK_BAD;
        *end = k + 3;
        return SSML_TOK_NOTHING;
    }
    if (starts(d, n, i, "<![CDATA[")) {
        k = find(d, n, i + 9, "]]>");
        if (k == n)
            return SSML_TOK_BAD;
        *end = k + 3;
        if (k == i + 9)
            return SSML_TOK_NOTHING;        /* a piece of character data is never empty */
        t->a = i + 9;
        t->b = k;
        return SSML_TOK_CDATA;
    }
    if (i + 9 <= n && ssml_ieq(d + i, 9, "<!doctype")) {
        /* To the ">" that closes it: not one inside a quoted literal, the internal subset or a
           comment in the subset. */
        int quote = 0, depth = 0;
        for (k = i + 9; k < n; k++) {
            int c = d[k];
            if (quote != 0) {
                if (c == quote)
                    quote = 0;
            } else if (c == '"' || c == '\'') {
                quote = c;
            } else if (c == '[') {
                depth++;
            } else if (c == ']') {
                if (depth > 0)
                    depth--;
            } else if (c == '<' && starts(d, n, k, "<!--")) {
                k = find(d, n, k + 4, "-->");
                if (k == n)
                    return SSML_TOK_BAD;
                k += 2;
            } else if (c == '>' && depth == 0) {
                *end = k + 1;
                return SSML_TOK_NOTHING;
            }
        }
        return SSML_TOK_BAD;
    }
    for (k = i + 2; k < n; k++)
        if (d[k] == '>') {
            *end = k + 1;
            return SSML_TOK_NOTHING;
        }
    return SSML_TOK_BAD;
}

/*
 * One attribute at d[*k], after the white space before it: name, "=", a quoted value, with white
 * space allowed on both sides of the "=". True, with the name in [*na, *nb) and the value in
 * [*va, *vb), and *k after the closing quote; false if what stands there is no attribute.
 */
static bool scan_attr(const uint8_t *d, size_t n, size_t *k, size_t *na, size_t *nb, size_t *va, size_t *vb)
{
    size_t i = *k;
    int    quote;
    if (i >= n || !name_start(d[i]))
        return false;
    *na = i;
    while (i < n && name_char(d[i]))
        i++;
    *nb = i;
    while (i < n && tag_space(d[i]))
        i++;
    if (i >= n || d[i] != '=')
        return false;
    i++;
    while (i < n && tag_space(d[i]))
        i++;
    if (i >= n || (d[i] != '"' && d[i] != '\''))
        return false;
    quote = d[i++];
    *va = i;
    while (i < n && d[i] != quote)
        i++;
    if (i >= n)
        return false;
    *vb = i;
    *k = i + 1;
    return true;
}

/* "<" and a name at d[i]: a start tag or an empty-element tag, or something that cannot be
   finished. */
static ssml_tok_kind scan_start(const uint8_t *d, size_t n, size_t i, ssml_tok *t, size_t *end)
{
    size_t k = i + 1;
    while (k < n && name_char(d[k]))
        k++;
    t->a = i + 1;
    t->b = k;
    t->attrs = k;
    for (;;) {
        size_t na, nb, va, vb, before = k;
        while (k < n && tag_space(d[k]))
            k++;
        if (k >= n)
            return SSML_TOK_BAD;
        if (d[k] == '>' || (d[k] == '/' && k + 1 < n && d[k + 1] == '>')) {
            t->attrs_end = k;
            t->empty = d[k] == '/';
            *end = k + (t->empty ? 2 : 1);
            return SSML_TOK_START;
        }
        /* An attribute needs white space before it, and has to be one. */
        if (k == before || !scan_attr(d, n, &k, &na, &nb, &va, &vb))
            return SSML_TOK_BAD;
    }
}

/* "</" and a name at d[i]: an end tag if ">" follows the name, with or without white space
   between; otherwise not markup at all. */
static bool scan_end(const uint8_t *d, size_t n, size_t i, ssml_tok *t, size_t *end)
{
    size_t k = i + 2;
    while (k < n && name_char(d[k]))
        k++;
    t->a = i + 2;
    t->b = k;
    while (k < n && tag_space(d[k]))
        k++;
    if (k >= n || d[k] != '>')
        return false;
    *end = k + 1;
    return true;
}

void ssml_scan_next(ssml_scan *s, ssml_tok *t)
{
    const uint8_t *d = s->doc;
    size_t n = s->n, i = s->pos, j;

    memset(t, 0, sizeof *t);
    if (i >= n) {
        t->kind = SSML_TOK_EOF;
        return;
    }
    j = i;
    if (d[i] == '<') {
        size_t end = i;
        switch (markup_at(d, n, i)) {
        case M_BANG:
            t->kind = scan_bang(d, n, i, t, &end);
            break;
        case M_PI:
            /* To the first "?>", which may be the "?" of "<?" itself: "<?>" is skipped, as the
               reference skips it. */
            end = find(d, n, i + 1, "?>");
            t->kind = end == n ? SSML_TOK_BAD : SSML_TOK_NOTHING;
            end += 2;
            break;
        case M_START:
            t->kind = scan_start(d, n, i, t, &end);
            break;
        case M_END:
            t->kind = scan_end(d, n, i, t, &end) ? SSML_TOK_END : SSML_TOK_TEXT;
            break;
        case M_NONE:
            t->kind = SSML_TOK_TEXT;
            break;
        }
        if (t->kind == SSML_TOK_BAD)
            return;                     /* and stays here: the document is read no further */
        if (t->kind != SSML_TOK_TEXT) {
            s->pos = end;
            return;
        }
        j = i + 1;                      /* this "<" is character data */
    }
    /*
     * Character data up to the next markup "<". A "</name..." sequence splits the token even when
     * it ends up treated as text, preserving per-chunk say-as boundaries.
     */
    while (j < n && !(d[j] == '<' && markup_at(d, n, j) != M_NONE))
        j++;
    t->kind = SSML_TOK_TEXT;
    t->a = i;
    t->b = j;
    s->pos = j;
}

bool ssml_attr_find(const ssml_scan *s, const ssml_tok *t, const char *name, size_t *va, size_t *vb)
{
    const uint8_t *d = s->doc;
    size_t k = t->attrs, n = t->attrs_end;

    for (;;) {
        size_t na, nb, a, b;
        while (k < n && tag_space(d[k]))
            k++;
        if (!scan_attr(d, n, &k, &na, &nb, &a, &b))
            return false;
        if (ssml_ieq(d + na, nb - na, name)) {      /* the first of two is the one used (A4) */
            *va = a;
            *vb = b;
            return true;
        }
    }
}
