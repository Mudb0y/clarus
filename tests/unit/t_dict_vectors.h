/*
 * tests/unit/t_dict_vectors.h -- what the dictionary's tests share: the reader of the vector
 * files of tests/vectors/dict, and two alphabets to load dictionary files under.
 *
 * Not a test itself (the build takes tests/unit/t_*.c). Included by t_dict_lines.c and
 * t_dict_file.c. Everything is static: each of those is one translation unit.
 *
 * A vector file (tests/vectors/dict/NAME.vec) is lines. `#` begins a comment (the provenance
 * header among them); the rest are directives, a word, one space and the rest of the line:
 *
 *   case ID WHERE [NOTE]         begins a case: a dictionary file and what the reader finds in
 *                                it. WHERE identifies the rule or edge case tested; optional NOTE
 *                                records reader corner-case annotations.
 *   alphabet west|utf8|none      the alphabet the file is read under (below); west if not given
 *   file BYTES                   more bytes of the file (the directive may be repeated)
 *   want KEY<tab>TRANSLATION     the next entry a reader finds, in the order of the file; an
 *                                entry whose key comes twice is there twice. No `want` at all:
 *                                the file holds no entry
 *   probe WORD...                optional lookup probe words for manual vector inspection
 *
 * BYTES, KEY and TRANSLATION are written with these escapes and are otherwise taken as they
 * stand: \\ \t \n \r \v \f, \s (a space, for where one would not be seen), \xHH (a byte), and
 * \*N (the byte before it stands N times in all).
 */
#ifndef T_DICT_VECTORS_H
#define T_DICT_VECTORS_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pack/schema.h"
#include "text/dict_format.h"

#if defined(__GNUC__)
#  define VEC_UNUSED __attribute__((unused))
#else
#  define VEC_UNUSED
#endif

/* ---- alphabets ----------------------------------------------------------------------------- */

enum { VEC_WEST = 0, VEC_UTF8 = 1, VEC_NONE = 2 };

/* Western byte classes allowed in a dictionary file key: 0x20 to 0x7E, 0x80, 0x81, 0x85, 0x8A,
   0x8C, 0x93 to 0x9A, 0x9C, 0x9D, and 0xA0 to 0xFE. One byte per character; capitals map to
   their lowercase equivalents (including Latin-1 letters), sufficient for vector tests. */
static VEC_UNUSED void vec_alphabet_west(clarus_pk_char cs[256])
{
    memset(cs, 0, 256 * sizeof cs[0]);
    for (int b = 0; b < 256; b++) {
        bool ok = (b >= 0x20 && b <= 0x7E) || b == 0x80 || b == 0x81 || b == 0x85 || b == 0x8A ||
                  b == 0x8C || (b >= 0x93 && b <= 0x9A) || b == 0x9C || b == 0x9D ||
                  (b >= 0xA0 && b <= 0xFE);
        cs[b].scalar = (b < 0x80 || b >= 0xA0) ? (uint32_t)b : 0;
        cs[b].flags = ok ? CLARUS_CHF_DICT_OK : 0;
        cs[b].lower = (uint8_t)b;
        if ((b >= 'A' && b <= 'Z') || (b >= 0xC0 && b <= 0xDE && b != 0xD7)) {
            cs[b].lower = (uint8_t)(b + 0x20);
            cs[b].flags |= CLARUS_CHF_UPPER;
        }
        cs[b].base = cs[b].tidy = (uint8_t)b;
    }
}

/* An alphabet of our own making for a language whose published encoding is UTF-8: ASCII where
   ASCII is, and beside it a handful of letters at bytes of our choosing. One character it has
   may not stand in a dictionary (the soft hyphen), and most of Unicode it does not have. */
static VEC_UNUSED void vec_alphabet_utf8(clarus_pk_char cs[256])
{
    static const struct { uint8_t byte; uint32_t scalar; uint8_t lower; bool ok; } own[] = {
        { 0x80, 0x0105, 0x80, true },       /* a with ogonek            */
        { 0x81, 0x0142, 0x81, true },       /* l with stroke            */
        { 0x82, 0x017C, 0x82, true },       /* z with dot above         */
        { 0x83, 0x017B, 0x82, true },       /* its capital              */
        { 0xE9, 0x00E9, 0xE9, true },       /* e with acute             */
        { 0xAD, 0x00AD, 0xAD, false }       /* soft hyphen: no entry    */
    };

    memset(cs, 0, 256 * sizeof cs[0]);
    for (int b = 0; b < 0x80; b++) {
        cs[b].scalar = (uint32_t)b;
        cs[b].flags = (b >= 0x20 && b <= 0x7E) ? CLARUS_CHF_DICT_OK : 0;
        cs[b].lower = (uint8_t)((b >= 'A' && b <= 'Z') ? b + 0x20 : b);
        cs[b].base = cs[b].tidy = (uint8_t)b;
    }
    for (size_t i = 0; i < sizeof own / sizeof own[0]; i++) {
        cs[own[i].byte].scalar = own[i].scalar;
        cs[own[i].byte].flags = own[i].ok ? CLARUS_CHF_DICT_OK : 0;
        cs[own[i].byte].lower = own[i].lower;
    }
}

/* The alphabet and the encoding a case is read under. `store` is room for the table. */
static VEC_UNUSED const clarus_pk_char *vec_alphabet(int which, clarus_pk_char store[256], int *encoding)
{
    *encoding = which == VEC_UTF8 ? CLARUS_ENC_UTF8_MAPPED : CLARUS_ENC_CP1252;
    if (which == VEC_NONE)
        return NULL;
    if (which == VEC_UTF8)
        vec_alphabet_utf8(store);
    else
        vec_alphabet_west(store);
    return store;
}

/* ---- vector files -------------------------------------------------------------------------- */

typedef struct vec_bytes { uint8_t *p; size_t n; } vec_bytes;

typedef struct vec_want { vec_bytes key, tr; } vec_want;

typedef struct vec_case {
    char      id[48], where[48], diff[16];
    int       alphabet;
    vec_bytes file;
    vec_want *want;
    size_t    nwant;
    char      probe[8][80];
    size_t    nprobe;
} vec_case;

typedef struct vec_set { vec_case *c; size_t n; } vec_set;

static VEC_UNUSED int vec_put(vec_bytes *b, int byte)
{
    if ((b->n & (b->n + 1)) == 0) {         /* n is 2^k - 1: grow to 2^(k+1) */
        uint8_t *p = realloc(b->p, 2 * (b->n + 1));
        if (p == NULL)
            return -1;
        b->p = p;
    }
    b->p[b->n++] = (uint8_t)byte;
    return 0;
}

/* Appends s[0..n), unescaped, to *out. 0, or -1 with the reason in *why. */
static VEC_UNUSED int vec_unescape(const char *s, size_t n, vec_bytes *out, const char **why)
{
    for (size_t i = 0; i < n; i++) {
        int c = (unsigned char)s[i];
        if (c == '\\') {
            if (++i == n) { *why = "a backslash at the end"; return -1; }
            switch (s[i]) {
            case '\\': c = '\\'; break;
            case 't': c = '\t'; break;
            case 'n': c = '\n'; break;
            case 'r': c = '\r'; break;
            case 'v': c = '\v'; break;
            case 'f': c = '\f'; break;
            case 's': c = ' '; break;
            case 'x': {
                int v = 0;
                if (i + 2 >= n) { *why = "\\x wants two digits"; return -1; }
                for (int k = 1; k <= 2; k++) {
                    int h = (unsigned char)s[i + (size_t)k];
                    int d = h >= '0' && h <= '9' ? h - '0' : h >= 'a' && h <= 'f' ? h - 'a' + 10
                          : h >= 'A' && h <= 'F' ? h - 'A' + 10 : -1;
                    if (d < 0) { *why = "\\x wants two hexadecimal digits"; return -1; }
                    v = v * 16 + d;
                }
                i += 2;
                c = v;
                break;
            }
            case '*': {
                long count = 0;
                if (out->n == 0) { *why = "\\* with no byte before it"; return -1; }
                while (i + 1 < n && s[i + 1] >= '0' && s[i + 1] <= '9' && count < 100000)
                    count = count * 10 + (s[++i] - '0');
                if (count < 1 || count > 100000) { *why = "\\* wants a count from 1 to 100000"; return -1; }
                for (long k = 1; k < count; k++)
                    if (vec_put(out, out->p[out->n - 1]) != 0) { *why = "out of memory"; return -1; }
                continue;
            }
            default: *why = "an escape that does not exist"; return -1;
            }
        }
        if (vec_put(out, c) != 0) { *why = "out of memory"; return -1; }
    }
    return 0;
}

static VEC_UNUSED void vec_free(vec_set *set)
{
    for (size_t i = 0; i < set->n; i++) {
        vec_case *c = &set->c[i];
        for (size_t k = 0; k < c->nwant; k++) {
            free(c->want[k].key.p);
            free(c->want[k].tr.p);
        }
        free(c->want);
        free(c->file.p);
    }
    free(set->c);
    set->c = NULL;
    set->n = 0;
}

/* Reads a vector file, adding its cases to *set. 0, or -1 after saying on stderr what is wrong
   and where. */
static VEC_UNUSED int vec_load(const char *path, vec_set *set)
{
    FILE *f = fopen(path, "rb");
    static char line[8192];
    unsigned long lineno = 0;
    const char *why = NULL;
    vec_case *c = NULL;

    if (f == NULL) {
        fprintf(stderr, "%s: cannot be opened\n", path);
        return -1;
    }
    while (why == NULL && fgets(line, sizeof line, f) != NULL) {
        size_t n = strlen(line);
        const char *arg;

        lineno++;
        if (n == 0 || line[n - 1] != '\n') { why = "a line too long, or the last without a line feed"; break; }
        line[--n] = '\0';
        if (n == 0 || line[0] == '#')
            continue;
        arg = strchr(line, ' ');
        if (arg == NULL) { why = "a directive with nothing after it"; break; }
        arg++;
        if (strncmp(line, "case ", 5) == 0) {
            vec_case *all = realloc(set->c, (set->n + 1) * sizeof *all);
            if (all == NULL) { why = "out of memory"; break; }
            set->c = all;
            c = &set->c[set->n++];
            memset(c, 0, sizeof *c);
            if (sscanf(arg, "%47s %47s %15s", c->id, c->where, c->diff) < 2)
                why = "case wants an identifier and where its expectation comes from";
        } else if (c == NULL) {
            why = "a directive before the first case";
        } else if (strncmp(line, "alphabet ", 9) == 0) {
            if (strcmp(arg, "west") == 0) c->alphabet = VEC_WEST;
            else if (strcmp(arg, "utf8") == 0) c->alphabet = VEC_UTF8;
            else if (strcmp(arg, "none") == 0) c->alphabet = VEC_NONE;
            else why = "alphabet is west, utf8 or none";
        } else if (strncmp(line, "file ", 5) == 0) {
            vec_unescape(arg, strlen(arg), &c->file, &why);
        } else if (strncmp(line, "want ", 5) == 0) {
            const char *tab = strchr(arg, '\t');
            vec_want *all = realloc(c->want, (c->nwant + 1) * sizeof *all);
            if (all == NULL) { why = "out of memory"; break; }
            c->want = all;
            memset(&c->want[c->nwant], 0, sizeof c->want[0]);
            c->nwant++;
            if (tab == NULL)
                why = "want is a key, a tab and a translation";
            else if (vec_unescape(arg, (size_t)(tab - arg), &c->want[c->nwant - 1].key, &why) == 0)
                vec_unescape(tab + 1, strlen(tab + 1), &c->want[c->nwant - 1].tr, &why);
        } else if (strncmp(line, "probe ", 6) == 0) {
            int used = 0;
            while (why == NULL && sscanf(arg, " %79s%n", c->probe[c->nprobe], &used) == 1) {
                arg += used;
                if (++c->nprobe == 8 && arg[strspn(arg, " ")] != '\0')
                    why = "more than eight probes";
                if (c->nprobe == 8)
                    break;
            }
        } else {
            why = "an unknown directive";
        }
    }
    fclose(f);
    if (why != NULL) {
        fprintf(stderr, "%s:%lu: %s\n", path, lineno, why);
        return -1;
    }
    return 0;
}

/* The vector files, from the top of the checkout. */
static const char *const vec_files[] = {
    "tests/vectors/dict/lines-spec.vec",
    "tests/vectors/dict/lines-own.vec"
};
enum { VEC_NFILES = 2 };

/* ---- what a reader finds in a case's file ---------------------------------------------------- */

typedef struct vec_found {
    const clarus_pk_char *charset;
    int                encoding;
    vec_want          *entry;       /* as the reader met them, in order */
    size_t             n;
    bool               nomem;
} vec_found;

static VEC_UNUSED int vec_found_line(void *ctx, const uint8_t *line, size_t n, unsigned flags)
{
    vec_found *fd = ctx;
    clarus_dictfmt_entry e;
    vec_want *all;

    (void)flags;
    if (clarus_dictfmt_parse(line, n, fd->charset, fd->encoding, &e) != CLARUS_DL_ENTRY)
        return 0;
    if ((all = realloc(fd->entry, (fd->n + 1) * sizeof *all)) == NULL) {
        fd->nomem = true;
        return -1;
    }
    fd->entry = all;
    memset(&all[fd->n], 0, sizeof all[0]);
    for (size_t i = 0; i < e.kn; i++)
        if (vec_put(&all[fd->n].key, e.key[i]) != 0)
            fd->nomem = true;
    for (size_t i = 0; i < e.tn; i++)
        if (vec_put(&all[fd->n].tr, e.tr[i]) != 0)
            fd->nomem = true;
    fd->n++;
    return fd->nomem ? -1 : 0;
}

/* Reads bytes[0..n) as a dictionary file, handing the reader `step` bytes at a time (0: all at
   once). 0, or -1 if memory ran out. vec_found_free releases what it found. */
static VEC_UNUSED int vec_read(const uint8_t *bytes, size_t n, size_t step, vec_found *fd)
{
    clarus_dictfmt_reader r;

    fd->entry = NULL;
    fd->n = 0;
    fd->nomem = false;
    clarus_dictfmt_reader_init(&r);
    if (step == 0)
        step = n;
    for (size_t at = 0; at < n; at += step)
        if (clarus_dictfmt_reader_feed(&r, bytes + at, n - at < step ? n - at : step, vec_found_line, fd) != 0)
            return -1;
    return clarus_dictfmt_reader_end(&r, vec_found_line, fd) != 0 ? -1 : 0;
}

static VEC_UNUSED void vec_found_free(vec_found *fd)
{
    for (size_t i = 0; i < fd->n; i++) {
        free(fd->entry[i].key.p);
        free(fd->entry[i].tr.p);
    }
    free(fd->entry);
    fd->entry = NULL;
    fd->n = 0;
}

static VEC_UNUSED bool vec_same(const vec_bytes *a, const vec_bytes *b)
{
    return a->n == b->n && (a->n == 0 || memcmp(a->p, b->p, a->n) == 0);
}

#endif /* T_DICT_VECTORS_H */
