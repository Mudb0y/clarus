/*
 * tools/datac/dc_util.c -- what every part of the data compiler leans on: memory, diagnostics,
 * lines and fields, the names the data files use for the engine's enumerations, and what the
 * early phases keep for the later ones. Interface: tools/datac/datac.h (for every back end) and
 * datac_int.h (internal).
 */
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#  include <windows.h>
#endif

#include "datac_int.h"
#include "seam/frame.h"

/* ---- memory ---------------------------------------------------------------------------------- */

void dc_init(clarus_datac *dc)
{
    memset(dc, 0, sizeof *dc);
    dc->tag = "-";
    dc->root = ".";
}

void dc_free(clarus_datac *dc)
{
    while (dc->blocks != NULL) {
        dc_block *b = dc->blocks;

        dc->blocks = b->next;
        free(b);
    }
    for (int i = 0; i < dc->nsection; i++)
        free(dc->section[i].bytes);
    free(dc->section);
    free(dc->file);
    free(dc->notice);
    memset(dc, 0, sizeof *dc);
}

void *dc_grow(void *p, size_t n)
{
    void *q = realloc(p, n > 0 ? n : 1);

    if (q == NULL) {
        fputs("clarus-datac: out of memory\n", stderr);
        exit(3);
    }
    return q;
}

void *clarus_datac_alloc(clarus_datac *dc, size_t n)
{
    /* The block header is padded to 16 bytes so that what follows it is aligned for anything. */
    enum { HEAD = 16 };
    dc_block *b;

    _Static_assert(sizeof(dc_block) <= HEAD, "block header fits its padding");
    if (n > SIZE_MAX - HEAD) {
        fputs("clarus-datac: out of memory\n", stderr);
        exit(3);
    }
    b = dc_grow(NULL, HEAD + n);
    memset(b, 0, HEAD + n);
    b->next = dc->blocks;
    dc->blocks = b;
    return (uint8_t *)b + HEAD;
}

char *clarus_datac_strdup(clarus_datac *dc, const char *s)
{
    size_t n = strlen(s) + 1;
    char *d = clarus_datac_alloc(dc, n);

    memcpy(d, s, n);
    return d;
}

/* ---- diagnostics ----------------------------------------------------------------------------- */

void clarus_datac_error(clarus_datac *dc, const clarus_datac_file *f, int line, const char *fmt, ...)
{
    va_list ap;

    fputs("clarus-datac: ", stderr);
    if (f != NULL && line > 0)
        fprintf(stderr, "%s:%d: ", f->path, line);
    else if (f != NULL)
        fprintf(stderr, "%s: ", f->path);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    dc->nerror++;
    if (dc->nerror == 100) {
        fputs("clarus-datac: a hundred errors; giving up\n", stderr);
        exit(1);
    }
}

int clarus_datac_errors(const clarus_datac *dc)
{
    return dc->nerror;
}

/* ---- lines and fields ------------------------------------------------------------------------ */

bool clarus_datac_skip(const clarus_datac_line *l)
{
    return l->len == 0 || l->text[0] == '#';
}

int clarus_datac_split(char *text, char **field, int max)
{
    int n = 0;

    for (;;) {
        char *tab = strchr(text, '\t');

        if (n == max)
            return -1;
        field[n++] = text;
        if (tab == NULL)
            return n;
        *tab = '\0';
        text = tab + 1;
    }
}

int clarus_datac_words(char *text, char **word, int max)
{
    int n = 0;

    for (;;) {
        while (*text == ' ' || *text == '\t')
            text++;
        if (*text == '\0')
            return n;
        if (n == max)
            return -1;
        word[n++] = text;
        while (*text != '\0' && *text != ' ' && *text != '\t')
            text++;
        if (*text != '\0')
            *text++ = '\0';
    }
}

int dc_rule_words(clarus_datac *dc, dc_alternatives *arms, char *line, char **w, int max)
{
    if (!arms->next) {
        int n = clarus_datac_words(line, w, max);
        if (n <= 0 || strcmp(w[0], "when"))
            return n;
        int arrow = 1;
        bool split = false;
        while (arrow < n && strcmp(w[arrow], "->")) {
            if (!strcmp(w[arrow], "or"))
                split = true;
            arrow++;
        }
        if (!split)
            return n;
        if (arrow + 1 >= n)
            return -1;
        arms->words = clarus_datac_alloc(dc, (size_t)n * sizeof *w);
        memcpy(arms->words, w, (size_t)n * sizeof *w);
        arms->next = 1;
        arms->arrow = arrow;
        arms->count = n;
    }

    char **src = arms->words;
    int i = arms->next, n = 1;
    w[0] = src[0];
    while (i < arms->arrow && strcmp(src[i], "or"))
        w[n++] = src[i++];
    if (n == 1 || i + 1 == arms->arrow)
        return -1;
    arms->next = i == arms->arrow ? 0 : i + 1;
    w[n++] = src[arms->arrow];
    /* Several action parsers split comma lists and ranges in place. */
    for (i = arms->arrow + 1; i < arms->count; i++)
        w[n++] = arms->next ? clarus_datac_strdup(dc, src[i]) : src[i];
    return n;
}

bool clarus_datac_int(const char *s, long long lo, long long hi, long long *out)
{
    const char *p = s;
    bool neg = false;
    unsigned long long v = 0;
    int base = 10, digits = 0;

    if (*p == '-' || *p == '+')
        neg = *p++ == '-';
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        base = 16;
        p += 2;
    }
    for (; *p != '\0'; p++, digits++) {
        int d;

        if (*p >= '0' && *p <= '9')
            d = *p - '0';
        else if (base == 16 && *p >= 'a' && *p <= 'f')
            d = *p - 'a' + 10;
        else if (base == 16 && *p >= 'A' && *p <= 'F')
            d = *p - 'A' + 10;
        else
            return false;
        if (v > (0x7FFFFFFFFFFFFFFFull - (unsigned)d) / (unsigned)base)
            return false;
        v = v * (unsigned)base + (unsigned)d;
    }
    if (digits == 0)
        return false;
    *out = neg ? -(long long)v : (long long)v;
    return *out >= lo && *out <= hi;
}

static int hex_digit(int c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

int clarus_datac_unescape(const char *s, uint8_t *out, size_t cap)
{
    size_t n = 0;

    while (*s != '\0') {
        int c = (unsigned char)*s++;

        if (c == '\\') {
            int e = (unsigned char)*s++;

            if (e == '\\') {
                c = '\\';
            } else if (e == 't') {
                c = '\t';
            } else if (e == 'n') {
                c = '\n';
            } else if (e == 's') {
                c = ' ';
            } else if (e == 'x' && hex_digit((unsigned char)s[0]) >= 0 &&
                       hex_digit((unsigned char)s[1]) >= 0) {
                c = hex_digit((unsigned char)s[0]) * 16 + hex_digit((unsigned char)s[1]);
                s += 2;
                if (c == 0)
                    return -1;
            } else {
                return -1;
            }
        }
        if (n + 1 >= cap)
            return -1;
        out[n++] = (uint8_t)c;
    }
    if (cap == 0)
        return -1;
    out[n] = 0;
    return (int)n;
}

void dc_print_escaped(FILE *out, const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        int c = (unsigned char)s[i];

        if (c == '\\')
            fputs("\\\\", out);
        else if (c == '\t')
            fputs("\\t", out);
        else if (c == '\n')
            fputs("\\n", out);
        else if (c == ' ' && (i == 0 || i == n - 1))
            fputs("\\s", out);
        else if (c < 0x20 || c >= 0x7F)
            fprintf(out, "\\x%02X", c);
        else
            fputc(c, out);
    }
}

uint8_t *dc_slurp(const char *path, size_t *size)
{
    FILE *fp = fopen(path, "rb");
    uint8_t *buf = NULL;
    size_t n = 0, cap = 0;

    if (fp == NULL)
        return NULL;
    for (;;) {
        size_t got;

        if (cap - n < 65536) {
            cap = cap * 2 + 65536;
            buf = dc_grow(buf, cap);
        }
        got = fread(buf + n, 1, cap - n, fp);
        n += got;
        if (got == 0)
            break;
    }
    if (ferror(fp)) {
        fclose(fp);
        free(buf);
        return NULL;
    }
    fclose(fp);
    *size = n;
    return buf;
}

/* ---- the names the data files use ------------------------------------------------------------ */

const char *const dc_class_name[] = {
    "none", "vowel", "diphthong", "glide", "liquid", "nasal", "fricative", "affricate", "stop",
    "flap", "glottal", "syllabic", "pause", NULL
};
_Static_assert(CLARUS_COUNT(dc_class_name) == CLARUS_CL_PAUSE + 2, "a name for every clarus_ph_class");

const char *const dc_place_name[] = {
    "none", "labial", "labiodental", "dental", "alveolar", "postalveolar", "retroflex", "palatal",
    "velar", "uvular", "glottal", NULL
};
_Static_assert(CLARUS_COUNT(dc_place_name) == CLARUS_PL_GLOTTAL + 2, "a name for every clarus_ph_place");

const char *const dc_charclass_name[] = { "other", "space", "letter", "digit", "mark", "symbol", NULL };
_Static_assert(CLARUS_COUNT(dc_charclass_name) == CLARUS_CH_SYMBOL + 2, "a name for every clarus_char_class");

int dc_name_find(const char *const *list, const char *name)
{
    for (int i = 0; list[i] != NULL; i++)
        if (strcmp(list[i], name) == 0)
            return i;
    return -1;
}

static const char *const origin_name[CLARUS_DO_N] = {
    "literature", "open-data", "spec", "authored", "measured", "readback", "own-output"
};

const char *dc_origin_name(int origin)
{
    return origin >= 0 && origin < CLARUS_DO_N ? origin_name[origin] : "?";
}

/* The vocabularies of model/feat_schema.h by the names a model file gives them: the names are
   that header's (clarus_feat_domain_name); only "none", which it leaves unnamed, is spelt here. */
const char *dc_domain_name(int domain)
{
    return domain == CLARUS_FD_NONE ? "none" : clarus_feat_domain_name(domain);
}

int dc_domain_find(const char *name)
{
    for (int i = 0; i < CLARUS_FD_N; i++) {
        const char *n = dc_domain_name(i);
        if (n != NULL && strcmp(n, name) == 0)
            return i;
    }
    return -1;
}

int dc_set_find(const char *name)
{
    for (int i = 0; i < CLARUS_FS_N; i++)
        if (strcmp(clarus_featset_name(i), name) == 0)
            return i;
    return -1;
}

/* The standard ranges of the eight ECI voice parameters, in API parameter order:
   each runs from 0 to the number here. */
const int16_t dc_voice_max[8] = { 1, 100, 100, 100, 100, 100, 250, 100 };
const char *const dc_voice_name[8] = {
    "gender", "head size", "pitch baseline", "pitch fluctuation", "roughness", "breathiness",
    "speed", "volume"
};

/* The frame's positions by name, and which a track drives: seam/frame.c, linked into this host
   program (build.zig's Host.create). */
const char *dc_frame_name(int pos)
{
    return pos >= 0 && pos < CLARUS_FRAME_N ? clarus_frame_name[pos] : NULL;
}

int dc_frame_find(const char *name)
{
    return clarus_frame_find(name);
}

bool dc_frame_driven(int pos)
{
    return pos >= 0 && pos < CLARUS_FRAME_N && clarus_frame_track(pos) >= 0;
}

/* ---- what the early phases keep -------------------------------------------------------------- */

const clarus_pk_lang *clarus_datac_lang(const clarus_datac *dc)
{
    return dc->has_lang ? &dc->lang : NULL;
}

const char *clarus_datac_tag(const clarus_datac *dc)
{
    return dc->tag;
}

const clarus_pk_char *clarus_datac_charset(const clarus_datac *dc)
{
    return dc->has_charset ? dc->charset : NULL;
}

int clarus_datac_nphoneme(const clarus_datac *dc)
{
    return dc->nphoneme;
}

int clarus_datac_nsound(const clarus_datac *dc)
{
    return dc->nsound;
}

int clarus_datac_phoneme(const clarus_datac *dc, const uint8_t *sym, size_t n)
{
    if (n == 0 || n >= sizeof dc->phoneme[0].sym)
        return -1;
    for (int i = 0; i < dc->nphoneme; i++)
        if (memcmp(dc->phoneme[i].sym, sym, n) == 0 && dc->phoneme[i].sym[n] == '\0')
            return i;
    return -1;
}

int clarus_datac_sound(const clarus_datac *dc, const uint8_t *name, size_t n)
{
    if (n == 0 || n >= sizeof dc->sound[0].name)
        return -1;
    for (int i = 0; i < dc->nsound; i++)
        if (memcmp(dc->sound[i].name, name, n) == 0 && dc->sound[i].name[n] == '\0')
            return i;
    if (n == 1 && name[0] == '_')
        for (int i = 0; i < dc->nsound; i++)
            if (dc->sound[i].flags & CLARUS_SNF_PAUSE)
                return i;
    return -1;
}

const clarus_pk_phoneme *clarus_datac_phoneme_at(const clarus_datac *dc, int id)
{
    return id >= 0 && id < dc->nphoneme ? &dc->phoneme[id] : NULL;
}

const clarus_pk_sound *clarus_datac_sound_at(const clarus_datac *dc, int id)
{
    return id >= 0 && id < dc->nsound ? &dc->sound[id] : NULL;
}

bool clarus_datac_code(const clarus_datac *dc, const char *column, const char *name, int32_t *number)
{
    for (int i = 0; i < dc->ncode; i++)
        if (strncmp(dc->code[i].column, column, sizeof dc->code[i].column) == 0 &&
            strncmp(dc->code[i].name, name, sizeof dc->code[i].name) == 0) {
            *number = dc->code[i].number;
            return true;
        }
    return false;
}

/* ---- the feature lists ----------------------------------------------------------------------- */

bool clarus_datac_schema(void *ctx, int set, int index, clarus_clm_feat *out)
{
    clarus_datac *dc = ctx;

    if (!dc->schema_file)
        return clarus_feat_schema_at(NULL, set, index, out);
    if (set < 0 || set >= CLARUS_FS_N || index < 0 || index >= dc->nfeat[set])
        return false;
    out->name = dc->feat[set][index].name;
    out->kind = dc->feat[set][index].kind;
    out->domain = dc->feat[set][index].domain;
    return true;
}

int dc_feat_find(clarus_datac *dc, int set, const char *name)
{
    clarus_clm_feat f;

    for (int i = 0; clarus_datac_schema(dc, set, i, &f); i++)
        if (strcmp(f.name, name) == 0)
            return i;
    return -1;
}

int dc_load_schema(clarus_datac *dc, const char *path)
{
    size_t size = 0;
    uint8_t *raw = dc_slurp(path, &size);
    char *text, *end, *line, *next;
    int no = 0, bad = 0;

    if (raw == NULL) {
        fprintf(stderr, "clarus-datac: %s: cannot be read\n", path);
        return -1;
    }
    text = clarus_datac_alloc(dc, size + 1);
    memcpy(text, raw, size);
    free(raw);
    end = text + size;
    dc->schema_file = true;
    for (line = text; line < end; line = next) {
        char *w[5];
        int n, set, kind, domain = CLARUS_FD_NONE;

        next = memchr(line, '\n', (size_t)(end - line));
        if (next != NULL)
            *next++ = '\0';
        else
            next = end;
        no++;
        if (line[0] == '#')
            continue;
        n = clarus_datac_words(line, w, 5);
        if (n == 0)
            continue;
        set = n >= 3 ? dc_set_find(w[0]) : -1;
        kind = n == 3 && strcmp(w[2], "int") == 0 ? CLARUS_FK_INT
             : n == 4 && strcmp(w[2], "cat") == 0 ? CLARUS_FK_CAT : -1;
        if (kind == CLARUS_FK_CAT)
            domain = dc_domain_find(w[3]);
        if (set < 0 || kind < 0 || domain < 0 || (kind == CLARUS_FK_CAT && domain == CLARUS_FD_NONE)) {
            fprintf(stderr, "clarus-datac: %s:%d: a feature is 'SET NAME int' or 'SET NAME cat VOCABULARY'\n",
                    path, no);
            bad = 1;
            continue;
        }
        if (dc_feat_find(dc, set, w[1]) >= 0) {
            fprintf(stderr, "clarus-datac: %s:%d: feature '%s' of set '%s' is listed twice\n", path, no, w[1], w[0]);
            bad = 1;
            continue;
        }
        if (dc->nfeat[set] >= CLARUS_FEAT_MAX) {
            fprintf(stderr, "clarus-datac: %s:%d: set '%s' has more than %d features\n", path, no, w[0], CLARUS_FEAT_MAX);
            bad = 1;
            continue;
        }
        if (dc->feat[set] == NULL)
            dc->feat[set] = clarus_datac_alloc(dc, CLARUS_FEAT_MAX * sizeof *dc->feat[set]);
        dc->feat[set][dc->nfeat[set]].name = w[1];
        dc->feat[set][dc->nfeat[set]].kind = (uint8_t)kind;
        dc->feat[set][dc->nfeat[set]].domain = (uint8_t)domain;
        dc->nfeat[set]++;
    }
    return bad ? -1 : 0;
}

/* ---- third-party material: notices and cited sources ----------------------------------------- */

bool dc_root_has(const clarus_datac *dc, const char *a, const char *b, const char *ext)
{
    size_t n = strlen(dc->root) + strlen(a) + strlen(b) + (ext != NULL ? strlen(ext) : 0) + 8;
    char *path = dc_grow(NULL, n);
    bool found;
#ifdef _WIN32
    /* Windows finds a file whatever the case of its name, and a name is matched here exactly, as
       on every other system: "Britfone" in a note is not notices/britfone.txt. The system is
       asked for the entry's own name, which is compared. */
    WIN32_FIND_DATAA entry;
    HANDLE h;

    snprintf(path, n, "%s/%s/%s%s", dc->root, a, b, ext != NULL ? ext : "");
    h = FindFirstFileA(path, &entry);
    found = h != INVALID_HANDLE_VALUE;
    if (found) {
        size_t nb = strlen(b);
        FindClose(h);
        found = strncmp(entry.cFileName, b, nb) == 0 &&
                strcmp(entry.cFileName + nb, ext != NULL ? ext : "") == 0 &&
                (ext != NULL) == ((entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0);
    }
#else
    FILE *fp;

    /* A directory is entered by opening "." in it, which needs no call beyond the C library. */
    snprintf(path, n, "%s/%s/%s%s", dc->root, a, b, ext != NULL ? ext : "/.");
    fp = fopen(path, "rb");
    found = fp != NULL;
    if (found)
        fclose(fp);
#endif
    free(path);
    return found;
}

void dc_notice_add(clarus_datac *dc, const char *name)
{
    for (int i = 0; i < dc->nnotice; i++)
        if (strcmp(dc->notice[i], name) == 0)
            return;
    if (dc->nnotice == dc->capnotice) {
        dc->capnotice = dc->capnotice * 2 + 8;
        dc->notice = dc_grow(dc->notice, (size_t)dc->capnotice * sizeof *dc->notice);
    }
    dc->notice[dc->nnotice++] = clarus_datac_strdup(dc, name);
}

/* The value of the first "Key: value" line of a registry entry, trimmed, as a fresh string;
   NULL if the entry has no such line. */
static char *entry_value(clarus_datac *dc, const char *text, const char *key)
{
    size_t klen = strlen(key);

    for (const char *l = text; l != NULL && *l != '\0';) {
        const char *nl = strchr(l, '\n');

        if (strncmp(l, key, klen) == 0 && l[klen] == ':') {
            const char *v = l + klen + 1, *end;
            char *out;

            v += strspn(v, " \t");
            end = v + strcspn(v, "\r\n");
            while (end > v && (end[-1] == ' ' || end[-1] == '\t'))
                end--;
            out = clarus_datac_alloc(dc, (size_t)(end - v) + 1);
            memcpy(out, v, (size_t)(end - v));
            return out;
        }
        l = nl != NULL ? nl + 1 : NULL;
    }
    return NULL;
}

int dc_cite_status(clarus_datac *dc, const char *key)
{
    dc_cite *c;
    size_t size = 0, n;
    uint8_t *raw;
    char *path, *text, *citation, *status, *notice;

    for (c = dc->cite; c != NULL; c = c->next)
        if (strcmp(c->key, key) == 0)
            return c->status;
    c = clarus_datac_alloc(dc, sizeof *c);
    c->key = clarus_datac_strdup(dc, key);
    c->next = dc->cite;
    dc->cite = c;

    n = strlen(dc->root) + strlen(key) + 32;
    path = clarus_datac_alloc(dc, n);
    snprintf(path, n, "%s/notices/cite/%s.txt", dc->root, key);
    raw = dc_slurp(path, &size);
    if (raw == NULL) {
        c->status = DC_CITE_MISSING;
        return c->status;
    }
    text = clarus_datac_alloc(dc, size + 1);
    for (size_t i = 0; i < size; i++)
        text[i] = raw[i] != 0 ? (char)raw[i] : ' ';
    free(raw);
    citation = entry_value(dc, text, "Citation");
    status = entry_value(dc, text, "Status");
    notice = entry_value(dc, text, "Notice");
    if (status != NULL)
        status[strcspn(status, " \t")] = '\0';        /* a remark may follow the word */
    if (notice != NULL)
        notice[strcspn(notice, " \t")] = '\0';
    if (citation == NULL || *citation == '\0' || status == NULL) {
        c->status = DC_CITE_BAD;
    } else if (strcmp(status, "public-domain") == 0) {
        c->status = DC_CITE_PUBLIC;
    } else if (strcmp(status, "in-copyright") == 0) {
        c->status = DC_CITE_COPYRIGHT;
    } else if (strcmp(status, "open-licence") == 0 && notice != NULL && *notice != '\0' &&
               dc_root_has(dc, "notices", notice, ".txt")) {
        c->status = DC_CITE_OPEN;
        dc_notice_add(dc, notice);
    } else {
        c->status = DC_CITE_BAD;
    }
    return c->status;
}

bool dc_cite_check(clarus_datac *dc, const clarus_datac_file *f, int line, const char *key, size_t n,
                   const char *kind)
{
    char *k;

    if (n == 0 || strspn(key, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-") < n) {
        clarus_datac_error(dc, f, line, "a citation begins with the key of its source (letters, digits, "
                        ". _ -): 'cite <key> ...'");
        return false;
    }
    k = clarus_datac_alloc(dc, n + 1);
    memcpy(k, key, n);
    switch (dc_cite_status(dc, k)) {
    case DC_CITE_PUBLIC:
    case DC_CITE_OPEN:
        return true;
    case DC_CITE_COPYRIGHT:
        if (strcmp(kind, "dict") != 0 && strcmp(kind, "lexicon") != 0)
            return true;
        clarus_datac_error(dc, f, line, "source '%s' is in copyright (%s/notices/cite/%s.txt): no "
                        "pronunciation may be taken from it", k, dc->root, k);
        return false;
    case DC_CITE_MISSING:
        clarus_datac_error(dc, f, line, "cited source '%s' is not registered: %s/notices/cite/%s.txt must "
                        "give its Citation and its Status", k, dc->root, k);
        return false;
    default:
        clarus_datac_error(dc, f, line, "%s/notices/cite/%s.txt: an entry gives a 'Citation:' and a 'Status:' "
                        "that is public-domain, in-copyright, or open-licence with the 'Notice:' that "
                        "carries its licence", dc->root, k);
        return false;
    }
}

const clarus_pk_presets *clarus_datac_presets(const clarus_datac *dc)
{
    return dc->has_presets ? &dc->presets : NULL;
}

/* ---- rules more than one back end holds ------------------------------------------------------ */

int clarus_datac_need_cite(clarus_datac *dc, const clarus_datac_file *f, int line, const char *last_field)
{
    if (last_field != NULL && strncmp(last_field, "cite:", 5) == 0) {
        /* Whatever the file's origin, a source that is named is registered and free to take from. */
        return dc_cite_check(dc, f, line, last_field + 5, strlen(last_field + 5), f->kind) ? 0 : -1;
    }
    /* What is not hand-written has its source in its header; and synthetic fixture entries
       (a fixture pack) need no external source. */
    if (f->origin != CLARUS_DO_AUTHORED || f->test_only)
        return 0;
    clarus_datac_error(dc, f, line, "a hand-written pronunciation must say where it was taken from: "
                    "the line has to end in a field 'cite:<key>'");
    return -1;
}
