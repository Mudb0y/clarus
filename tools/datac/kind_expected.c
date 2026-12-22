/* Verification inputs have no pack section of their own. */
#include <string.h>

#include "datac_int.h"

static int compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    for (int i = 0; i < nfile; i++) {
        const char *stage = file[i]->kind_arg;
        if (stage && !strcmp(stage, "realise") && !dc->segment_cases && dc->check) {
            dc->segment_cases = file[i];
            continue;
        }
        clarus_datac_file *layout = NULL;
        for (int j = 0; stage && j < dc->nfile; j++) {
            clarus_datac_file *f = dc->file[j];
            if (!strcmp(f->kind, "layout") && f->kind_arg && !strcmp(f->kind_arg, stage))
                layout = f;
        }
        if (!layout || layout->expected) {
            clarus_datac_error(dc, file[i], 0, "use one answer sheet per layout or expected realise with --check");
            return -1;
        }
        layout->expected = file[i];
    }
    return 0;
}

const clarus_datac_kind clarus_datac_kind_expected = { "expected", CLARUS_DP_SETUP, compile, NULL };
