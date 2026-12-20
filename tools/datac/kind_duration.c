/*
 * kind_duration.c -- measured timing settings. Resolve units here so the
 * engine receives exactly the integer expected at each use in model/dur.c.
 */
#include <string.h>

#include "datac_int.h"
#include "pack/clm_int.h"

enum { MINIMUM, MILLISECONDS, TRANSITION, RESOLUTION, STOP, MEMBERS, TARGET };
static const struct {
    const char *key, *output;
    int type, unit;
} settings[] = {
    { "minimum-transition",             "floor.lead",      MINIMUM,      CLM_U_MS },
    { "minimum-interior",               "floor.piece",     MINIMUM,      CLM_U_MS },
    { "minimum-second-part",            "floor.part2",     MINIMUM,      CLM_U_MS },
    { "voice-change-pause",             "pause.voice",     MILLISECONDS, CLM_U_MS },
    { "punctuation-transition",         "pause.mark",      TRANSITION,   CLM_U_MS },
    { "units-per-ms",                   "speed.unit",      RESOLUTION,   CLM_U_INT },
    { "stop-transition",                "lead.stop",       STOP,         CLM_U_INT },
    { "following-glides-and-liquids",   "nucleus.members", MEMBERS,      CLM_U_INT },
    { "transition-target",              "lead.target",     TARGET,       CLM_U_MS }
};

static bool parse_value(int type, char **w, int n, int32_t *value)
{
    long long v;

    if (type == STOP || type == MEMBERS || type == TARGET) {
        const char *zero = type == TARGET ? "off" : type == STOP ? "inside" : "outside";
        const char *one = type == TARGET ? "on" : type == STOP ? "outside" : "inside";

        if (n != 2 || (strcmp(w[1], zero) && strcmp(w[1], one)))
            return false;
        *value = !strcmp(w[1], one);
    } else {
        if (type == RESOLUTION ? n != 2 : n != 3 || strcmp(w[2], "ms"))
            return false;
        if (!clarus_datac_int(w[1], type == MINIMUM || type == RESOLUTION ? 1 : 0, INT32_MAX, &v))
            return false;
        *value = (int32_t)v;
    }
    return true;
}

static int compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    const clarus_datac_file *f = file[0];
    int32_t unit = 1;
    dc_duration *transition = NULL;
    bool seen[CLARUS_COUNT(settings)] = { false };

    if (nfile != 1 || f->kind_arg) {
        clarus_datac_error(dc, f, 0, "expected one duration settings file");
        return -1;
    }
    dc->duration = clarus_datac_alloc(dc, CLARUS_COUNT(settings) * sizeof *dc->duration);
    for (int i = 0; i < f->nline; i++) {
        char *w[4];
        int n = clarus_datac_words(f->line[i].text, w, 4);
        int line = f->line[i].no;
        size_t k = 0;
        int32_t value;

        if (n == 0 || (n > 0 && w[0][0] == '#'))
            continue;
        if (n < 0) {
            clarus_datac_error(dc, f, line, "too many words in duration setting");
            continue;
        }
        while (k < CLARUS_COUNT(settings) && strcmp(settings[k].key, w[0]))
            k++;
        if (k == CLARUS_COUNT(settings) || seen[k]) {
            clarus_datac_error(dc, f, line, "unknown or repeated duration setting '%s'", w[0]);
            continue;
        }
        if (!parse_value(settings[k].type, w, n, &value)) {
            clarus_datac_error(dc, f, line, "invalid value or unit for '%s'", w[0]);
            continue;
        }
        seen[k] = true;
        dc_duration *d = &dc->duration[dc->nduration++];

        *d = (dc_duration){ f, settings[k].output, line, settings[k].unit, value };
        if (settings[k].type == TRANSITION)
            transition = d;
        if (settings[k].type == RESOLUTION)
            unit = value;
    }
    if (!dc->nduration)
        clarus_datac_error(dc, f, 0, "empty duration settings");
    /* Only the length passed through the model's speed form uses ticks. */
    if (transition) {
        int64_t ticks = (int64_t)transition->value * unit;

        if (ticks > INT32_MAX)
            clarus_datac_error(dc, f, transition->line, "punctuation transition exceeds the model's range");
        else
            transition->value = (int32_t)ticks;
    }
    return dc->nerror ? -1 : 0;
}

const clarus_datac_kind clarus_datac_kind_duration = { "duration", CLARUS_DP_SETUP, compile, NULL };
