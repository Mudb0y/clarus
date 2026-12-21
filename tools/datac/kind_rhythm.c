/* Measured transition, consonant and nucleus lengths before rate scaling. */
#include <string.h>
#include "dc_select.h"

static int compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    int32_t units = 1;
    for (int i = 0; i < dc->duration.count; i++)
        if (!strcmp(dc->duration.items[i].name, "speed.unit"))
            units = dc->duration.items[i].value;

    for (int i = 0; i < nfile; i++) {
        if (file[i]->kind_arg) {
            clarus_datac_error(dc, file[i], 0, "unexpected rhythm argument");
            return -1;
        }
        if (dc_parse_scalar(dc, file[i], 0, units, DC_RHYTHM) < 0)
            return -1;
    }
    return 0;
}

const clarus_datac_kind clarus_datac_kind_rhythm = { "rhythm", CLARUS_DP_SETUP, compile, NULL };
