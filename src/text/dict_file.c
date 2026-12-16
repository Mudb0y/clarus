/*
 * text/dict_file.c -- dictionary files: reading one into a volume and writing a volume out.
 * Contract: text/dict.h.
 *
 * The format's rules are text/dict_format.h, which is also what the data compiler reads a
 * language's carried dictionary with. What is here is the file around them: opening it, reading
 * it to its end before the volume is touched, and writing it.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base/scratch.h"
#include "text/dict_format.h"
#include "text/dict_int.h"

/* The two characters of a search path. A platform whose lists are not colon-separated or whose
   directories are not divided by a slash alone says so when it compiles this file (build.zig
   adds the definitions to its flags); nothing here asks which platform it is. */
#ifndef CLARUS_DICT_PATH_LIST_SEP
#define CLARUS_DICT_PATH_LIST_SEP ':'
#endif
#ifndef CLARUS_DICT_PATH_DIR_SEPS
#define CLARUS_DICT_PATH_DIR_SEPS "/"
#endif

/* Opens the file directly, or searches $PATH if `path` contains no directory separator. */
static FILE *dict_open(const char *path)
{
    FILE *f = fopen(path, "rb");
    const char *list;
    size_t name_len = strlen(path);

    if (f != NULL || strpbrk(path, CLARUS_DICT_PATH_DIR_SEPS) != NULL || (list = getenv("PATH")) == NULL)
        return f;
    while (*list != '\0') {
        const char *end = strchr(list, CLARUS_DICT_PATH_LIST_SEP);
        size_t dir_len = end != NULL ? (size_t)(end - list) : strlen(list);
        if (dir_len != 0) {                         /* an empty element is the current directory */
            char *full = malloc(dir_len + 1 + name_len + 1);
            if (full == NULL)
                return NULL;
            memcpy(full, list, dir_len);
            full[dir_len] = CLARUS_DICT_PATH_DIR_SEPS[0];
            memcpy(full + dir_len + 1, path, name_len + 1);
            f = fopen(full, "rb");
            free(full);
            if (f != NULL)
                return f;
        }
        list += dir_len;
        if (*list != '\0')
            list++;
    }
    return NULL;
}

typedef struct dict_loading {
    const clarus_pk_char *charset;
    int                encoding;
    clarus_dictset_batch     batch;
    clarus_dictfmt_entry    *e;     /* room for the entry of a line (clarus_dictset_load's scratch) */
} dict_loading;

/* One line of the file: an entry for the batch, or nothing. */
static int dict_load_line(void *ctx, const uint8_t *line, size_t n, unsigned flags)
{
    dict_loading *ld = ctx;
    clarus_dictfmt_entry *e = ld->e;

    (void)flags;
    if (clarus_dictfmt_parse(line, n, ld->charset, ld->encoding, e) != CLARUS_DL_ENTRY)
        return 0;
    return clarus_dictset_batch_add(&ld->batch, e->key, e->kn, e->tr, e->tn);
}

/* clarus_dictset_load's line reader, read block and entry, on the scratch stack (base/scratch.h). */
struct load_tmp {
    clarus_dictfmt_reader reader;
    uint8_t               block[4096];
    clarus_dictfmt_entry  e;
};

static int load_with(clarus_dictset *d, int volume, unsigned volumes,
                     const char *path, const clarus_pk_char *charset, struct load_tmp *t)
{
    clarus_dictfmt_reader *reader = &t->reader;
    dict_loading ld;
    uint8_t *block = t->block;
    FILE *f;
    int rc = 0;
    bool unread;

    if (d == NULL || path == NULL || path[0] == '\0' ||
        clarus_dictset_volume_check(volume, volumes) != CLARUS_DICT_OK)
        return CLARUS_DICT_ACCESS;
    if ((f = dict_open(path)) == NULL)
        return CLARUS_DICT_ACCESS;

    ld.charset = charset;
    ld.encoding = clarus_dictset_encoding(d);
    ld.e = &t->e;
    clarus_dictset_batch_init(&ld.batch);
    clarus_dictfmt_reader_init(reader);
    for (;;) {
        size_t got = fread(block, 1, sizeof t->block, f);
        if (got != 0 && (rc = clarus_dictfmt_reader_feed(reader, block, got, dict_load_line, &ld)) != 0)
            break;
        if (got < sizeof t->block)
            break;
    }
    unread = ferror(f) != 0;                        /* a directory, on a system that opens one */
    fclose(f);
    if (rc == 0 && !unread)
        rc = clarus_dictfmt_reader_end(reader, dict_load_line, &ld);
    if (unread || rc != 0) {
        clarus_dictset_batch_free(&ld.batch);
        return unread ? CLARUS_DICT_ACCESS : CLARUS_DICT_NOMEM;
    }
    return clarus_dictset_apply(d, volume, &ld.batch);
}

int clarus_dictset_load(clarus_dictset *d, int volume, unsigned volumes,
                  const char *path, const clarus_pk_char *charset)
{
    size_t mark = clarus_scratch_mark();
    struct load_tmp *t = CLARUS_SCRATCH_NEW(struct load_tmp, 1);
    int rc = t != NULL ? load_with(d, volume, volumes, path, charset, t) : CLARUS_DICT_NOMEM;

    clarus_scratch_release(mark);
    return rc;
}

int clarus_dictset_save(clarus_dictset *d, int volume, unsigned volumes, const char *path)
{
    clarus_buf key = CLARUS_BUF_INIT, tr = CLARUS_BUF_INIT;
    uint32_t cursor = 0;
    FILE *f;
    int rc;

    if (d == NULL || path == NULL || path[0] == '\0' ||
        clarus_dictset_volume_check(volume, volumes) != CLARUS_DICT_OK)
        return CLARUS_DICT_ACCESS;
    /* Text mode: where the platform's text files end their lines CR LF, so does this one. */
    if ((f = fopen(path, "w")) == NULL)
        return CLARUS_DICT_ACCESS;
    for (;;) {
        clarus_buf_clear(&key);
        clarus_buf_clear(&tr);
        if ((rc = clarus_dictset_walk(d, volume, volumes, &cursor, &key, &tr)) != CLARUS_DICT_OK)
            break;
        if (fwrite(key.p, 1, key.len, f) != key.len || fputc('\t', f) == EOF ||
            fwrite(tr.p, 1, tr.len, f) != tr.len || fputc('\n', f) == EOF) {
            rc = CLARUS_DICT_ACCESS;
            break;
        }
    }
    if (rc == CLARUS_DICT_NO_ENTRY)
        rc = CLARUS_DICT_OK;
    if (fclose(f) != 0 && rc == CLARUS_DICT_OK)
        rc = CLARUS_DICT_ACCESS;
    clarus_buf_free(&key);
    clarus_buf_free(&tr);
    return rc;
}
