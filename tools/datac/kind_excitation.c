/* Voicing and aspiration before voice adjustments. */
#include "dc_select.h"

static int compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    for (int i = 0; i < nfile; i++) {
        if (file[i]->kind_arg) {
            clarus_datac_error(dc, file[i], 0, "unexpected excitation argument");
            return -1;
        }
        if (dc_parse_scalar(dc, file[i], 0, 1, DC_EXCITATION) < 0)
            return -1;
    }
    return 0;
}

const clarus_datac_kind clarus_datac_kind_excitation = { "excitation", CLARUS_DP_SETUP, compile, NULL };
