/* Open quotient and irregularity. */
#include "dc_select.h"

static int compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    if (nfile != 1 || file[0]->kind_arg) {
        clarus_datac_error(dc, file[0], 0, "expected one glottal source file without arguments");
        return -1;
    }
    return dc_parse_scalar(dc, file[0], 0, 1, DC_GLOTTAL);
}

const clarus_datac_kind clarus_datac_kind_glottal = { "glottal", CLARUS_DP_SETUP, compile, NULL };
