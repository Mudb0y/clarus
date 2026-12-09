/*
 * tools/datac/kind_presets.c -- kind `presets`: the eight preset voices as the interface reports
 * them and as the voice annotation selects them, and whether a new instance starts in a voice no
 * setting reproduces (presets.tsv). Writes the section "presets" (pack/schema.h clarus_pk_presets).
 * Grammar: docs/FORMATS.md.
 */
#include <string.h>

#include "datac_int.h"

static bool voice_of(clarus_datac *dc, const clarus_datac_file *f, int line, char *const *fld, clarus_pk_voice *out)
{
    bool ok = true;

    for (int k = 0; k < 8; k++) {
        long long v;

        if (!clarus_datac_int(fld[k], 0, dc_voice_max[k], &v)) {
            clarus_datac_error(dc, f, line, "%s '%s' is outside its published range 0..%d", dc_voice_name[k],
                            fld[k], dc_voice_max[k]);
            ok = false;
        } else {
            out->v[k] = (int16_t)v;
        }
    }
    return ok;
}

static int compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    clarus_pk_presets P;
    bool reported[8] = { false }, intext[8] = { false }, fresh = false;
    int errors = clarus_datac_errors(dc);
    const clarus_datac_file *last = file[nfile - 1];

    memset(&P, 0, sizeof P);
    for (int i = 0; i < nfile; i++) {
        clarus_datac_file *f = file[i];

        for (int j = 0; j < f->nline; j++) {
            clarus_datac_line *l = &f->line[j];
            char *fld[11];
            clarus_pk_voice v;
            long long n;
            int nf;

            if (clarus_datac_skip(l))
                continue;
            nf = clarus_datac_split(l->text, fld, 11);
            if (nf >= 1 && strcmp(fld[0], "fresh") == 0) {
                if (nf != 2 || (strcmp(fld[1], "differs") != 0 && strcmp(fld[1], "same") != 0)) {
                    clarus_datac_error(dc, f, l->no, "'fresh' is followed by 'differs' (a new instance speaks "
                                    "in a voice no setting reproduces) or 'same', and by nothing else: "
                                    "that voice is not eight numbers");
                    continue;
                }
                if (fresh) {
                    clarus_datac_error(dc, f, l->no, "the fresh voice is given twice");
                    continue;
                }
                P.fresh_differs = strcmp(fld[1], "differs") == 0;
                fresh = true;
                continue;
            }
            if (nf != 10) {
                clarus_datac_error(dc, f, l->no, "a row is 'reported' or 'intext', a voice 1..8 and the "
                                "eight numbers; or 'fresh' and 'differs' or 'same'");
                continue;
            }
            if (strcmp(fld[0], "reported") != 0 && strcmp(fld[0], "intext") != 0) {
                clarus_datac_error(dc, f, l->no, "a row begins 'reported', 'intext' or 'fresh', not '%s'", fld[0]);
                continue;
            }
            if (!clarus_datac_int(fld[1], 1, 8, &n)) {
                clarus_datac_error(dc, f, l->no, "'%s' is not a preset voice: they are 1 to 8", fld[1]);
                continue;
            }
            if (fld[0][0] == 'r' ? reported[n - 1] : intext[n - 1]) {
                clarus_datac_error(dc, f, l->no, "%s voice %lld is given twice", fld[0], n);
                continue;
            }
            if (!voice_of(dc, f, l->no, fld + 2, &v))
                continue;
            if (fld[0][0] == 'r') {
                P.reported[n - 1] = v;
                reported[n - 1] = true;
            } else {
                P.intext[n - 1] = v;
                intext[n - 1] = true;
            }
        }
    }
    /* Totality: the interface answers for eight voices and the annotation selects eight. */
    for (int n = 0; n < 8; n++) {
        if (!reported[n])
            clarus_datac_error(dc, last, 0, "reported voice %d is missing", n + 1);
        if (!intext[n])
            clarus_datac_error(dc, last, 0, "intext voice %d is missing", n + 1);
    }
    /* Later-lineage languages start new instances in a voice distinct from preset 1
       (pack/schema.h); both files must agree. */
    if (clarus_datac_lang(dc) != NULL &&
        (P.fresh_differs != 0) != ((clarus_datac_lang(dc)->flags & CLARUS_LF_LATER_LINEAGE) != 0))
        clarus_datac_error(dc, last, 0, "'fresh %s' and a language that is %sof the later lineage do not "
                        "go together", P.fresh_differs ? "differs" : "same",
                        (clarus_datac_lang(dc)->flags & CLARUS_LF_LATER_LINEAGE) ? "" : "not ");
    if (clarus_datac_errors(dc) != errors)
        return -1;
    P.fresh = P.reported[0];            /* kept in the layout; see pack/schema.h */
    dc->presets = P;
    dc->has_presets = true;
    return clarus_datac_emit(dc, "presets", &P, sizeof P, 0, CLARUS_PK_LAYOUT);
}

static void print_voice(const clarus_pk_voice *v)
{
    for (int k = 0; k < 8; k++)
        printf("\t%d", v->v[k]);
    printf("\n");
}

static void dump(const clarus_pack *p, const char *arg)
{
    const clarus_pk_dirent *d = clarus_pack_find(p, "presets");
    const clarus_pk_presets *P;

    (void)arg;
    if (d == NULL || d->size != sizeof *P)
        return;
    P = clarus_pack_data(p, d);
    for (int n = 0; n < 8; n++) {
        printf("reported\t%d", n + 1);
        print_voice(&P->reported[n]);
    }
    for (int n = 0; n < 8; n++) {
        printf("intext\t%d", n + 1);
        print_voice(&P->intext[n]);
    }
    printf("fresh\t%s\n", P->fresh_differs ? "differs" : "same");
}

const clarus_datac_kind clarus_datac_kind_presets = { "presets", CLARUS_DP_TABLES, compile, dump };
