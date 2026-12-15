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

static size_t uleb_size(uint32_t v)
{
    size_t n = 1;

    while (v >= 0x80u) {
        v >>= 7u;
        n++;
    }
    return n;
}

static size_t put_uleb(uint8_t *p, uint32_t v)
{
    size_t n = 0;

    while (v >= 0x80u) {
        p[n++] = (uint8_t)((v & 0x7Fu) | 0x80u);
        v >>= 7u;
    }
    p[n++] = (uint8_t)v;
    return n;
}

static void put16(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8u);
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8u);
    p[2] = (uint8_t)(v >> 16u);
    p[3] = (uint8_t)(v >> 24u);
}

typedef struct col_plan {
    uint8_t   mode;
    uint8_t   param;
    uint16_t  nuniq;
    uint32_t *uniq_row;         /* DICT: first row index for each unique id 0..nuniq-1 */
    uint16_t *row_id;           /* DICT: unique id per row 0..nrow-1                   */
    size_t    idx_size;
    size_t    data_size;
    size_t    pool_size;
} col_plan;

static void plan_column(const row *r, int nrow, int col, col_plan *cp)
{
    uint64_t fixed_sz = UINT64_MAX, dict_sz = UINT64_MAX, blocked_sz = 0;
    size_t first_len = nrow > 0 ? r[0].len[col] : 0;
    bool all_same_len = nrow > 0 && first_len <= 65535u;
    size_t stream_sz = 0;
    uint32_t nblocks = nrow > 0 ? (uint32_t)(((uint64_t)nrow + 15u) >> 4u) : 0;

    memset(cp, 0, sizeof *cp);
    for (int i = 0; i < nrow; i++) {
        size_t l = r[i].len[col];
        if (l != first_len)
            all_same_len = false;
        stream_sz += uleb_size((uint32_t)l) + l;
    }
    if (all_same_len)
        fixed_sz = (uint64_t)nrow * first_len;
    blocked_sz = (uint64_t)nblocks * 4u + stream_sz;

    /* Try dictionary encoding up to 65535 unique values. */
    uint32_t *uniq_row = NULL;
    uint16_t *row_id = NULL;
    uint32_t nuniq = 0;
    size_t uniq_pool = 0;
    uint8_t dict_bits = 16;
    if (nrow > 0) {
        size_t hcap = 16;
        uint32_t *htab;
        uint32_t ucap = 16;
        bool too_many = false;

        htab = malloc(hcap * sizeof *htab);
        uniq_row = malloc(ucap * sizeof *uniq_row);
        row_id = malloc((size_t)nrow * sizeof *row_id);
        if (htab == NULL || uniq_row == NULL || row_id == NULL) {
            fprintf(stderr, "clarus-datac: out of memory\n");
            exit(3);
        }
        memset(htab, 0xFF, hcap * sizeof *htab);
        for (int i = 0; i < nrow; i++) {
            const uint8_t *s = r[i].cell[col];
            size_t slen = r[i].len[col];
            uint32_t h = clarus_pack_hash(s, slen, CLARUS_FNV_SEED);
            uint32_t mask = (uint32_t)(hcap - 1u);
            uint32_t slot = h & mask;
            uint32_t id = UINT32_MAX;

            for (;;) {
                uint32_t cur = htab[slot];
                if (cur == UINT32_MAX)
                    break;
                uint32_t ur = uniq_row[cur];
                if (r[ur].len[col] == slen && (slen == 0 || memcmp(r[ur].cell[col], s, slen) == 0)) {
                    id = cur;
                    break;
                }
                slot = (slot + 1u) & mask;
            }
            if (id == UINT32_MAX) {
                if (nuniq == 65535u) {
                    too_many = true;
                    break;
                }
                if (nuniq == ucap) {
                    ucap *= 2u;
                    uniq_row = dc_grow(uniq_row, ucap * sizeof *uniq_row);
                }
                if ((size_t)(nuniq + 1u) * 2u >= hcap) {
                    size_t ncap = hcap * 2u;
                    uint32_t *ntab = malloc(ncap * sizeof *ntab);
                    if (ntab == NULL) {
                        fprintf(stderr, "clarus-datac: out of memory\n");
                        exit(3);
                    }
                    memset(ntab, 0xFF, ncap * sizeof *ntab);
                    for (uint32_t u = 0; u < nuniq; u++) {
                        uint32_t ur = uniq_row[u];
                        uint32_t uh = clarus_pack_hash(r[ur].cell[col], r[ur].len[col], CLARUS_FNV_SEED);
                        uint32_t ns = uh & (uint32_t)(ncap - 1u);
                        while (ntab[ns] != UINT32_MAX)
                            ns = (ns + 1u) & (uint32_t)(ncap - 1u);
                        ntab[ns] = u;
                    }
                    free(htab);
                    htab = ntab;
                    hcap = ncap;
                    mask = (uint32_t)(hcap - 1u);
                    slot = h & mask;
                    while (htab[slot] != UINT32_MAX)
                        slot = (slot + 1u) & mask;
                }
                id = nuniq++;
                uniq_row[id] = (uint32_t)i;
                htab[slot] = id;
                uniq_pool += slen;
            }
            row_id[i] = (uint16_t)id;
        }
        free(htab);
        if (!too_many && nuniq > 0) {
            uint64_t idx_bytes;
            if (nuniq == 1u)       dict_bits = 0;
            else if (nuniq <= 2u)  dict_bits = 1;
            else if (nuniq <= 4u)  dict_bits = 2;
            else if (nuniq <= 16u) dict_bits = 4;
            else if (nuniq <= 256u) dict_bits = 8;
            else                   dict_bits = 16;
            idx_bytes = dict_bits == 0 ? 0 :
                        dict_bits == 16 ? (uint64_t)nrow * 2u :
                        ((uint64_t)nrow * dict_bits + 7u) / 8u;
            dict_sz = idx_bytes + (uint64_t)(nuniq + 1u) * 4u + uniq_pool;
        }
    }

    if (fixed_sz <= dict_sz && fixed_sz <= blocked_sz) {
        free(uniq_row);
        free(row_id);
        cp->mode = CLARUS_PK_COL_FIXED;
        cp->param = 0;
        cp->nuniq = (uint16_t)first_len;
        cp->data_size = (size_t)fixed_sz;
    } else if (dict_sz < blocked_sz) {
        cp->mode = CLARUS_PK_COL_DICT;
        cp->param = dict_bits;
        cp->nuniq = (uint16_t)nuniq;
        cp->uniq_row = uniq_row;
        cp->row_id = row_id;
        cp->idx_size = dict_bits == 0 ? 0 :
                       dict_bits == 16 ? (size_t)nrow * 2u :
                       ((size_t)nrow * dict_bits + 7u) / 8u;
        cp->data_size = (size_t)(nuniq + 1u) * 4u;
        cp->pool_size = uniq_pool;
    } else {
        free(uniq_row);
        free(row_id);
        cp->mode = CLARUS_PK_COL_BLOCKED;
        cp->param = 4;
        cp->nuniq = 0;
        cp->idx_size = (size_t)nblocks * 4u;
        cp->data_size = stream_sz;
    }
}

/* Compiles the files of one table: file[i] for which name[i] is `want`. */
static void one_table(clarus_datac *dc, clarus_datac_file *const *file, const char *const *name, int nfile,
                      const char *want)
{
    char section[CLARUS_PACK_NAME_N];
    row *r;
    col_plan *plans;
    int nrow = 0, cap = 0, ncol = 0;
    uint64_t size;
    size_t at;
    uint8_t *out;
    clarus_pk_table *t;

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
            }
            if (ok)
                nrow++;
        }
    }
    qsort(r, (size_t)nrow, sizeof *r, by_key);

    plans = calloc((size_t)(ncol > 0 ? ncol : 1), sizeof *plans);
    if (plans == NULL) {
        fprintf(stderr, "clarus-datac: out of memory\n");
        exit(3);
    }
    size = sizeof *t + (uint64_t)ncol * sizeof(clarus_pk_col);
    for (int c = 0; c < ncol; c++) {
        plan_column(r, nrow, c, &plans[c]);
        size += (uint64_t)plans[c].idx_size + plans[c].data_size + plans[c].pool_size;
    }
    if (size > 0x7FFFFFFFu) {
        for (int c = 0; c < ncol; c++) {
            free(plans[c].uniq_row);
            free(plans[c].row_id);
        }
        free(plans);
        clarus_datac_error(dc, NULL, 0, "table '%s' is too large for a pack", want);
        return;
    }
    out = clarus_datac_alloc(dc, (size_t)size);
    t = (clarus_pk_table *)(void *)out;
    t->nrow = (uint32_t)nrow;
    t->ncol = (uint32_t)ncol;
    t->cells = CLARUS_PK_TABLE_V2;
    t->pool = (uint32_t)sizeof *t;
    at = sizeof *t + (size_t)ncol * sizeof(clarus_pk_col);
    for (int c = 0; c < ncol; c++) {
        const col_plan *cp = &plans[c];
        uint8_t *cd = out + t->pool + (size_t)c * sizeof(clarus_pk_col);
        uint32_t idx_off = 0, data_off = 0, pool_off = 0;

        if (cp->mode == CLARUS_PK_COL_FIXED) {
            data_off = (uint32_t)at;
            for (int i = 0; i < nrow; i++) {
                if (cp->nuniq > 0)
                    memcpy(out + at, r[i].cell[c], cp->nuniq);
                at += cp->nuniq;
            }
        } else if (cp->mode == CLARUS_PK_COL_DICT) {
            uint32_t poff = 0;
            idx_off = (uint32_t)at;
            if (cp->param == 8) {
                for (int i = 0; i < nrow; i++)
                    out[at + (size_t)i] = (uint8_t)cp->row_id[i];
            } else if (cp->param == 16) {
                for (int i = 0; i < nrow; i++)
                    put16(out + at + (size_t)i * 2u, cp->row_id[i]);
            } else if (cp->param != 0) {
                uint32_t per = 8u / cp->param;
                for (int i = 0; i < nrow; i++)
                    out[at + (size_t)i / per] |= (uint8_t)(cp->row_id[i] << (((uint32_t)i % per) * cp->param));
            }
            at += cp->idx_size;
            data_off = (uint32_t)at;
            at += cp->data_size;
            pool_off = (uint32_t)at;
            for (uint32_t u = 0; u < cp->nuniq; u++) {
                uint32_t ur = cp->uniq_row[u];
                size_t ulen = r[ur].len[c];
                put32(out + data_off + (size_t)u * 4u, poff);
                if (ulen > 0)
                    memcpy(out + pool_off + poff, r[ur].cell[c], ulen);
                poff += (uint32_t)ulen;
            }
            put32(out + data_off + (size_t)cp->nuniq * 4u, poff);
            at += cp->pool_size;
        } else {
            uint32_t soff = 0;
            idx_off = (uint32_t)at;
            at += cp->idx_size;
            data_off = (uint32_t)at;
            pool_off = (uint32_t)cp->data_size;
            for (int i = 0; i < nrow; i++) {
                size_t slen = r[i].len[c];
                if ((i & 15) == 0)
                    put32(out + idx_off + (size_t)(i >> 4) * 4u, soff);
                soff += (uint32_t)put_uleb(out + data_off + soff, (uint32_t)slen);
                if (slen > 0)
                    memcpy(out + data_off + soff, r[i].cell[c], slen);
                soff += (uint32_t)slen;
            }
            at += cp->data_size;
        }
        cd[0] = cp->mode;
        cd[1] = cp->param;
        put16(cd + 2, cp->nuniq);
        put32(cd + 4, idx_off);
        put32(cd + 8, data_off);
        put32(cd + 12, pool_off);
        free(plans[c].uniq_row);
        free(plans[c].row_id);
    }
    free(plans);
    snprintf(section, sizeof section, "table/%s", want);
    clarus_datac_emit(dc, section, out, (size_t)size, (uint32_t)nrow, CLARUS_PK_LAYOUT);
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
    const clarus_pk_table *t = clarus_pack_data(p, d);

    if (d->size < sizeof *t)
        return;
    for (uint32_t i = 0; i < t->nrow; i++) {
        for (uint32_t k = 0; k < t->ncol; k++) {
            size_t len = 0;
            const uint8_t *val = clarus_pk_table_cell(t, d->size, i, k, &len);

            if (k > 0)
                printf("\t");
            if (val != NULL)
                dc_print_escaped(stdout, (const char *)val, len);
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
