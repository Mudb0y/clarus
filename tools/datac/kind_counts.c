/* Counts use the scalar rule compiler and the pitch feature vector.
   Keep them separate from pitch settings and target ownership. */
#include "dc_select.h"
#include "model/pitch.h"

_Static_assert(CLM_MAX_COUNT == CLARUS_PITCH_MAX, "pitch target limit must match the count instruction");

static int compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    if (nfile != 1 || file[0]->kind_arg) {
        clarus_datac_error(dc, file[0], 0, "expected one pitch count file");
        return -1;
    }
    return dc_parse_scalar(dc, file[0], 0, 1, DC_COUNTS);
}

const clarus_datac_kind clarus_datac_kind_counts = { "counts", CLARUS_DP_SETUP, compile, NULL };
