/*
 * text/dict_format.h -- the dictionary file format, and the layout of a carried dictionary.
 *
 * Two parts shared between the runtime loader and tools/datac/kind_dict.c as static inline
 * helpers depending only on base/, pack/schema.h, and text/dict.h:
 *
 *   - dictionary line parsing (splitting lines, trimming keys/translations, character checks),
 *     used identically by dict_file.c and tools/datac/kind_dict.c so carried and caller
 *     dictionaries share one parser;
 *   - binary layout and search for packed "dict/main", "dict/root", and "dict/abbv" sections.
 *
 * Parsing rules:
 *
 *   lines     Lines end at LF or after 703 bytes (excess continues as the next line). NUL bytes
 *             truncate the rest of their line; EOF without trailing LF is accepted; an initial
 *             UTF-8 BOM is skipped.
 *   the key   Leading whitespace (including tabs) is skipped; the key runs up to the first tab
 *             with trailing spaces trimmed. Empty lines or lines without a tab are ignored.
 *   the translation
 *             Tabs and spaces after the separator tab are skipped. Lines ending before any content
 *             (or truncated there) are ignored. Within the translation, whitespace bytes collapse
 *             to space and trailing spaces are trimmed; an all-whitespace translation preserves one
 *             space to silence the word.
 *   characters
 *             Every character of the key and translation must carry CLARUS_CHF_DICT_OK in the
 *             language charset (decoded UTF-8 validated for UTF-8 languages).
 *   lengths   Keys truncate to 128 bytes and translations to 512 bytes (respecting UTF-8
 *             boundaries), then trailing spaces are trimmed again.
 *
 * Layer 4. Includes base, pack/schema.h and text/dict.h (for the limits) only.
 */
#ifndef CLARUS_DICT_FORMAT_H
#define CLARUS_DICT_FORMAT_H

#include <string.h>

#include "base/base.h"
#include "pack/schema.h"
#include "text/dict.h"

/* ---- characters ---------------------------------------------------------------------------- */

/* The white space of the format: space, tab, line feed, vertical tab, form feed, carriage return.
   Nothing above 0x7F is white space, whatever the language (a no-break space stays in a key). */
static inline bool clarus_dictfmt_ws(int c)
{
    return c == 0x20 || (c >= 0x09 && c <= 0x0D);
}

/* The length, 1 to 4, of the well-formed UTF-8 sequence at s[0..n), with its scalar value in
   *scalar; 0 if there is none there (a stray or missing continuation byte, an overlong form, a
   surrogate, a value above U+10FFFF). */
static inline int clarus_dictfmt_utf8(const uint8_t *s, size_t n, uint32_t *scalar)
{
    uint32_t c, min;
    int len;

    if (n == 0)
        return 0;
    c = s[0];
    if (c < 0x80) {
        *scalar = c;
        return 1;
    }
    if (c >= 0xC2 && c <= 0xDF)      { len = 2; c &= 0x1F; min = 0x80; }
    else if (c >= 0xE0 && c <= 0xEF) { len = 3; c &= 0x0F; min = 0x800; }
    else if (c >= 0xF0 && c <= 0xF4) { len = 4; c &= 0x07; min = 0x10000; }
    else
        return 0;
    if (n < (size_t)len)
        return 0;
    for (int i = 1; i < len; i++) {
        if ((s[i] & 0xC0) != 0x80)
            return 0;
        c = (c << 6) | (s[i] & 0x3Fu);
    }
    if (c < min || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF))
        return 0;
    *scalar = c;
    return len;
}

/* The byte of the alphabet that stands for a Unicode scalar value and may appear in a
   dictionary, or -1 if the alphabet has none. */
static inline int clarus_dictfmt_byte_of(const clarus_pk_char *charset, uint32_t scalar)
{
    if (scalar == 0)
        return -1;
    if (scalar < 256 && charset[scalar].scalar == scalar && (charset[scalar].flags & CLARUS_CHF_DICT_OK))
        return (int)scalar;
    for (int b = 0; b < 256; b++)
        if (charset[b].scalar == scalar && (charset[b].flags & CLARUS_CHF_DICT_OK))
            return b;
    return -1;
}

/* True if every character of s[0..n) may appear in a dictionary of a language with this alphabet
   and this published encoding (clarus_encoding). With no alphabet nothing is refused. */
static inline bool clarus_dictfmt_chars_ok(const clarus_pk_char *charset, int encoding,
                                        const uint8_t *s, size_t n)
{
    if (charset == NULL)
        return true;
    if (encoding == CLARUS_ENC_UTF8_MAPPED) {
        size_t i = 0;
        while (i < n) {
            uint32_t scalar;
            int len = clarus_dictfmt_utf8(s + i, n - i, &scalar);
            if (len == 0 || clarus_dictfmt_byte_of(charset, scalar) < 0)
                return false;
            i += (size_t)len;
        }
        return true;
    }
    for (size_t i = 0; i < n; i++)
        if (!(charset[s[i]].flags & CLARUS_CHF_DICT_OK))
            return false;
    return true;
}

/* How many of the n bytes at s a stored string keeps when its limit is max: max of them, or for
   a UTF-8 language as many whole characters as fit in max. */
static inline size_t clarus_dictfmt_cut(int encoding, const uint8_t *s, size_t n, size_t max)
{
    if (n <= max)
        return n;
    n = max;
    if (encoding == CLARUS_ENC_UTF8_MAPPED)
        for (int back = 0; back < 3 && n > 0 && (s[n] & 0xC0) == 0x80; back++)
            n--;
    return n;
}

/* ---- one line ------------------------------------------------------------------------------ */

enum { CLARUS_DICTFMT_LINE_MAX = 703 };

typedef enum clarus_dictfmt_verdict {
    CLARUS_DL_ENTRY = 0,       /* the line is an entry                                              */
    CLARUS_DL_BLANK,           /* empty, or white space only                                        */
    CLARUS_DL_NO_TAB,          /* no tab after the key, so no translation                           */
    CLARUS_DL_NO_TEXT,         /* the line stops after the tab, with not even a line feed behind it */
    CLARUS_DL_BAD_CHAR         /* a character the language does not allow in a dictionary           */
} clarus_dictfmt_verdict;

typedef struct clarus_dictfmt_entry {
    uint8_t key[CLARUS_DICT_KEY_MAX];
    uint8_t tr[CLARUS_DICT_TR_MAX];
    size_t  kn, tn;
    bool    key_cut, tr_cut;    /* the limit cut it: a caller's loader does not mind, the data
                                   compiler refuses the line */
} clarus_dictfmt_entry;

/* Reads one line, line[0..n): a line as the reader below hands it over, with its line feed if it
   had one, and at most CLARUS_DICTFMT_LINE_MAX bytes (more are not looked at). Fills *e when the
   answer is CLARUS_DL_ENTRY. charset may be NULL: no line is then refused for its characters. */
static inline clarus_dictfmt_verdict clarus_dictfmt_parse(const uint8_t *line, size_t n,
                                                    const clarus_pk_char *charset, int encoding,
                                                    clarus_dictfmt_entry *e)
{
    uint8_t text[CLARUS_DICTFMT_LINE_MAX];
    size_t  i = 0, key, kn, tn;

    if (n > CLARUS_DICTFMT_LINE_MAX)
        n = CLARUS_DICTFMT_LINE_MAX;
    while (i < n && clarus_dictfmt_ws(line[i]))
        i++;
    if (i == n)
        return CLARUS_DL_BLANK;
    key = i;
    while (i < n && line[i] != '\t')
        i++;
    if (i == n)
        return CLARUS_DL_NO_TAB;
    kn = i - key;
    while (kn > 0 && line[key + kn - 1] == ' ')
        kn--;
    i++;
    while (i < n && (line[i] == '\t' || line[i] == ' '))
        i++;
    if (i == n)
        return CLARUS_DL_NO_TEXT;
    tn = n - i;
    for (size_t k = 0; k < tn; k++)
        text[k] = clarus_dictfmt_ws(line[i + k]) ? (uint8_t)' ' : line[i + k];
    while (tn > 0 && text[tn - 1] == ' ')
        tn--;

    if (!clarus_dictfmt_chars_ok(charset, encoding, line + key, kn) ||
        !clarus_dictfmt_chars_ok(charset, encoding, text, tn))
        return CLARUS_DL_BAD_CHAR;

    e->kn = clarus_dictfmt_cut(encoding, line + key, kn, CLARUS_DICT_KEY_MAX);
    e->key_cut = e->kn != kn;
    while (e->kn > 0 && line[key + e->kn - 1] == ' ')
        e->kn--;
    memcpy(e->key, line + key, e->kn);

    e->tn = clarus_dictfmt_cut(encoding, text, tn, CLARUS_DICT_TR_MAX);
    e->tr_cut = e->tn != tn;
    while (e->tn > 0 && text[e->tn - 1] == ' ')
        e->tn--;
    if (e->tn == 0)
        text[e->tn++] = ' ';
    memcpy(e->tr, text, e->tn);
    return CLARUS_DL_ENTRY;
}

/* ---- a file, as a stream of lines ---------------------------------------------------------- */

enum {                              /* what a line the reader hands over was ended by */
    CLARUS_DLF_CUT = 1u << 0,          /* the 703-byte limit: its line goes on in the next one    */
    CLARUS_DLF_NUL = 1u << 1,          /* a zero byte hid the rest of it                          */
    CLARUS_DLF_EOF = 1u << 2           /* the end of the file, with no line feed                  */
};

/* Called once for every line, in order: line[0..n) is what a reader of the format sees of it
   (the bytes before a zero byte; the line feed if that is among them). A value other than 0
   stops the reading and is what the feeding call returns. */
typedef int (*clarus_dictfmt_line_fn)(void *ctx, const uint8_t *line, size_t n, unsigned flags);

typedef struct clarus_dictfmt_reader {
    uint8_t line[CLARUS_DICTFMT_LINE_MAX];
    size_t  n;              /* bytes of the line in hand                                 */
    size_t  visible;        /* how many of them stand before its first zero byte         */
    bool    nul;
    uint8_t mark;           /* bytes of a byte order mark held back; 3 once the start of
                               the file is behind us                                     */
} clarus_dictfmt_reader;

static inline void clarus_dictfmt_reader_init(clarus_dictfmt_reader *r)
{
    r->n = r->visible = 0;
    r->nul = false;
    r->mark = 0;
}

static inline int clarus_dictfmt_reader_emit(clarus_dictfmt_reader *r, unsigned flags,
                                          clarus_dictfmt_line_fn fn, void *ctx)
{
    size_t n = r->nul ? r->visible : r->n;
    if (r->nul)
        flags |= CLARUS_DLF_NUL;
    r->n = r->visible = 0;
    r->nul = false;
    return fn(ctx, r->line, n, flags);
}

static inline int clarus_dictfmt_reader_put(clarus_dictfmt_reader *r, uint8_t byte,
                                         clarus_dictfmt_line_fn fn, void *ctx)
{
    if (byte == 0 && !r->nul) {
        r->nul = true;
        r->visible = r->n;
    }
    r->line[r->n++] = byte;
    if (byte == '\n')
        return clarus_dictfmt_reader_emit(r, 0, fn, ctx);
    if (r->n == CLARUS_DICTFMT_LINE_MAX)
        return clarus_dictfmt_reader_emit(r, CLARUS_DLF_CUT, fn, ctx);
    return 0;
}

/* The next n bytes of the file, in pieces of any size. */
static inline int clarus_dictfmt_reader_feed(clarus_dictfmt_reader *r, const uint8_t *bytes, size_t n,
                                          clarus_dictfmt_line_fn fn, void *ctx)
{
    static const uint8_t bom[3] = { 0xEF, 0xBB, 0xBF };
    int rc;

    for (size_t i = 0; i < n; i++) {
        if (r->mark < 3) {
            if (bytes[i] == bom[r->mark]) {
                r->mark++;                  /* held back; dropped if the mark completes */
                continue;
            }
            for (uint8_t k = 0, held = r->mark; k < held; k++) {
                r->mark = 3;
                if ((rc = clarus_dictfmt_reader_put(r, bom[k], fn, ctx)) != 0)
                    return rc;
            }
            r->mark = 3;
        }
        if ((rc = clarus_dictfmt_reader_put(r, bytes[i], fn, ctx)) != 0)
            return rc;
    }
    return 0;
}

/* The end of the file: hands over a last line that had no line feed. */
static inline int clarus_dictfmt_reader_end(clarus_dictfmt_reader *r, clarus_dictfmt_line_fn fn, void *ctx)
{
    static const uint8_t bom[3] = { 0xEF, 0xBB, 0xBF };
    int rc;

    if (r->mark < 3) {                      /* the file was one or two bytes of a mark */
        uint8_t held = r->mark;
        r->mark = 3;
        for (uint8_t k = 0; k < held; k++)
            if ((rc = clarus_dictfmt_reader_put(r, bom[k], fn, ctx)) != 0)
                return rc;
    }
    if (r->n == 0)
        return 0;
    return clarus_dictfmt_reader_emit(r, CLARUS_DLF_EOF, fn, ctx);
}

/* ---- the carried dictionary: a pack's "dict/<volume>" section ------------------------------ */

/*
 * One section per volume the language carries anything in, all multi-byte numbers little-endian:
 *
 *   uint32 count        entries (also the directory entry's count)
 *   uint32 pool_size    bytes of the string pool
 *   count times:        uint32 key_off, uint32 tr_off (into the pool), uint16 key_len, uint16 tr_len
 *   pool                the keys and translations, in the language's own alphabet
 *
 * Entries are sorted by key, byte for byte, a key that is the beginning of another first, and no
 * key occurs twice: a lookup is a binary search. A key is 1 to CLARUS_DICT_KEY_MAX bytes and a
 * translation 1 to CLARUS_DICT_TR_MAX. The directory entry's `schema` is CLARUS_PK_DICT_LAYOUT.
 */
#define CLARUS_PK_DICT_LAYOUT 1u
enum { CLARUS_PK_DICT_HEAD = 8, CLARUS_PK_DICT_ENTRY = 12 };

static inline const char *clarus_cdict_section_name(int volume)
{
    switch (volume) {
    case CLARUS_DICT_MAIN: return "dict/main";
    case CLARUS_DICT_ROOT: return "dict/root";
    case CLARUS_DICT_ABBV: return "dict/abbv";
    default:            return NULL;
    }
}

static inline uint32_t clarus_cdict_rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline uint32_t clarus_cdict_rd16(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

/* Keys in the section's order: negative, 0 or positive as a sorts before, equals or follows b. */
static inline int clarus_cdict_key_cmp(const uint8_t *a, size_t an, const uint8_t *b, size_t bn)
{
    int c = memcmp(a, b, an < bn ? an : bn);
    if (c != 0)
        return c;
    return an < bn ? -1 : an > bn ? 1 : 0;
}

/* The frame of a section: its entry table and its pool. 0, or CLARUS_E_DATA if the section is too
   small for what its head says. */
static inline int clarus_cdict_frame(const uint8_t *sec, size_t size, uint32_t *count,
                                  const uint8_t **pool, uint32_t *pool_size)
{
    uint64_t need;

    if (sec == NULL || size < CLARUS_PK_DICT_HEAD)
        return CLARUS_E_DATA;
    *count = clarus_cdict_rd32(sec);
    *pool_size = clarus_cdict_rd32(sec + 4);
    need = CLARUS_PK_DICT_HEAD + (uint64_t)*count * CLARUS_PK_DICT_ENTRY + *pool_size;
    if (need > size)
        return CLARUS_E_DATA;
    *pool = sec + CLARUS_PK_DICT_HEAD + (size_t)*count * CLARUS_PK_DICT_ENTRY;
    return 0;
}

/* Entry i of a framed section. 0, or CLARUS_E_DATA if it points outside the pool or has a length
   the format does not allow. */
static inline int clarus_cdict_entry(const uint8_t *sec, const uint8_t *pool, uint32_t pool_size,
                                  uint32_t i, const uint8_t **key, size_t *kn,
                                  const uint8_t **tr, size_t *tn)
{
    const uint8_t *e = sec + CLARUS_PK_DICT_HEAD + (size_t)i * CLARUS_PK_DICT_ENTRY;
    uint32_t ko = clarus_cdict_rd32(e), to = clarus_cdict_rd32(e + 4);
    uint32_t kl = clarus_cdict_rd16(e + 8), tl = clarus_cdict_rd16(e + 10);

    if (kl == 0 || kl > CLARUS_DICT_KEY_MAX || tl == 0 || tl > CLARUS_DICT_TR_MAX ||
        ko > pool_size || kl > pool_size - ko || to > pool_size || tl > pool_size - to)
        return CLARUS_E_DATA;
    *key = pool + ko; *kn = kl;
    *tr = pool + to;  *tn = tl;
    return 0;
}

/* Looks key[0..kn) up in a section of `size` bytes. 1 with the translation (a pointer into the
   section) in *tr and *tn; 0 if the key is not there; CLARUS_E_DATA if what the search touched is
   not a section. It never reads outside sec[0..size). */
static inline int clarus_cdict_find(const uint8_t *sec, size_t size, const uint8_t *key, size_t kn,
                                 const uint8_t **tr, size_t *tn)
{
    const uint8_t *pool, *k, *t;
    uint32_t count, pool_size, lo = 0, hi;
    size_t   n, m;

    if (clarus_cdict_frame(sec, size, &count, &pool, &pool_size) != 0)
        return CLARUS_E_DATA;
    hi = count;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        int c;
        if (clarus_cdict_entry(sec, pool, pool_size, mid, &k, &n, &t, &m) != 0)
            return CLARUS_E_DATA;
        c = clarus_cdict_key_cmp(k, n, key, kn);
        if (c == 0) {
            *tr = t; *tn = m;
            return 1;
        }
        if (c < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    return 0;
}

/* Checks a whole section: its frame, every entry, the order and that no key occurs twice.
   0 or CLARUS_E_DATA. The data compiler runs it on what it wrote; clarus_cdict_check on what a pack
   holds. */
static inline int clarus_cdict_validate(const uint8_t *sec, size_t size)
{
    const uint8_t *pool, *k, *t, *pk = NULL;
    uint32_t count, pool_size;
    size_t   n, m, pn = 0;

    if (clarus_cdict_frame(sec, size, &count, &pool, &pool_size) != 0)
        return CLARUS_E_DATA;
    for (uint32_t i = 0; i < count; i++) {
        if (clarus_cdict_entry(sec, pool, pool_size, i, &k, &n, &t, &m) != 0)
            return CLARUS_E_DATA;
        if (pk != NULL && clarus_cdict_key_cmp(pk, pn, k, n) >= 0)
            return CLARUS_E_DATA;
        pk = k; pn = n;
    }
    return 0;
}

#endif /* CLARUS_DICT_FORMAT_H */
