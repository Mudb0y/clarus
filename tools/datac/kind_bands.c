/* Frequency and placement of constant acoustic levels. */
#include <string.h>

#include "dc_select.h"

/* A pair holds its level from transition end to release or segment
   end. A single target can also sit inside the segment. */
bool dc_band_span(dc_action *a, char *name)
{
    if (!strcmp(name, "release") || !strcmp(name, "end")) {
        a->width = 3;
        a->start = CLARUS_AN_A;
        a->end = *name == 'r' ? CLARUS_AN_R : CLARUS_AN_B;
        return true;
    }
    a->width = 2;
    a->time = (clarus_clm_tform){ CLARUS_AN_A, CLARUS_AN_A, 0, 1, 0 };
    if (!strcmp(name, "point"))
        return true;
    if (!strcmp(name, "at-release")) {
        a->time.a = a->time.b = CLARUS_AN_R;
    } else if (!strcmp(name, "mid-interior") || !strcmp(name, "mid-rest")) {
        a->time.b = !strcmp(name, "mid-interior") ? CLARUS_AN_R : CLARUS_AN_B;
        a->time.num = 1;
        a->time.den = 2;
    } else {
        const char *number;
        if (!strncmp(name, "start+", 6)) {
            a->time.a = a->time.b = CLARUS_AN_S;
            number = name + 6;
        } else if (!strncmp(name, "transition+", 11)) {
            number = name + 11;
        } else {
            return false;
        }
        int32_t ms = 0;
        while (*number >= '0' && *number <= '9') {
            ms = 10 * ms + (*number++ - '0');
            if (ms > INT16_MAX)
                return false;
        }
        if (!ms || strcmp(number, "ms"))
            return false;
        a->time.offset = ms;
    }
    return true;
}

static int compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    if (nfile != 1 || file[0]->kind_arg) {
        clarus_datac_error(dc, file[0], 0, "expected one bands file");
        return -1;
    }
    return dc_parse_scalar(dc, file[0], 0, 1, DC_BANDS);
}

const clarus_datac_kind clarus_datac_kind_bands = { "bands", CLARUS_DP_SETUP, compile, NULL };
