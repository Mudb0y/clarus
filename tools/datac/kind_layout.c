/* A layout describes output types and diagnostic numbering. Only a
   complete set of rule programs can supply the corresponding results. */
#include <string.h>

#include "datac_int.h"

static int compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    for (int i = 0; i < nfile; i++) {
        const char *stage = file[i]->kind_arg;
        if (!stage || (strcmp(stage, "timing") && strcmp(stage, "pitch") && strcmp(stage, "targets"))) {
            clarus_datac_error(dc, file[i], 0, "a layout needs timing, pitch or targets");
            return -1;
        }
        if (dc->check && !file[i]->expected) {
            clarus_datac_error(dc, file[i], 0, "use the matching .expected file with --check");
            return -1;
        }
    }
    return dc_compile_models(dc, file, nfile);
}

const clarus_datac_kind clarus_datac_kind_layout = { "layout", CLARUS_DP_MODELS, compile, NULL };
