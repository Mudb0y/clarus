/* Each ranked point carries a percentage of the pitch window or the
   two exact inputs of the tonal pitch calculation in model/pitch.c. */
#include <string.h>

#include "base/fxmath.h"
#include "dc_select.h"

static dc_decline *find_curve(dc_decline *list, const char *name)
{
    for (; list; list = list->next)
        if (!strcmp(list->name, name))
            return list;
    return NULL;
}

bool dc_define_decline(clarus_datac *dc, dc_decline **list, char **w, int line)
{
    long long start, end;
    unsigned id = *list ? (*list)->id + 1u : 1u;
    if (id > UINT16_MAX || *w[1] < 'a' || *w[1] > 'z' || find_curve(*list, w[1]) ||
        !clarus_datac_int(w[2], 8, 2040, &start) || !clarus_datac_int(w[3], 8, start, &end))
        return false;
    for (const char *p = w[1]; *p; p++)
        if ((*p < 'a' || *p > 'z') && (*p < '0' || *p > '9') && *p != '-')
            return false;
    dc_decline *c = clarus_datac_alloc(dc, sizeof *c);
    *c = (dc_decline){ *list, clarus_datac_strdup(dc, w[1]), line, (int)start, (int)end, id, false };
    *list = c;
    return true;
}

/* Interpolate in log frequency, then round once to the grid used by
   the tonal frame. Returns v10 / 8. This runs only in the compiler. */
unsigned dc_decline_value(const dc_decline *curve, int32_t syllable, int32_t length)
{
    clarus_q at = clarus_q_ratio(syllable, length);
    clarus_q scale = clarus_q_pow(clarus_q_ratio(curve->end, curve->start), at);
    return (unsigned)clarus_q_round_int(clarus_q_mul(clarus_q_ratio(curve->start, 8), scale));
}

bool dc_height_action(const clarus_datac_file *f, char **words, int n, int columns, int j,
                      bool contour, dc_decline *curves, uint32_t *value)
{
    if (!strcmp(f->kind_arg, "tonal")) {
        long long v10, h;
        if (contour) {
            if (n != columns || !clarus_datac_int(words[j], -16, 492, &h) || h % 4)
                return false;
            *value = (uint32_t)(h / 4 + 4);
            return true;
        }
        bool by_role = n && !strcmp(words[0], "by-role");
        if (by_role || (n && !strcmp(words[0], "base"))) {
            /* The low seven bits temporarily hold the signed adjustment
               in units of four, biased by one until the contour is known. */
            int step = 0;
            if (columns == 1 && n == 3) {
                if (!strcmp(words[2], "+4"))
                    step = 1;
                else if (!strcmp(words[2], "-4"))
                    step = -1;
                else
                    return false;
            } else if (n != 1 + columns) {
                return false;
            }
            dc_decline *c = find_curve(curves, words[1 + j]);
            if (c) {
                c->used = true;
                *value = (uint32_t)c->id << 16 | DC_FROM_CONTOUR | (by_role ? DC_BY_ROLE : 0u) |
                         (unsigned)(step + 1);
                return true;
            }
            if (by_role || !clarus_datac_int(words[1 + j], 0, 2040, &v10) || v10 % 8)
                return false;
            *value = DC_FROM_CONTOUR | (uint32_t)(v10 / 8 * 128 + step + 1);
            return true;
        }
        if (n != 3 * columns)
            return false;
        char **w = words + 3 * j;
        if (strcmp(w[0], "tone") || !clarus_datac_int(w[1], 0, 2040, &v10) || v10 % 8 ||
            !clarus_datac_int(w[2], -16, 492, &h) || h % 4)
            return false;
        *value = (uint32_t)(v10 / 8 * 128 + h / 4 + 4);
    } else {
        if (n != columns)
            return false;
        char *w = words[j];
        size_t len = strlen(w);
        if (len < 2 || w[len - 1] != '%')
            return false;
        w[len - 1] = 0;
        long long percent;
        /* INT16_MIN denotes the absence of a previous height. */
        if (!clarus_datac_int(w, -INT16_MAX, INT16_MAX, &percent))
            return false;
        *value = (uint32_t)percent;
    }
    return true;
}

static int compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    for (int i = 0; i < nfile; i++) {
        const char *unit = file[i]->kind_arg;
        if (!unit || (strcmp(unit, "percent") && strcmp(unit, "tonal"))) {
            clarus_datac_error(dc, file[i], 0, "expected heights percent or heights tonal");
            return -1;
        }
        if (dc_parse_scalar(dc, file[i], 0, 1, DC_HEIGHTS) < 0)
            return -1;
    }
    return 0;
}

const clarus_datac_kind clarus_datac_kind_heights = { "heights", CLARUS_DP_SETUP, compile, NULL };
