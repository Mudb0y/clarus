/*
 * tools/datac/kind_mouth.c -- kind `mouth`: the eight mouth bytes of every sound a reply names
 * (mouth.tsv), stored as the published interface hands them to a caller. They go into the
 * section "sounds" beside what the kind `inventory` declared. Grammar: docs/FORMATS.md.
 */
#include <string.h>

#include "datac_int.h"

static int compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    int errors = clarus_datac_errors(dc);
    const clarus_datac_file *last = file[nfile - 1];
    bool *said;

    if (!dc->has_inventory) {
        clarus_datac_error(dc, last, 0, "mouth shapes are said of an inventory, and no file of kind "
                        "inventory was given");
        return -1;
    }
    said = clarus_datac_alloc(dc, (size_t)dc->nsound * sizeof *said);
    for (int i = 0; i < nfile; i++) {
        clarus_datac_file *f = file[i];

        for (int j = 0; j < f->nline; j++) {
            clarus_datac_line *l = &f->line[j];
            char *fld[10];
            uint8_t name[8], mouth[8];
            int len, id;
            bool ok = true;

            if (clarus_datac_skip(l))
                continue;
            if (clarus_datac_split(l->text, fld, 10) != 9) {
                clarus_datac_error(dc, f, l->no, "a row is a sound's name and the eight mouth values");
                continue;
            }
            len = clarus_datac_unescape(fld[0], name, sizeof name);
            id = len < 1 ? -1 : clarus_datac_sound(dc, name, (size_t)len);
            if (id < 0) {
                clarus_datac_error(dc, f, l->no, "sound '%s' is not declared in the inventory", fld[0]);
                continue;
            }
            if (said[id]) {
                clarus_datac_error(dc, f, l->no, "sound '%s' already has its mouth shape", fld[0]);
                continue;
            }
            if (!(dc->sound[id].flags & CLARUS_SNF_REPLY)) {
                clarus_datac_error(dc, f, l->no, "sound '%s' is never named by a reply, so no mouth shape "
                                "can have been read for it", fld[0]);
                continue;
            }
            for (int k = 0; k < 8; k++) {
                long long v;

                if (!clarus_datac_int(fld[k + 1], 0, 255, &v)) {
                    clarus_datac_error(dc, f, l->no, "mouth value '%s' is not a number from 0 to 255", fld[k + 1]);
                    ok = false;
                } else {
                    mouth[k] = (uint8_t)v;
                }
            }
            if (!ok)
                continue;
            memcpy(dc->sound[id].mouth, mouth, sizeof mouth);
            said[id] = true;
        }
    }
    /* Totality: every reply sound must provide all eight mouth bytes. */
    for (int i = 0; i < dc->nsound; i++)
        if ((dc->sound[i].flags & CLARUS_SNF_REPLY) && !said[i])
            clarus_datac_error(dc, last, 0, "sound '%.*s' is named by replies and has no mouth shape",
                            (int)sizeof dc->sound[i].name, dc->sound[i].name);
    return clarus_datac_errors(dc) != errors ? -1 : 0;
}

static void dump(const clarus_pack *p, const char *arg)
{
    const clarus_pk_dirent *ds = clarus_pack_find(p, "sounds");
    const clarus_pk_sound *sn;
    bool any = false;

    (void)arg;
    if (ds == NULL || ds->size != (size_t)ds->count * sizeof *sn)
        return;
    sn = clarus_pack_data(p, ds);
    /* No mouth file was compiled into an inventory whose every mouth byte is still nought. */
    for (uint32_t i = 0; i < ds->count; i++)
        for (int k = 0; k < 8; k++)
            any = any || sn[i].mouth[k] != 0;
    if (!any)
        return;
    for (uint32_t i = 0; i < ds->count; i++) {
        if (!(sn[i].flags & CLARUS_SNF_REPLY))
            continue;
        dc_print_escaped(stdout, sn[i].name, strnlen(sn[i].name, sizeof sn[i].name));
        for (int k = 0; k < 8; k++)
            printf("\t%d", sn[i].mouth[k]);
        printf("\n");
    }
}

const clarus_datac_kind clarus_datac_kind_mouth = { "mouth", CLARUS_DP_ATTRIBUTES, compile, dump };
