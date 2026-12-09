/*
 * tools/datac/kind_table.c -- kind `table`: a table a language's own code reads (text-*.tsv), and
 * the SSML reader's table of a language (ssml-ipa.tsv). Writes one section "table/<name>" for
 * each table (pack/schema.h clarus_pk_table): rows of fields, sorted by the first.
 * Grammar: docs/FORMATS.md.
 */
#include <stdlib.h>
#include <string.h>

#include "datac_int.h"

typedef struct row {
    uint8_t **cell;         /* ncol strings */
    size_t   *len;
    int       order;        /* where the row stood, to keep rows with one key in their order */
} row;

/* The table a file belongs to: the name on its kind line, or else its file name without the
   extension and without what stands before the first hyphen ("text-abbr.tsv" is "abbr"). */
static const char *table_name(clarus_datac *dc, const clarus_datac_file *f)
{
    const char *dash, *dot;
    char *name;
    size_t n;

    if (f->kind_arg != NULL)
        return f->kind_arg;
    dash = strchr(f->base, '-');
    name = clarus_datac_strdup(dc, dash != NULL ? dash + 1 : f->base);
    dot = strrchr(name, '.');
    n = dot != NULL ? (size_t)(dot - name) : strlen(name);
    name[n] = '\0';
    return name;
}

static bool name_ok(const char *s)
{
    size_t n = strlen(s);

    return n >= 1 && n <= CLARUS_PACK_NAME_N - 1 - 6 &&
           strspn(s, "abcdefghijklmnopqrstuvwxyz0123456789-") == n;
}

static int by_key(const void *a, const void *b)
{
    const row *x = a, *y = b;
    size_t n = x->len[0] < y->len[0] ? x->len[0] : y->len[0];
    int c = memcmp(x->cell[0], y->cell[0], n);

    if (c != 0)
        return c;
    if (x->len[0] != y->len[0])
        return x->len[0] < y->len[0] ? -1 : 1;
    return x->order - y->order;
}

/* Compiles the files of one table: file[i] for which name[i] is `want`. */
static void one_table(clarus_datac *dc, clarus_datac_file *const *file, const char *const *name, int nfile,
                      const char *want)
{
    char section[CLARUS_PACK_NAME_N];
    row *r;
    int nrow = 0, cap = 0, ncol = 0;
    size_t pool = 0, size, at;
    uint8_t *out;
    clarus_pk_table *t;
    clarus_pk_cell *cell;

    for (int i = 0; i < nfile; i++)
        if (strcmp(name[i], want) == 0)
            cap += file[i]->nline;
    r = clarus_datac_alloc(dc, (size_t)(cap + 1) * sizeof *r);
    for (int i = 0; i < nfile; i++) {
        clarus_datac_file *f = file[i];

        if (strcmp(name[i], want) != 0)
            continue;
        for (int j = 0; j < f->nline; j++) {
            clarus_datac_line *l = &f->line[j];
            char **fld;
            int n = 1;
            bool ok = true;

            if (clarus_datac_skip(l))
                continue;
            for (const char *c = l->text; *c != '\0'; c++)
                if (*c == '\t')
                    n++;
            if (ncol == 0)
                ncol = n;
            if (n != ncol) {
                clarus_datac_error(dc, f, l->no, "the row has %d fields and the table has %d", n, ncol);
                continue;
            }
            fld = clarus_datac_alloc(dc, (size_t)n * sizeof *fld);
            clarus_datac_split(l->text, fld, n);
            r[nrow].cell = clarus_datac_alloc(dc, (size_t)n * sizeof *r[nrow].cell);
            r[nrow].len = clarus_datac_alloc(dc, (size_t)n * sizeof *r[nrow].len);
            r[nrow].order = nrow;
            for (int k = 0; k < n; k++) {
                size_t room = strlen(fld[k]) + 1;
                int len;

                r[nrow].cell[k] = clarus_datac_alloc(dc, room);
                len = clarus_datac_unescape(fld[k], r[nrow].cell[k], room);
                if (len < 0) {
                    clarus_datac_error(dc, f, l->no, "field %d has a bad escape (\\\\ \\t \\n \\s \\xHH)", k + 1);
                    ok = false;
                    break;
                }
                r[nrow].len[k] = (size_t)len;
                pool += (size_t)len + 1;
            }
            if (ok)
                nrow++;
        }
    }
    qsort(r, (size_t)nrow, sizeof *r, by_key);

    size = sizeof *t + (size_t)nrow * (size_t)ncol * sizeof *cell + pool;
    if (size > 0x7FFFFFFFu) {
        clarus_datac_error(dc, NULL, 0, "table '%s' is too large for a pack", want);
        return;
    }
    out = clarus_datac_alloc(dc, size);
    t = (clarus_pk_table *)(void *)out;
    cell = (clarus_pk_cell *)(void *)(out + sizeof *t);
    t->nrow = (uint32_t)nrow;
    t->ncol = (uint32_t)ncol;
    t->cells = sizeof *t;
    t->pool = (uint32_t)(sizeof *t + (size_t)nrow * (size_t)ncol * sizeof *cell);
    at = 0;
    for (int i = 0; i < nrow; i++)
        for (int k = 0; k < ncol; k++) {
            cell[(size_t)i * (size_t)ncol + (size_t)k].off = (uint32_t)at;
            cell[(size_t)i * (size_t)ncol + (size_t)k].len = (uint32_t)r[i].len[k];
            memcpy(out + t->pool + at, r[i].cell[k], r[i].len[k]);
            at += r[i].len[k] + 1;      /* a zero after every string */
        }
    snprintf(section, sizeof section, "table/%s", want);
    clarus_datac_emit(dc, section, out, size, (uint32_t)nrow, CLARUS_PK_LAYOUT);
}

static int compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    int errors = clarus_datac_errors(dc);
    const char **name = clarus_datac_alloc(dc, (size_t)nfile * sizeof *name);

    for (int i = 0; i < nfile; i++) {
        name[i] = table_name(dc, file[i]);
        if (!name_ok(name[i]))
            clarus_datac_error(dc, file[i], 0, "'%s' cannot name a table: 1 to %d of a-z, 0-9 and '-' "
                            "(say '#: kind table NAME', or name the file <word>-NAME.tsv)",
                            name[i], CLARUS_PACK_NAME_N - 1 - 6);
    }
    if (clarus_datac_errors(dc) != errors)
        return -1;
    for (int i = 0; i < nfile; i++) {
        bool first = true;

        for (int k = 0; k < i; k++)
            if (strcmp(name[k], name[i]) == 0)
                first = false;
        if (first)
            one_table(dc, file, name, nfile, name[i]);
    }
    return clarus_datac_errors(dc) != errors ? -1 : 0;
}

static void dump_one(const clarus_pack *p, const clarus_pk_dirent *d)
{
    const uint8_t *base = clarus_pack_data(p, d);
    const clarus_pk_table *t = (const clarus_pk_table *)(const void *)base;
    const clarus_pk_cell *cell;

    if (d->size < sizeof *t || t->cells > d->size || t->pool > d->size ||
        (uint64_t)t->nrow * t->ncol > (d->size - t->cells) / sizeof *cell)
        return;
    cell = (const clarus_pk_cell *)(const void *)(base + t->cells);
    for (uint32_t i = 0; i < t->nrow; i++) {
        for (uint32_t k = 0; k < t->ncol; k++) {
            const clarus_pk_cell *c = &cell[(size_t)i * t->ncol + k];

            if (k > 0)
                printf("\t");
            if (c->off <= d->size - t->pool && c->len <= d->size - t->pool - c->off)
                dc_print_escaped(stdout, (const char *)base + t->pool + c->off, c->len);
        }
        printf("\n");
    }
}

static void dump(const clarus_pack *p, const char *arg)
{
    for (uint32_t i = 0; i < p->nsection; i++) {
        const clarus_pk_dirent *d = clarus_pack_at(p, i);

        if (strncmp(d->name, "table/", 6) != 0)
            continue;
        if (arg == NULL)
            printf("# %s\n", d->name);
        else if (strcmp(d->name + 6, arg) != 0)
            continue;
        dump_one(p, d);
    }
}

const clarus_datac_kind clarus_datac_kind_table = { "table", CLARUS_DP_TABLES, compile, dump };
