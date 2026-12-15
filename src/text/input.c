/*
 * text/input.c -- input filtering and recoding. Contract: text/input.h.
 *
 * Key behavioural invariants:
 *
 *  - Bytes passed to clarus_input_text are already in the language's own alphabet: the engine
 *    recodes at entry (clarus_recode_in, engine.c put_text) and passes the result. Recoding twice
 *    would corrupt a UTF-8 language, so this file does not repeat that step.
 *  - Runs of spaces are NOT collapsed: unit-close counting counts every space (e.g., two spaces
 *    between one-letter words closes after 330 of them, and LF counts as a space), so the
 *    reader needs uncollapsed white space. Tidying here replaces each byte by its `tidy` value
 *    and nothing more; text/front.c treats a run of white space as one separator and counts every
 *    byte of it.
 *  - An annotation absorbs ONE following space, if present (an item counts as src_len + 1:
 *    utt/ctl.h), so that the space is not counted twice.
 *  - A backquote directly following a backslash is not offered to the annotation lexer (so an
 *    escaped backquote is read literally instead of as an annotation).
 *  - Aside brackets are rewritten only when the opener has nothing word-like before it and
 *    something (not a space) after it, and the first matching closer has something (not a space)
 *    before it and nothing word-like after it. `x[0]`, `<b>bold</b>` and a lone `<` are left
 *    alone.
 *  - During recoding, a code point unmapped in the language's charset becomes a space rather than
 *    truncating to its low eight bits.
 */
#include <stdlib.h>
#include <string.h>

#include "text/annot.h"
#include "text/input.h"

enum { ITEMS_MAX = 1u << 24, TEXT_MAX = 1u << 30, PENDING_CLOSERS = 16 };

struct clarus_input {
    clarus_item  *item;
    void     **own;             /* the payload of item[i], malloc'd, or NULL */
    uint32_t   n, cap, head;
    size_t     first_byte;
    clarus_buf    text;
    clarus_arena *scratch;
};

/* ---- the byte classes ----------------------------------------------------------------------- */

/* Default character-tidying table when a language provides no explicit "charset" mapping. */
static uint8_t default_tidy(uint8_t b)
{
    if (b < 0x20 || b == 0x7F)
        return 0x20;
    if ((b >= 0x81 && b <= 0x84) || (b >= 0x86 && b <= 0x89) || b == 0x8B || (b >= 0x8D && b <= 0x90) ||
        b == 0x9B || (b >= 0x9D && b <= 0x9F))
        return 0x20;
    if (b == 0x91 || b == 0x92)
        return 0x27;
    return b;
}

static uint8_t tidy_of(const clarus_langdata *L, uint8_t b)
{
    return L != NULL && L->charset != NULL ? L->charset[b].tidy : default_tidy(b);
}

/* White space is the space (0x20) and nothing else once a byte is tidied: 0xA0, 0xAD and 0xFF are
   not token separators (e.g. a token containing 0xA0 stays intact for `chars`), though the
   language reads them as spaces. */
static bool is_space(const clarus_langdata *L, uint8_t tidied)
{
    (void)L;
    return tidied == 0x20;
}

static bool is_wordlike(const clarus_langdata *L, uint8_t tidied)
{
    if (L != NULL && L->charset != NULL)
        return L->charset[tidied].klass == CLARUS_CH_LETTER || L->charset[tidied].klass == CLARUS_CH_DIGIT;
    return clarus_is_alpha(tidied) || clarus_is_digit(tidied) || tidied >= 0xC0;
}

/* ---- the stream ----------------------------------------------------------------------------- */

int clarus_input_ready(void) { return 0; }

int clarus_input_create(clarus_input **out)
{
    clarus_input *in;

    if (out == NULL)
        return CLARUS_E_ARG;
    *out = NULL;
    in = calloc(1, sizeof *in);
    if (in == NULL)
        return CLARUS_E_NOMEM;
    if (clarus_arena_create(&in->scratch, 4096, 1u << 20) != 0) {
        free(in);
        return CLARUS_E_NOMEM;
    }
    *out = in;
    return 0;
}

static void free_range(clarus_input *in, uint32_t from, uint32_t to)
{
    for (uint32_t i = from; i < to; i++) {
        free(in->own[i]);
        in->own[i] = NULL;
    }
}

void clarus_input_destroy(clarus_input *in)
{
    if (in == NULL)
        return;
    free_range(in, 0, in->n);
    free(in->item);
    free(in->own);
    clarus_buf_free(&in->text);
    clarus_arena_destroy(in->scratch);
    free(in);
}

static int push(clarus_input *in, const clarus_item *it, const void *payload, size_t plen)
{
    void *copy = NULL;

    if (in->n >= ITEMS_MAX)
        return CLARUS_E_LIMIT;
    if (plen != 0) {
        copy = malloc(plen);
        if (copy == NULL)
            return CLARUS_E_NOMEM;
        memcpy(copy, payload, plen);
    }
    if (in->n == in->cap) {
        uint32_t cap = in->cap == 0 ? 64 : in->cap * 2;
        clarus_item *ni = realloc(in->item, (size_t)cap * sizeof *ni);
        void **no;

        if (ni == NULL) {
            free(copy);
            return CLARUS_E_NOMEM;
        }
        in->item = ni;
        no = realloc(in->own, (size_t)cap * sizeof *no);
        if (no == NULL) {
            free(copy);
            return CLARUS_E_NOMEM;
        }
        in->own = no;
        in->cap = cap;
    }
    in->item[in->n] = *it;
    if (it->is_ctl)
        in->item[in->n].ctl.ptr = copy;
    in->own[in->n] = copy;
    in->n++;
    return 0;
}

static int push_ctl(clarus_input *in, const clarus_ctl *c)
{
    clarus_item it;

    memset(&it, 0, sizeof it);
    it.is_ctl = 1;
    it.ctl = *c;
    if (c->ptr == NULL || c->len == 0) {
        it.ctl.ptr = NULL;
        it.ctl.len = 0;
        return push(in, &it, NULL, 0);
    }
    return push(in, &it, c->ptr, c->len);
}

int clarus_input_ctl(clarus_input *in, const clarus_ctl *c)
{
    if (in == NULL || c == NULL || c->kind >= CLARUS_C_KIND_N)
        return CLARUS_E_ARG;
    return push_ctl(in, c);
}

int clarus_input_text_mode(const clarus_input *in, int consumed_mode)
{
    int mode = consumed_mode;

    if (in == NULL)
        return mode;
    for (uint32_t i = in->head; i < in->n; i++)
        if (in->item[i].is_ctl && in->item[i].ctl.kind == CLARUS_C_TEXT_MODE)
            mode = in->item[i].ctl.value;
    return mode;
}

void clarus_input_drop_language(clarus_input *in)
{
    if (in == NULL || in->n <= in->head)
        return;
    if (in->item[in->n - 1].is_ctl && in->item[in->n - 1].ctl.kind == CLARUS_C_LANGUAGE) {
        free_range(in, in->n - 1, in->n);
        in->n--;
    }
}

const clarus_item *clarus_input_items(const clarus_input *in, size_t *nitem, const uint8_t **text, size_t *first_byte)
{
    if (in == NULL) {
        if (nitem) *nitem = 0;
        if (text) *text = NULL;
        if (first_byte) *first_byte = 0;
        return NULL;
    }
    if (nitem) *nitem = in->n - in->head;
    if (text) *text = in->text.p;
    if (first_byte) *first_byte = in->first_byte;
    return in->item + in->head;
}

bool clarus_input_empty(const clarus_input *in) { return in == NULL || in->head >= in->n; }

void clarus_input_clear(clarus_input *in)
{
    if (in == NULL)
        return;
    free_range(in, 0, in->n);
    in->n = in->head = 0;
    in->first_byte = 0;
    clarus_buf_clear(&in->text);
}

/* Gives back what has been consumed, so that a long text takes bounded memory. */
static void compact(clarus_input *in)
{
    size_t base = 0;
    bool found = false;

    if (in->head == 0)
        return;
    free_range(in, 0, in->head);
    memmove(in->item, in->item + in->head, (size_t)(in->n - in->head) * sizeof *in->item);
    memmove(in->own, in->own + in->head, (size_t)(in->n - in->head) * sizeof *in->own);
    in->n -= in->head;
    in->head = 0;
    for (uint32_t i = 0; i < in->n; i++)
        if (!in->item[i].is_ctl) {
            base = in->item[i].off;
            found = true;
            break;
        }
    if (!found)
        base = in->text.len;
    if (base != 0) {
        memmove(in->text.p, in->text.p + base, in->text.len - base);
        in->text.len -= base;
        in->text.p[in->text.len] = 0;
        for (uint32_t i = 0; i < in->n; i++)
            if (!in->item[i].is_ctl)
                in->item[i].off -= (uint32_t)base;
    }
}

void clarus_input_consume(clarus_input *in, size_t items, size_t bytes)
{
    if (in == NULL)
        return;
    if (items > in->n - in->head)
        items = in->n - in->head;
    in->head += (uint32_t)items;
    in->first_byte = bytes;
    if (in->head >= in->n) {
        clarus_input_clear(in);
        return;
    }
    if (in->head >= 256 && in->head * 2 >= in->n)
        compact(in);
}

/* ---- step by step: text --------------------------------------------------------------------- */

typedef struct fill {
    clarus_input *in;
    bool       raw;
    unsigned   code_set;
    int32_t    run;             /* index of the open text item, or -1 */
} fill;

static int put_byte(fill *f, uint8_t b)
{
    clarus_input *in = f->in;

    if (f->run < 0) {
        clarus_item it;

        memset(&it, 0, sizeof it);
        if (in->text.len >= TEXT_MAX)
            return CLARUS_E_LIMIT;
        it.off = (uint32_t)in->text.len;
        it.flags = f->raw ? CLARUS_IT_RAW : 0;
        it.code_set = (uint16_t)f->code_set;
        if (push(in, &it, NULL, 0) != 0)
            return CLARUS_E_NOMEM;
        f->run = (int32_t)(in->n - 1);
    }
    if (in->text.len >= TEXT_MAX)
        return CLARUS_E_LIMIT;
    if (clarus_buf_putc(&in->text, b) != 0)
        return CLARUS_E_NOMEM;
    in->item[f->run].len++;
    return 0;
}

/* Where the closer of the aside that opens at bytes[i] is, or -1 if it opens none. */
static long aside_closer(const clarus_langdata *L, const uint8_t *bytes, size_t n, size_t i)
{
    uint8_t open = bytes[i], close = open == '[' ? ']' : open == '{' ? '}' : '>';
    uint8_t before = i > 0 ? tidy_of(L, bytes[i - 1]) : 0x20;

    if (is_wordlike(L, before) || i + 1 >= n || is_space(L, tidy_of(L, bytes[i + 1])))
        return -1;
    for (size_t j = i + 2; j < n; j++) {
        if (bytes[j] != close)
            continue;
        if (is_space(L, tidy_of(L, bytes[j - 1])))
            return -1;
        if (j + 1 < n && is_wordlike(L, tidy_of(L, bytes[j + 1])))
            return -1;
        return (long)j;
    }
    return -1;
}

int clarus_input_text(clarus_input *in, const clarus_langdata *L, unsigned code_set, const uint8_t *bytes, size_t n,
                   unsigned flags, int text_mode, size_t *consumed)
{
    fill f;
    clarus_annot_env env;
    size_t i = 0;
    bool prev_space = true;
    int mode = text_mode;
    size_t closer[PENDING_CLOSERS];
    int nclose = 0;
    uint8_t last_tidy = 0x20;
    bool prev_unpaired = false;
    bool conv;
    int rc;

    if (consumed != NULL)
        *consumed = 0;
    if (in == NULL || (bytes == NULL && n != 0) || consumed == NULL)
        return CLARUS_E_ARG;
    if (n == 0)
        return 0;
    conv = L != NULL && L->inv.facts != NULL && L->inv.facts->encoding == CLARUS_ENC_CONVERTER;
    f.in = in;
    f.raw = conv;
    f.code_set = code_set;
    f.run = -1;
    env.lang = L;
    env.real_world_units = (flags & CLARUS_TX_REAL) != 0;

    while (i < n) {
        uint8_t b = bytes[i];

        if (b == '`' && (flags & CLARUS_TX_ANNOT) && !(i > 0 && bytes[i - 1] == '\\')) {
            clarus_ctl c;
            int r;

            clarus_arena_reset(in->scratch);
            memset(&c, 0, sizeof c);
            r = clarus_annot_lex(&env, bytes + i, bytes + n, prev_space, &c, in->scratch);
            if (r < 0)
                return r;
            if (r > 0) {
                f.run = -1;
                if ((rc = push_ctl(in, &c)) != 0)
                    return rc;
                i += (size_t)r;
                prev_space = false;
                prev_unpaired = false;
                last_tidy = '`';
                if (i < n && is_space(L, conv ? bytes[i] : tidy_of(L, bytes[i]))) {
                    last_tidy = 0x20;
                    prev_space = true;
                    i++;
                    in->item[in->n - 1].ctl.space_taken = 1;    /* a space after it went with it */
                }
                if (c.kind == CLARUS_C_TEXT_MODE)
                    mode = c.value;
                if (c.kind == CLARUS_C_LANGUAGE) {
                    *consumed = i;
                    return 0;
                }
                nclose = 0;
                continue;
            }
        }
        if (conv) {
            rc = put_byte(&f, b);
            last_tidy = b == 0x20 || b == '\n' || b == '\r' || b == '\t' ? 0x20 : b;
            prev_space = last_tidy == 0x20;
        } else {
            uint8_t t = tidy_of(L, b);

            /* A line feed directly after an unpaired byte of white space adds nothing to `chars`
               (e.g., `a`, LF, LF, `b` counts one character between the letters; LF, LF, LF counts
               two; space+LF counts one; LF+space counts two). Absorbed here because the tidied text
               can no longer distinguish spaces from line feeds. */
            if (b == 0x0A && prev_unpaired) {
                prev_unpaired = false;
                i++;
                continue;
            }
            prev_unpaired = t == 0x20;
            if (nclose > 0 && closer[0] == i) {
                t = ')';
                memmove(closer, closer + 1, (size_t)(nclose - 1) * sizeof closer[0]);
                nclose--;
            } else if (mode == 0 && (b == '[' || b == '{' || b == '<') && nclose < PENDING_CLOSERS &&
                       !((flags & CLARUS_TX_ANNOT) && b == '[' && i > 0 && bytes[i - 1] == '`')) {
                /* A pronunciation annotation bracket refused by the lexer is not an aside: with
                   annotations enabled it is read out with the preceding backquote. */
                long j = aside_closer(L, bytes, n, i);

                if (j > 0) {
                    int k = nclose;

                    while (k > 0 && closer[k - 1] > (size_t)j) {
                        closer[k] = closer[k - 1];
                        k--;
                    }
                    closer[k] = (size_t)j;
                    nclose++;
                    t = '(';
                }
            }
            rc = put_byte(&f, t);
            last_tidy = t;
            prev_space = is_space(L, tidy_of(L, b));
        }
        if (rc != 0)
            return rc;
        i++;
    }
    *consumed = n;
    {
        clarus_ctl c;

        memset(&c, 0, sizeof c);
        c.kind = CLARUS_C_CHUNK_END;
        c.value = is_space(L, last_tidy) ? 1 : 0;
        if ((rc = push_ctl(in, &c)) != 0)
            return rc;
    }
    return 0;
}

/* ---- recoding ------------------------------------------------------------------------------- */

static int encoding_of(const clarus_langdata *L)
{
    return L != NULL && L->inv.facts != NULL ? L->inv.facts->encoding : CLARUS_ENC_CP1252;
}

/* The length of the sequence at s, with its scalar in *cp; 0 if what stands there is not
   well-formed UTF-8. Overlong spellings and surrogates are accepted; a lead byte of five or more
   bytes, a stray continuation byte and a truncated sequence are rejected. */
static int utf8_at(const uint8_t *s, size_t n, uint32_t *cp)
{
    uint8_t b = s[0];
    int len;
    uint32_t v;

    if (b < 0x80) { *cp = b; return 1; }
    if (b >= 0xC0 && b < 0xE0) { len = 2; v = b & 0x1Fu; }
    else if (b >= 0xE0 && b < 0xF0) { len = 3; v = b & 0x0Fu; }
    else if (b >= 0xF0 && b < 0xF8) { len = 4; v = b & 0x07u; }
    else return 0;
    if ((size_t)len > n)
        return 0;
    for (int k = 1; k < len; k++) {
        if ((s[k] & 0xC0) != 0x80)
            return 0;
        v = (v << 6) | (s[k] & 0x3Fu);
    }
    *cp = v;
    return len;
}

static bool well_formed(const uint8_t *s, size_t n)
{
    for (size_t i = 0; i < n;) {
        uint32_t cp;
        int len = utf8_at(s + i, n - i, &cp);

        if (len == 0)
            return false;
        i += (size_t)len;
    }
    return true;
}

static int byte_of_scalar(const clarus_pk_char *cs, uint32_t cp)
{
    if (cp < 0x80)
        return (int)cp;
    for (int b = 0; b < 256; b++)
        if (cs[b].scalar == cp)
            return b;
    return -1;
}

int clarus_recode_in(const clarus_langdata *L, const uint8_t *s, size_t n, bool utf8, clarus_buf *out)
{
    int enc = encoding_of(L);

    if (out == NULL || (s == NULL && n != 0))
        return CLARUS_E_ARG;
    if (enc == CLARUS_ENC_CONVERTER || L == NULL || L->charset == NULL || !(enc == CLARUS_ENC_UTF8_MAPPED || utf8) ||
        !well_formed(s, n))
        return clarus_buf_append(out, s, n);
    for (size_t i = 0; i < n;) {
        uint32_t cp;
        int len = utf8_at(s + i, n - i, &cp), b;

        b = byte_of_scalar(L->charset, cp);
        if (b < 0)
            b = 0x20;
        if (clarus_buf_putc(out, b) != 0)
            return CLARUS_E_NOMEM;
        i += (size_t)len;
    }
    return 0;
}

/* Each byte as the UTF-8 of its "charset" scalar; a byte with none is itself, or U+FFFD when
   `strict` (so that what comes out is always well-formed UTF-8). */
static int bytes_to_utf8(const clarus_langdata *L, const uint8_t *s, size_t n, bool strict, clarus_buf *out)
{
    for (size_t i = 0; i < n; i++) {
        uint32_t cp = L->charset[s[i]].scalar;
        uint8_t enc[4];
        int len;

        if (s[i] < 0x80)
            cp = s[i];
        else if (cp == 0 && strict)
            cp = 0xFFFD;
        if (s[i] < 0x80 || cp == 0) {
            if (clarus_buf_putc(out, s[i]) != 0)
                return CLARUS_E_NOMEM;
            continue;
        }
        if (cp < 0x800) {
            enc[0] = (uint8_t)(0xC0 | (cp >> 6));
            enc[1] = (uint8_t)(0x80 | (cp & 0x3F));
            len = 2;
        } else if (cp < 0x10000) {
            enc[0] = (uint8_t)(0xE0 | (cp >> 12));
            enc[1] = (uint8_t)(0x80 | ((cp >> 6) & 0x3F));
            enc[2] = (uint8_t)(0x80 | (cp & 0x3F));
            len = 3;
        } else {
            enc[0] = (uint8_t)(0xF0 | (cp >> 18));
            enc[1] = (uint8_t)(0x80 | ((cp >> 12) & 0x3F));
            enc[2] = (uint8_t)(0x80 | ((cp >> 6) & 0x3F));
            enc[3] = (uint8_t)(0x80 | (cp & 0x3F));
            len = 4;
        }
        if (clarus_buf_append(out, enc, (size_t)len) != 0)
            return CLARUS_E_NOMEM;
    }
    return 0;
}

int clarus_recode_out(const clarus_langdata *L, const uint8_t *s, size_t n, clarus_buf *out)
{
    if (out == NULL || (s == NULL && n != 0))
        return CLARUS_E_ARG;
    if (encoding_of(L) != CLARUS_ENC_UTF8_MAPPED || L->charset == NULL)
        return clarus_buf_append(out, s, n);
    return bytes_to_utf8(L, s, n, false, out);
}

int clarus_recode_out_utf8(const clarus_langdata *L, const uint8_t *s, size_t n, clarus_buf *out)
{
    if (out == NULL || (s == NULL && n != 0))
        return CLARUS_E_ARG;
    if (L == NULL || L->charset == NULL || encoding_of(L) == CLARUS_ENC_CONVERTER)
        return clarus_buf_append(out, s, n);
    return bytes_to_utf8(L, s, n, true, out);
}
