/*
 * tools/datac/kind_codes.c -- kind `codes`: symbolic names for segment/linguistic category codes
 * and their numeric values. Writes the section "codes" (pack/schema.h clarus_pk_code), ordered by
 * column then name.
 *
 * Two files of one kind are merged here: codes-core.tsv, the rows shared code reads by a
 * reserved name, and codes.tsv, the language's own. A row's column is one of the valid code/level
 * columns, a row maps a category's number, and there are CLARUS_CODE_ROWS_MAX rows at most.
 * Grammar: docs/FORMATS.md.
 */
#include <stdlib.h>
#include <string.h>

#include "datac_int.h"

/* The file that holds the reserved rows, and no others. */
#define CORE_FILE "codes-core.tsv"

/* The rows shared code reads by name (pack/schema.h, RESERVED NAMES): the whole list. */
static const struct { const char *column, *name; } reserved[] = {
    { "w_accent", CLARUS_CODE_NUCLEAR_MIN },
    { "w_accent", CLARUS_CODE_ACCENT_MIN }
};

static int by_column_name(const void *a, const void *b)
{
    const clarus_pk_code *x = a, *y = b;
    int c = strncmp(x->column, y->column, sizeof x->column);

    return c != 0 ? c : strncmp(x->name, y->name, sizeof x->name);
}

static bool word_ok(const char *s, size_t cap)
{
    size_t n = strlen(s);

    if (n == 0 || n >= cap)
        return false;
    for (size_t i = 0; i < n; i++)
        if ((unsigned char)s[i] <= ' ' || (unsigned char)s[i] >= 0x7F)
            return false;
    return true;
}

/* One of the tool's code and level columns (CLARUS_CODE_COLUMNS, a list of words). */
static bool column_ok(const char *s)
{
    size_t n = strlen(s);

    for (const char *c = CLARUS_CODE_COLUMNS; *c != '\0';) {
        size_t w = strcspn(c, " ");

        if (w == n && memcmp(c, s, n) == 0)
            return true;
        c += w + strspn(c + w, " ");
    }
    return false;
}

static int compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    int errors = clarus_datac_errors(dc);
    clarus_pk_code *code;
    int n = 0, cap = 0;

    for (int i = 0; i < nfile; i++)
        cap += file[i]->nline;
    code = clarus_datac_alloc(dc, (size_t)(cap + 1) * sizeof *code);
    dc->code = code;
    dc->ncode = 0;
    for (int i = 0; i < nfile; i++) {
        clarus_datac_file *f = file[i];
        bool core = strcmp(f->base, CORE_FILE) == 0;

        for (int j = 0; j < f->nline; j++) {
            clarus_datac_line *l = &f->line[j];
            char *fld[5];
            long long v;
            int32_t was;
            bool is_reserved = false, name_reserved = false;

            if (clarus_datac_skip(l))
                continue;
            if (clarus_datac_split(l->text, fld, 5) != 4 || fld[3][0] == '\0') {
                clarus_datac_error(dc, f, l->no, "a row is the tool's column, our name for the category, "
                                "the number the tool prints, and the text that shows it");
                continue;
            }
            if (!word_ok(fld[0], sizeof code->column) || !word_ok(fld[1], sizeof code->name)) {
                clarus_datac_error(dc, f, l->no, "a column is 1 to %d printable characters and a name 1 to %d, "
                                "without spaces", (int)sizeof code->column - 1, (int)sizeof code->name - 1);
                continue;
            }
            if (!column_ok(fld[0])) {
                clarus_datac_error(dc, f, l->no, "'%s' is not one of the segment tool's code and level columns "
                                "(%s): a row is a category's number and nothing else", fld[0], CLARUS_CODE_COLUMNS);
                continue;
            }
            for (size_t k = 0; k < CLARUS_COUNT(reserved); k++) {
                name_reserved = name_reserved || strcmp(fld[1], reserved[k].name) == 0;
                is_reserved = is_reserved ||
                              (strcmp(fld[0], reserved[k].column) == 0 && strcmp(fld[1], reserved[k].name) == 0);
            }
            if (core && !is_reserved) {
                clarus_datac_error(dc, f, l->no, "'%s' of column '%s' is not a row shared code reads: " CORE_FILE
                                " holds the reserved rows (src/pack/schema.h) and a language's own go "
                                "into codes.tsv", fld[1], fld[0]);
                continue;
            }
            if (!core && is_reserved) {
                clarus_datac_error(dc, f, l->no, "'%s' of column '%s' is a reserved row: it belongs in "
                                CORE_FILE ", not here", fld[1], fld[0]);
                continue;
            }
            if (!core && (name_reserved || strncmp(fld[1], "clarus-", 7) == 0)) {
                clarus_datac_error(dc, f, l->no, "name '%s' is reserved: a language's own names neither begin "
                                "with 'clarus-' nor repeat a reserved name", fld[1]);
                continue;
            }
            if (!clarus_datac_int(fld[2], INT32_MIN, INT32_MAX, &v)) {
                clarus_datac_error(dc, f, l->no, "'%s' is not a whole number", fld[2]);
                continue;
            }
            if (clarus_datac_code(dc, fld[0], fld[1], &was)) {
                clarus_datac_error(dc, f, l->no, "category '%s' of column '%s' is given twice: a row stands "
                                "in one file, once", fld[1], fld[0]);
                continue;
            }
            if (n == CLARUS_CODE_ROWS_MAX) {
                clarus_datac_error(dc, f, l->no, "more than %d rows: the plan has a handful of categories, "
                                "and this kind holds nothing else", CLARUS_CODE_ROWS_MAX);
                break;
            }
            memcpy(code[n].column, fld[0], strlen(fld[0]));
            memcpy(code[n].name, fld[1], strlen(fld[1]));
            code[n].number = (int32_t)v;
            dc->ncode = ++n;
        }
    }
    if (clarus_datac_errors(dc) != errors)
        return -1;
    /* the nuclear level is an accent, so the least level that counts as one cannot be above it */
    {
        int32_t nuclear, accent;

        if (clarus_datac_code(dc, "w_accent", CLARUS_CODE_NUCLEAR_MIN, &nuclear) &&
            clarus_datac_code(dc, "w_accent", CLARUS_CODE_ACCENT_MIN, &accent) && accent > nuclear) {
            clarus_datac_error(dc, NULL, 0, "'" CLARUS_CODE_ACCENT_MIN "' of column 'w_accent' is %d, "
                            "above '" CLARUS_CODE_NUCLEAR_MIN "' (%d): the nuclear level is an accent",
                            (int)accent, (int)nuclear);
            return -1;
        }
    }
    qsort(code, (size_t)n, sizeof *code, by_column_name);
    return clarus_datac_emit(dc, "codes", code, (size_t)n * sizeof *code, (uint32_t)n, CLARUS_PK_LAYOUT);
}

static void dump(const clarus_pack *p, const char *arg)
{
    const clarus_pk_dirent *d = clarus_pack_find(p, "codes");
    const clarus_pk_code *c;

    (void)arg;
    if (d == NULL || d->size != (size_t)d->count * sizeof *c)
        return;
    c = clarus_pack_data(p, d);
    /* The text that shows each number stays in the source file: the pack holds the first three
       fields of a row. */
    for (uint32_t i = 0; i < d->count; i++)
        printf("%.*s\t%.*s\t%d\n", (int)sizeof c[i].column, c[i].column, (int)sizeof c[i].name, c[i].name,
               (int)c[i].number);
}

const clarus_datac_kind clarus_datac_kind_codes = { "codes", CLARUS_DP_TABLES, compile, dump };
