/*
 * tools/datac/kind_dict.c -- clarus-datac's back end for the kind `dict`: the carried user-format
 * dictionaries of a language (docs/DESIGN.md, docs/FORMATS.md).
 *
 * A language's carried dictionary is the files main-<source>.dict, root-<source>.dict and
 * abbv-<source>.dict of its data directory (or main.dict, root.dict, abbv.dict), one file per
 * source, each with the provenance header. They are in the published dictionary file format, the
 * one a caller's eciLoadDict reads, and they are read here by the code the engine's loader reads
 * with (src/text/dict_format.h), so an entry a language carries is of exactly the kind a caller
 * loads. All the files of one volume become one section of the pack, "dict/main", "dict/root" or
 * "dict/abbv" (layout: the same header), which clarus_cdict_get searches.
 *
 * Two things a data file may hold that a caller's file does not:
 *
 *   - lines beginning `#` that hold no tab: the provenance header (`#: ...`) and comments. The
 *     published format ignores them too, having no tab to find. A line beginning `#` that does
 *     hold a tab is an entry whose key begins with `#`, as the published format has it; a header
 *     line with a tab in it is refused, since the two readers would disagree about it.
 *   - a last field `cite:<source>` after one more tab, naming the published dictionary or
 *     description an entry was taken from. It is taken off before the line is read as a line of
 *     the format. In a file whose origin is `authored` every entry must have it; in a file of
 *     another origin it may stand and is likewise taken off.
 *
 * A caller's loader forgives; a compiler must not, or a line that says nothing would go unseen
 * for ever. Each of these is a fault, reported with its file and line, where the loader drops the
 * line or cuts it: no tab; nothing after the tab; a character the language's alphabet does not
 * allow in a dictionary; a zero byte; a line over 703 bytes; a key over 128 bytes or a
 * translation over 512. And these, which a loader stores without complaint, are faults because
 * such an entry can never be met by a word of text: a key of more than 79 bytes; a key with a
 * space in it; a capital letter in a key of the root volume; the
 * same key twice in one volume, in one file or in two.
 *
 * The pack holds a carried dictionary in the language's own alphabet. For a language whose
 * published encoding is UTF-8 the file is UTF-8 and every character is turned into its byte of
 * the alphabet here, by the language's "charset" table.
 *
 * The file has two halves. The first is the compiler proper, clarus_dictc_*: from the bytes of the
 * files to the bytes of the sections, with no knowledge of clarus-datac; tests/unit/t_dict_carried.c
 * includes this file for it. The second, at the end, binds it to the interface of
 * tools/datac/datac.h as `clarus_datac_kind_dict`.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "text/dict_format.h"

/* ---- the compiler proper -------------------------------------------------------------------- */

typedef struct clarus_dictc clarus_dictc;

/* Told of every fault: the file, the line (0 for the file as a whole) and what is wrong. */
typedef void (*clarus_dictc_report_fn)(void *ctx, const char *file, unsigned long line,
                                    const char *message);

/* A compiler for one language's carried dictionary. charset is the language's alphabet (256
   entries, which must stay valid) or NULL if it has none: no character is then refused, and a
   UTF-8 language's files must be ASCII. encoding is its clarus_encoding. NULL if out of memory. */
clarus_dictc *clarus_dictc_new(const clarus_pk_char *charset, int encoding,
                         clarus_dictc_report_fn report, void *ctx);
void       clarus_dictc_free(clarus_dictc *c);

/* Takes one file: `file` is its path (its base name says which volume), text[0..n) all of it,
   header lines included. Returns 0, or the number of faults it reported, or CLARUS_E_NOMEM. */
/* A file of origin `authored` need not give a source on every line (a made-up language's). */
void       clarus_dictc_cite_optional(clarus_dictc *c, bool optional);
int        clarus_dictc_add(clarus_dictc *c, const char *file, const uint8_t *text, size_t n);

/* The section of one volume (CLARUS_DICT_MAIN, _ROOT, _ABBV) from every file taken so far: *bytes
   (from malloc; the caller frees) and *size, with the entry count in *count; *bytes is NULL when
   the volume holds nothing, and then no section is written. Returns 0, or the number of faults
   reported (a key twice), or CLARUS_E_NOMEM. */
int        clarus_dictc_section(clarus_dictc *c, int volume, uint8_t **bytes, size_t *size,
                             uint32_t *count);

typedef struct dictc_entry {
    size_t        key, tr;      /* offsets into the pool */
    uint16_t      kn, tn;
    uint32_t      file;         /* index of the file it stands in */
    unsigned long line;
} dictc_entry;

typedef struct dictc_volume {
    dictc_entry *entry;
    size_t       n, cap;
} dictc_volume;

struct clarus_dictc {
    const clarus_pk_char  *charset;
    int                 encoding;
    clarus_dictc_report_fn report;
    void               *ctx;
    char              **file;           /* the names of the files taken, for messages */
    uint32_t            nfile;
    dictc_volume        vol[3];
    bool                cite_optional;
    uint8_t            *pool;           /* every key and translation, in the alphabet */
    size_t              pool_n, pool_cap;
};

clarus_dictc *clarus_dictc_new(const clarus_pk_char *charset, int encoding,
                         clarus_dictc_report_fn report, void *ctx)
{
    clarus_dictc *c = calloc(1, sizeof *c);
    if (c == NULL)
        return NULL;
    c->charset = charset;
    c->encoding = encoding;
    c->report = report;
    c->ctx = ctx;
    return c;
}

void clarus_dictc_free(clarus_dictc *c)
{
    if (c == NULL)
        return;
    for (uint32_t i = 0; i < c->nfile; i++)
        free(c->file[i]);
    free(c->file);
    for (int v = 0; v < 3; v++)
        free(c->vol[v].entry);
    free(c->pool);
    free(c);
}

/* What is being read: one file. */
typedef struct dictc_reading {
    clarus_dictc    *c;
    const char   *name;
    uint32_t      file;
    int           volume;
    bool          authored;
    unsigned long line;         /* the line in hand, from 1 */
    bool          overlong;     /* the line in hand has been cut: its further pieces are passed over */
    int           faults;
    bool          nomem;
} dictc_reading;

static void dictc_fault(dictc_reading *r, unsigned long line, const char *message)
{
    r->faults++;
    if (r->c->report != NULL)
        r->c->report(r->c->ctx, r->name, line, message);
}

/* The volume a file's name gives it: main, root or abbv, then the end of the name, a hyphen or
   a full stop. -1 for any other name. */
static int dictc_volume_of(const char *path)
{
    static const char *const stem[3] = { "main", "root", "abbv" };
    const char *base = path;

    for (const char *p = path; *p != '\0'; p++)
        if (*p == '/' || *p == '\\')
            base = p + 1;
    for (int v = 0; v < 3; v++)
        if (strncmp(base, stem[v], 4) == 0 && (base[4] == '\0' || base[4] == '-' || base[4] == '.'))
            return v;
    return -1;
}

/* The word after "#: origin" in the file's header, compared with `want`. The header is the run
   of lines beginning "#:" at the top of the file. */
static bool dictc_origin_is(const uint8_t *text, size_t n, const char *want, bool *found)
{
    static const char tag[] = "#: origin";
    size_t i = 0, w = strlen(want);

    *found = false;
    while (i + 1 < n && text[i] == '#' && text[i + 1] == ':') {
        size_t end = i;
        while (end < n && text[end] != '\n')
            end++;
        if (end - i > sizeof tag - 1 && memcmp(text + i, tag, sizeof tag - 1) == 0 &&
            (text[i + sizeof tag - 1] == ' ' || text[i + sizeof tag - 1] == '\t')) {
            size_t p = i + sizeof tag - 1, q;
            while (p < end && (text[p] == ' ' || text[p] == '\t'))
                p++;
            for (q = p; q < end && !clarus_dictfmt_ws(text[q]); q++)
                ;
            *found = true;
            return q - p == w && memcmp(text + p, want, w) == 0;
        }
        i = end < n ? end + 1 : end;
    }
    return false;
}

static bool dictc_pool_add(clarus_dictc *c, const uint8_t *s, size_t n, size_t *at)
{
    if (c->pool_n + n > c->pool_cap) {
        size_t cap = c->pool_cap < 2048 ? 4096 : c->pool_cap * 2;
        uint8_t *pool;
        if (cap < c->pool_n + n)
            cap = c->pool_n + n;
        if ((pool = realloc(c->pool, cap)) == NULL)
            return false;
        c->pool = pool;
        c->pool_cap = cap;
    }
    memcpy(c->pool + c->pool_n, s, n);
    *at = c->pool_n;
    c->pool_n += n;
    return true;
}

/* The language's bytes for s[0..n), which has passed the character test: for a UTF-8 language
   each character's byte of the alphabet, otherwise the bytes themselves. Returns the length, or
   -1 if a character cannot be converted because the language has no alphabet to do it with. */
static long dictc_alphabet(const clarus_dictc *c, const uint8_t *s, size_t n, uint8_t *out)
{
    size_t i = 0, o = 0;

    if (c->encoding != CLARUS_ENC_UTF8_MAPPED) {
        memcpy(out, s, n);
        return (long)n;
    }
    while (i < n) {
        uint32_t scalar;
        int len, b;
        if (c->charset == NULL) {
            if (s[i] >= 0x80)
                return -1;
            out[o++] = s[i++];
            continue;
        }
        len = clarus_dictfmt_utf8(s + i, n - i, &scalar);
        b = len != 0 ? clarus_dictfmt_byte_of(c->charset, scalar) : -1;
        if (b < 0)
            return -1;
        out[o++] = (uint8_t)b;
        i += (size_t)len;
    }
    return (long)o;
}

/* One line of a file, whole (its further pieces, if it was over 703 bytes, are passed over). */
static void dictc_line(dictc_reading *r, const uint8_t *line, size_t n, unsigned flags)
{
    static const char cite[] = "cite:";
    clarus_dictc *c = r->c;
    uint8_t buf[CLARUS_DICTFMT_LINE_MAX + 1], key[CLARUS_DICT_KEY_MAX], tr[CLARUS_DICT_TR_MAX];
    clarus_dictfmt_entry e;
    dictc_volume *v = &c->vol[r->volume];
    dictc_entry *slot;
    size_t first = 0, end = n, last_tab = n, field = n;
    bool has_tab = false, has_cite = false;
    int faults = r->faults;
    long kn, tn;

    if (flags & CLARUS_DLF_CUT) {
        dictc_fault(r, r->line, "a line of more than 703 bytes: a reader of the format cuts it there "
                                "and takes the rest for another line");
        return;
    }
    if (flags & CLARUS_DLF_NUL) {
        dictc_fault(r, r->line, "a zero byte: a reader of the format sees nothing of the line after it");
        return;
    }
    while (first < n && clarus_dictfmt_ws(line[first]))
        first++;
    while (end > first && clarus_dictfmt_ws(line[end - 1]))
        end--;
    for (size_t i = first; i < end; i++)
        if (line[i] == '\t') {
            has_tab = true;
            last_tab = i;
        }
    if (first == end)
        return;                                     /* a blank line */
    if (line[0] == '#' && n > 1 && line[1] == ':') {
        if (has_tab)
            dictc_fault(r, r->line, "a header line with a tab in it: the published format would "
                                    "read it as an entry");
        return;
    }
    if (line[first] == '#' && !has_tab)
        return;                                     /* a comment */

    /* The source of the entry, if the line names one: taken off, and the line closed again. */
    if (has_tab) {
        field = last_tab + 1;
        while (field < end && line[field] == ' ')
            field++;
    }
    if (has_tab && end - field >= sizeof cite - 1 && memcmp(line + field, cite, sizeof cite - 1) == 0) {
        has_cite = true;
        if (end - field == sizeof cite - 1)
            dictc_fault(r, r->line, "cite: names no source");
        memcpy(buf, line, last_tab);
        buf[last_tab] = '\n';
        line = buf;
        n = last_tab + 1;
    }

    switch (clarus_dictfmt_parse(line, n, c->charset, c->encoding, &e)) {
    case CLARUS_DL_ENTRY:
        break;
    case CLARUS_DL_BLANK:
    case CLARUS_DL_NO_TAB:
        dictc_fault(r, r->line, "no tab: a line is a key, a tab and a translation");
        return;
    case CLARUS_DL_NO_TEXT:
        dictc_fault(r, r->line, "the line stops after its tab: a reader of the format drops it");
        return;
    case CLARUS_DL_BAD_CHAR:
    default:
        dictc_fault(r, r->line, c->encoding == CLARUS_ENC_UTF8_MAPPED
                    ? "a character the language's alphabet does not allow in a dictionary, or "
                      "bytes that are not UTF-8"
                    : "a character the language's alphabet does not allow in a dictionary");
        return;
    }
    if (e.key_cut)
        dictc_fault(r, r->line, "a key of more than 128 bytes");
    if (e.tr_cut)
        dictc_fault(r, r->line, "a translation of more than 512 bytes");
    if (r->authored && !has_cite && !r->c->cite_optional)
        dictc_fault(r, r->line, "a hand-written entry names its source: a last field, after a tab, "
                                "cite:<source>");
    if (memchr(e.key, ' ', e.kn) != NULL)
        dictc_fault(r, r->line, "a key with a space in it never matches a word of text");
    kn = dictc_alphabet(c, e.key, e.kn, key);
    tn = dictc_alphabet(c, e.tr, e.tn, tr);
    if (kn < 0 || tn < 0) {
        dictc_fault(r, r->line, "a character beyond ASCII, and the language has no charset to "
                                "convert it with");
        return;
    }
    if (kn > CLARUS_DICT_MATCH_MAX)
        dictc_fault(r, r->line, "a key of more than 79 bytes never matches a word of text");
    if (r->volume == CLARUS_DICT_ROOT && c->charset != NULL)
        for (long i = 0; i < kn; i++)
            if (c->charset[key[i]].lower != key[i]) {
                dictc_fault(r, r->line, "a capital letter in a key of the root volume: a stem is "
                                        "looked up in small letters");
                break;
            }
    if (r->faults != faults)
        return;

    if (v->n == v->cap) {
        size_t cap = v->cap ? v->cap * 2 : 256;
        dictc_entry *entry = cap <= SIZE_MAX / sizeof *entry ? realloc(v->entry, cap * sizeof *entry) : NULL;
        if (entry == NULL) {
            r->nomem = true;
            return;
        }
        v->entry = entry;
        v->cap = cap;
    }
    slot = &v->entry[v->n];
    if (!dictc_pool_add(c, key, (size_t)kn, &slot->key) || !dictc_pool_add(c, tr, (size_t)tn, &slot->tr)) {
        r->nomem = true;
        return;
    }
    slot->kn = (uint16_t)kn;
    slot->tn = (uint16_t)tn;
    slot->file = r->file;
    slot->line = r->line;
    v->n++;
}

static int dictc_piece(void *ctx, const uint8_t *line, size_t n, unsigned flags)
{
    dictc_reading *r = ctx;

    if (!r->overlong)
        dictc_line(r, line, n, flags);
    r->overlong = (flags & CLARUS_DLF_CUT) != 0;
    if (!r->overlong)
        r->line++;
    return r->nomem ? CLARUS_E_NOMEM : 0;
}

void clarus_dictc_cite_optional(clarus_dictc *c, bool optional)
{
    c->cite_optional = optional;
}

int clarus_dictc_add(clarus_dictc *c, const char *file, const uint8_t *text, size_t n)
{
    clarus_dictfmt_reader reader;
    dictc_reading r;
    char **names;
    bool found;

    memset(&r, 0, sizeof r);
    r.c = c;
    r.name = file;
    r.line = 1;
    if ((names = realloc(c->file, (c->nfile + 1) * sizeof *names)) == NULL)
        return CLARUS_E_NOMEM;
    c->file = names;
    if ((c->file[c->nfile] = malloc(strlen(file) + 1)) == NULL)
        return CLARUS_E_NOMEM;
    strcpy(c->file[c->nfile], file);
    r.file = c->nfile++;

    if ((r.volume = dictc_volume_of(file)) < 0) {
        dictc_fault(&r, 0, "a carried dictionary file is named main-<source>.dict, "
                           "root-<source>.dict or abbv-<source>.dict, for its volume");
        return r.faults;
    }
    r.authored = dictc_origin_is(text, n, "authored", &found);
    if (!found) {
        dictc_fault(&r, 0, "no '#: origin' line in the provenance header");
        return r.faults;
    }
    clarus_dictfmt_reader_init(&reader);
    if (clarus_dictfmt_reader_feed(&reader, text, n, dictc_piece, &r) != 0 ||
        clarus_dictfmt_reader_end(&reader, dictc_piece, &r) != 0)
        return CLARUS_E_NOMEM;
    return r.faults;
}

/* An entry while a section is being written: the pool does not move any more. */
typedef struct dictc_sorted {
    const uint8_t     *key;
    const dictc_entry *e;
} dictc_sorted;

static int dictc_sorted_cmp(const void *pa, const void *pb)
{
    const dictc_sorted *a = pa, *b = pb;
    int c = clarus_cdict_key_cmp(a->key, a->e->kn, b->key, b->e->kn);

    if (c != 0)
        return c;
    if (a->e->file != b->e->file)                   /* the same key: in the order they were read */
        return a->e->file < b->e->file ? -1 : 1;
    return a->e->line < b->e->line ? -1 : a->e->line > b->e->line ? 1 : 0;
}

static void dictc_wr32(uint8_t *p, size_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

int clarus_dictc_section(clarus_dictc *c, int volume, uint8_t **bytes, size_t *size, uint32_t *count)
{
    const dictc_volume *v;
    dictc_sorted *sorted;
    uint8_t *sec, *pool;
    size_t pool_size = 0, at = 0;
    int faults = 0;

    *bytes = NULL;
    *size = 0;
    *count = 0;
    if (volume < 0 || volume > CLARUS_DICT_ABBV || c->vol[volume].n == 0)
        return 0;
    v = &c->vol[volume];
    if (v->n > UINT32_MAX / CLARUS_PK_DICT_ENTRY || (sorted = malloc(v->n * sizeof *sorted)) == NULL)
        return CLARUS_E_NOMEM;
    for (size_t i = 0; i < v->n; i++) {
        sorted[i].e = &v->entry[i];
        sorted[i].key = c->pool + v->entry[i].key;
        pool_size += (size_t)v->entry[i].kn + v->entry[i].tn;
    }
    qsort(sorted, v->n, sizeof *sorted, dictc_sorted_cmp);
    for (size_t i = 1; i < v->n; i++) {
        const dictc_entry *a = sorted[i - 1].e, *b = sorted[i].e;
        if (clarus_cdict_key_cmp(sorted[i - 1].key, a->kn, sorted[i].key, b->kn) == 0) {
            char message[512];
            snprintf(message, sizeof message, "the key of this line is already in the volume, at %s:%lu",
                     c->file[a->file], a->line);
            faults++;
            if (c->report != NULL)
                c->report(c->ctx, c->file[b->file], b->line, message);
        }
    }
    if (faults != 0 || pool_size > UINT32_MAX - CLARUS_PK_DICT_HEAD - v->n * CLARUS_PK_DICT_ENTRY) {
        free(sorted);
        return faults != 0 ? faults : CLARUS_E_NOMEM;
    }
    *size = CLARUS_PK_DICT_HEAD + v->n * CLARUS_PK_DICT_ENTRY + pool_size;
    if ((sec = malloc(*size)) == NULL) {
        free(sorted);
        return CLARUS_E_NOMEM;
    }
    dictc_wr32(sec, v->n);
    dictc_wr32(sec + 4, pool_size);
    pool = sec + CLARUS_PK_DICT_HEAD + v->n * CLARUS_PK_DICT_ENTRY;
    for (size_t i = 0; i < v->n; i++) {
        const dictc_entry *e = sorted[i].e;
        uint8_t *row = sec + CLARUS_PK_DICT_HEAD + i * CLARUS_PK_DICT_ENTRY;
        dictc_wr32(row, at);
        dictc_wr32(row + 4, at + e->kn);
        row[8] = (uint8_t)e->kn;  row[9] = (uint8_t)(e->kn >> 8);
        row[10] = (uint8_t)e->tn; row[11] = (uint8_t)(e->tn >> 8);
        memcpy(pool + at, c->pool + e->key, e->kn);
        memcpy(pool + at + e->kn, c->pool + e->tr, e->tn);
        at += (size_t)e->kn + e->tn;
    }
    free(sorted);
    if (clarus_cdict_validate(sec, *size) != 0) {      /* what was written is what the engine reads */
        free(sec);
        *size = 0;
        if (c->report != NULL)
            c->report(c->ctx, clarus_cdict_section_name(volume), 0,
                      "the section written does not read back (a fault of the compiler)");
        return 1;
    }
    *bytes = sec;
    *count = (uint32_t)v->n;
    return 0;
}

/* ---- the binding to clarus-datac --------------------------------------------------------------- */

/*
 * clarus-datac dispatch adapter for `clarus_datac_kind_dict` (tools/datac/datac.h).
 * Uses `clarus_dictc_new`, `clarus_dictc_add`, and `clarus_dictc_section` above to build the
 * `dict/main`, `dict/root`, and `dict/abbv` pack sections with layout version CLARUS_PK_DICT_LAYOUT.
 */
#if !defined(CLARUS_DICTC_STANDALONE) && defined(__has_include)
#  if __has_include("datac.h")
#    include "datac.h"

/* The text of a file as the compiler read it: its header and its lines, each closed by a line
   feed, so that a line's number in the compiler is its number in the file. */
static uint8_t *dictk_text(const clarus_datac_file *f, size_t *n)
{
    size_t hl = strlen(f->header), total = hl;
    uint8_t *t;
    size_t at = hl;

    for (int j = 0; j < f->nline; j++)
        total += f->line[j].len + 1;
    if ((t = malloc(total + 1)) == NULL)
        return NULL;
    memcpy(t, f->header, hl);
    for (int j = 0; j < f->nline; j++) {
        memcpy(t + at, f->line[j].text, f->line[j].len);
        at += f->line[j].len;
        t[at++] = '\n';
    }
    *n = at;
    return t;
}

typedef struct dictk_ctx {
    clarus_datac *dc;
    clarus_datac_file *const *file;
    int nfile;
} dictk_ctx;

static void dictk_report(void *ctx, const char *file, unsigned long line, const char *message)
{
    dictk_ctx *k = ctx;
    const clarus_datac_file *f = NULL;

    for (int i = 0; i < k->nfile; i++)
        if (strcmp(k->file[i]->path, file) == 0)
            f = k->file[i];
    clarus_datac_error(k->dc, f, (int)line, "%s", message);
}

static int dictk_compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    const clarus_pk_lang *lang = clarus_datac_lang(dc);
    dictk_ctx k = { dc, file, nfile };
    clarus_dictc *c = clarus_dictc_new(clarus_datac_charset(dc), lang != NULL ? (int)lang->encoding : 0,
                                 dictk_report, &k);
    int bad = 0;

    if (c == NULL) {
        clarus_datac_error(dc, NULL, 0, "out of memory");
        return -1;
    }
    for (int i = 0; i < nfile; i++) {
        const clarus_datac_file *f = file[i];
        size_t n;
        uint8_t *t = dictk_text(f, &n);
        int r;

        if (t == NULL) {
            clarus_datac_error(dc, f, 0, "out of memory");
            bad = 1;
            break;
        }
        /* A made-up language's words were taken from nowhere (clarus_datac_need_cite). */
        clarus_dictc_cite_optional(c, f->test_only);
        /* A source a line names is registered, and free to take from. */
        for (int j = 0; j < f->nline; j++) {
            const char *tx = f->line[j].text, *last = NULL;

            if (!strchr(tx, '\t') || tx[0] == '#')
                continue;
            last = strrchr(tx, '\t') + 1;
            while (*last == ' ')
                last++;
            if (strncmp(last, "cite:", 5) == 0 && clarus_datac_need_cite(dc, f, f->line[j].no, last) != 0)
                bad = 1;
        }
        r = clarus_dictc_add(c, f->path, t, n);
        free(t);
        if (r != 0)
            bad = 1;
    }
    for (int v = 0; v < 3; v++) {
        uint8_t *bytes = NULL;
        size_t size = 0;
        uint32_t count = 0;

        if (clarus_dictc_section(c, v, &bytes, &size, &count) != 0)
            bad = 1;
        if (bytes != NULL) {
            if (clarus_datac_emit(dc, clarus_cdict_section_name(v), bytes, size, count,
                               CLARUS_PK_DICT_LAYOUT) != 0)
                bad = 1;
            free(bytes);
        }
    }
    clarus_dictc_free(c);
    return bad ? -1 : 0;
}

const clarus_datac_kind clarus_datac_kind_dict = { "dict", CLARUS_DP_WORDS, dictk_compile, NULL };

#  endif
#endif
