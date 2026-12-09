/*
 * tools/datac/kind_charset.c -- kind `charset`: the language's 8-bit alphabet. Its files differ
 * in origin and are merged here, column by column: charset.tsv (classes, small and base letters,
 * from the code page and the Unicode character data) and charset-tidy.tsv (what input tidying
 * turns a byte into. Writes the section "charset"
 * (pack/schema.h clarus_pk_char, 256 entries). Grammar: docs/FORMATS.md.
 */
#include <string.h>

#include "datac_int.h"

static const char *const column_name[] = { "scalar", "class", "flags", "lower", "base", "tidy", NULL };
enum { C_SCALAR, C_CLASS, C_FLAGS, C_LOWER, C_BASE, C_TIDY, C_N };

static const char *const flag_name[] = { "upper", "own", "dict", NULL };

static bool byte_value(const char *s, int *out)
{
    long long v;

    if (!clarus_datac_int(s, 0, 255, &v))
        return false;
    *out = (int)v;
    return true;
}

static void cell(clarus_datac *dc, const clarus_datac_file *f, int line, int col, char *text, clarus_pk_char *c)
{
    long long v;
    int b;

    switch (col) {
    case C_SCALAR:
        if (strcmp(text, "-") == 0) {
            c->scalar = 0;
        } else if (text[0] == 'U' && text[1] == '+' && strlen(text) <= 8 && text[2] != '-' &&
                   text[2] != '+') {
            char hex[12] = "0x";

            memcpy(hex + 2, text + 2, strlen(text + 2) + 1);
            if (!clarus_datac_int(hex, 1, 0x10FFFF, &v) || (v >= 0xD800 && v <= 0xDFFF))
                clarus_datac_error(dc, f, line, "'%s' is not a Unicode scalar value", text);
            else
                c->scalar = (uint32_t)v;
        } else {
            clarus_datac_error(dc, f, line, "a scalar is written U+0041, or - for a byte that stands for none");
        }
        break;
    case C_CLASS:
        b = dc_name_find(dc_charclass_name, text);
        if (b < 0)
            clarus_datac_error(dc, f, line, "'%s' is not a class of character (other, space, letter, "
                            "digit, mark, symbol)", text);
        else
            c->klass = (uint8_t)b;
        break;
    case C_FLAGS: {
        char *w[4];
        int n = clarus_datac_words(text, w, 4);

        c->flags = 0;
        if (n < 1) {
            clarus_datac_error(dc, f, line, "flags are upper, own and dict, or - for none");
        } else if (!(n == 1 && strcmp(w[0], "-") == 0)) {
            for (int i = 0; i < n; i++) {
                b = dc_name_find(flag_name, w[i]);
                if (b < 0)
                    clarus_datac_error(dc, f, line, "'%s' is not a flag of a character (upper, own, dict)", w[i]);
                else
                    c->flags |= (uint8_t)(1u << b);
            }
        }
        break;
    }
    default:
        if (!byte_value(text, &b)) {
            clarus_datac_error(dc, f, line, "%s is a byte, written 0x00 to 0xFF", column_name[col]);
        } else if (col == C_LOWER) {
            c->lower = (uint8_t)b;
        } else if (col == C_BASE) {
            c->base = (uint8_t)b;
        } else {
            c->tidy = (uint8_t)b;
        }
        break;
    }
}

static int compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    clarus_pk_char *cs = dc->charset;
    uint8_t given[256];                 /* a bit per column: which file rows have said */
    int errors = clarus_datac_errors(dc);

    memset(given, 0, sizeof given);
    memset(cs, 0, sizeof dc->charset);
    for (int b = 0; b < 256; b++)
        cs[b].lower = cs[b].base = cs[b].tidy = (uint8_t)b;

    for (int i = 0; i < nfile; i++) {
        clarus_datac_file *f = file[i];
        int col[C_N], ncol = -1;

        for (int j = 0; j < f->nline; j++) {
            clarus_datac_line *l = &f->line[j];
            char *fld[C_N + 2];
            int n, byte;

            if (clarus_datac_skip(l))
                continue;
            n = clarus_datac_split(l->text, fld, C_N + 2);
            if (ncol < 0) {             /* the row that names the columns */
                if (n < 2 || strcmp(fld[0], "byte") != 0) {
                    clarus_datac_error(dc, f, l->no, "the first row names the columns: 'byte' and one or "
                                    "more of scalar, class, flags, lower, base, tidy");
                    break;
                }
                ncol = n - 1;
                for (int k = 0; k < ncol; k++) {
                    col[k] = dc_name_find(column_name, fld[k + 1]);
                    if (col[k] < 0)
                        clarus_datac_error(dc, f, l->no, "'%s' is not a column of the alphabet", fld[k + 1]);
                    for (int m = 0; m < k; m++)
                        if (col[m] == col[k] && col[k] >= 0)
                            clarus_datac_error(dc, f, l->no, "column '%s' is named twice", fld[k + 1]);
                }
                continue;
            }
            if (n != ncol + 1) {
                clarus_datac_error(dc, f, l->no, "a row has the byte and %d more fields, as the first row says", ncol);
                continue;
            }
            if (!byte_value(fld[0], &byte)) {
                clarus_datac_error(dc, f, l->no, "'%s' is not a byte (0x00 to 0xFF)", fld[0]);
                continue;
            }
            for (int k = 0; k < ncol; k++) {
                if (col[k] < 0)
                    continue;
                if ((given[byte] >> col[k]) & 1) {
                    clarus_datac_error(dc, f, l->no, "byte 0x%02X already has its %s", byte, column_name[col[k]]);
                    continue;
                }
                given[byte] |= (uint8_t)(1u << col[k]);
                cell(dc, f, l->no, col[k], fld[k + 1], &cs[byte]);
            }
        }
    }
    /* Recoding out goes from a scalar to its byte, so no scalar may have two. */
    for (int a = 0; a < 256; a++)
        for (int b = a + 1; b < 256 && cs[a].scalar != 0; b++)
            if (cs[b].scalar == cs[a].scalar)
                clarus_datac_error(dc, file[nfile - 1], 0, "bytes 0x%02X and 0x%02X both stand for U+%04X",
                                a, b, (unsigned)cs[a].scalar);
    if (clarus_datac_errors(dc) != errors)
        return -1;
    dc->has_charset = true;
    return clarus_datac_emit(dc, "charset", cs, sizeof dc->charset, 256, CLARUS_PK_LAYOUT);
}

static void dump(const clarus_pack *p, const char *arg)
{
    const clarus_pk_dirent *d = clarus_pack_find(p, "charset");
    const clarus_pk_char *cs;

    (void)arg;
    if (d == NULL || d->size != 256 * sizeof *cs)
        return;
    cs = clarus_pack_data(p, d);
    printf("byte\tscalar\tclass\tflags\tlower\tbase\ttidy\n");
    for (int b = 0; b < 256; b++) {
        const clarus_pk_char *c = &cs[b];
        const char *sep = "";

        /* A byte nothing was said of is not printed: it reads back as the default it was given. */
        if (c->scalar == 0 && c->klass == 0 && c->flags == 0 && c->lower == b && c->base == b && c->tidy == b)
            continue;
        printf("0x%02X\t", b);
        if (c->scalar != 0)
            printf("U+%04X", (unsigned)c->scalar);
        else
            printf("-");
        printf("\t%s\t", c->klass <= CLARUS_CH_SYMBOL ? dc_charclass_name[c->klass] : "?");
        for (int k = 0; flag_name[k] != NULL; k++)
            if ((c->flags >> k) & 1) {
                printf("%s%s", sep, flag_name[k]);
                sep = " ";
            }
        printf("%s\t0x%02X\t0x%02X\t0x%02X\n", *sep == '\0' ? "-" : "", c->lower, c->base, c->tidy);
    }
}

const clarus_datac_kind clarus_datac_kind_charset = { "charset", CLARUS_DP_ALPHABET, compile, dump };
