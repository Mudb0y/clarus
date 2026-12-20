/*
 * kind_duration.c -- measured timing settings. Resolve units here so the
 * engine receives exactly the integer expected at each use in model/dur.c.
 */
#include <string.h>

#include "dc_select.h"
#include "model/feat.h"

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

static const char *const stages[] = {
    "nucleus.scale1", "nucleus.scale2", "nucleus.scale3", "nucleus.scale4"
};

/* Preserve the order of the numbered stages. Integer truncation between
   two reductions is observable even when both percentages are equal. */
static void nucleus(clarus_datac *dc, const clarus_datac_file *f, int line, char **w, int n)
{
    long long stage, pct;
    size_t len = n >= 4 ? strlen(w[2]) : 0;

    if (len < 2 || w[2][len - 1] != '%' || !clarus_datac_int(w[1], 1, CLARUS_COUNT(stages), &stage)) {
        clarus_datac_error(dc, f, line, "expected scale-nucleus STAGE PERCENT%% followed by conditions");
        return;
    }
    w[2][len - 1] = 0;
    if (!clarus_datac_int(w[2], 1, 255, &pct)) {
        clarus_datac_error(dc, f, line, "nucleus percentage must be in 1..255");
        return;
    }
    const char *output = stages[stage - 1];
    for (int k = 0; k < dc->duration.count; k++)
        if (!strcmp(dc->duration.items[k].name, output)) {
            clarus_datac_error(dc, f, line, "repeated nucleus stage %lld", stage);
            return;
        }
    dc_guard *g = clarus_datac_alloc(dc, sizeof *g);
    g->result.yes = (uint8_t)pct;
    g->result.no = 100;
    for (int i = 3; i < n;) {
        const char *key = w[i++];
        dc_predicate p = { .op = CLM_N_EQ };
        long long limit;

        if (!strcmp(key, "same-syllable")) {
            p.name = "same_syl_prev";
            p.op = CLM_G_NE;
        } else if (!strcmp(key, "index-below") && i < n && clarus_datac_int(w[i], 1, INT16_MAX, &limit)) {
            p.name = "seg_in_syl";
            p.op = CLM_N_LT;
            p.arg = (int)limit;
            i++;
        } else if (!strcmp(key, "accent") && i < n && (!strcmp(w[i], "weak") || !strcmp(w[i], "unaccented"))) {
            p.name = "w_accent";
            p.arg = !strcmp(w[i++], "weak") ? -1 : 0;
        } else if (!strcmp(key, "carry") && i < n) {
            static const char *const carry[] = { "before", "on", "after-one", "after-many", NULL };
            p.name = "carry";
            p.arg = dc_name_find(carry, w[i++]);
            if (p.arg < 0) {
                clarus_datac_error(dc, f, line, "unknown stress carry '%s'", w[i - 1]);
                return;
            }
        } else if (!strcmp(key, "after") && i < n) {
            p.name = "snd_prev";
            p.op = CLM_N_IN;
            p.members = clarus_datac_alloc(dc, (size_t)(n - i) * sizeof *p.members);
            for (; i < n; i++) {
                int id = !strcmp(w[i], "edge") ? CLARUS_FEAT_EDGE :
                         clarus_datac_sound(dc, (const uint8_t *)w[i], strlen(w[i]));
                if (id < 0) {
                    clarus_datac_error(dc, f, line, "unknown preceding sound '%s'", w[i]);
                    return;
                }
                for (int j = 0; j < p.n; j++)
                    if (p.members[j] == id) {
                        clarus_datac_error(dc, f, line, "repeated preceding sound '%s'", w[i]);
                        return;
                    }
                p.members[p.n++] = id;
            }
        } else {
            clarus_datac_error(dc, f, line, "invalid nucleus condition '%s'", key);
            return;
        }
        for (unsigned j = 0; j < g->result.terms; j++)
            if (!strcmp(p.name, g->tests[j].name)) {
                clarus_datac_error(dc, f, line, "repeated nucleus condition '%s'", key);
                return;
            }
        if (g->result.terms >= CLM_G_MAX) {
            clarus_datac_error(dc, f, line, "too many nucleus conditions");
            return;
        }
        g->tests[g->result.terms++] = p;
    }
    dc->duration.items[dc->duration.count++] = (dc_setting){ f, output, line, CLM_U_INT, 0, g };
}

static int compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    const clarus_datac_file *f = file[0];
    int32_t unit = 1;
    dc_setting *transition = NULL;
    bool seen[CLARUS_COUNT(settings)] = { false };

    if (nfile != 1 || f->kind_arg) {
        clarus_datac_error(dc, f, 0, "expected one duration settings file");
        return -1;
    }
    dc->duration.items = clarus_datac_alloc(dc, (CLARUS_COUNT(settings) + CLARUS_COUNT(stages)) * sizeof *dc->duration.items);
    for (int i = 0; i < f->nline; i++) {
        char *w[80];
        int n = clarus_datac_words(f->line[i].text, w, CLARUS_COUNT(w));
        int line = f->line[i].no;
        size_t k = 0;
        int32_t value;

        if (n == 0 || (n > 0 && w[0][0] == '#'))
            continue;
        if (n < 0) {
            clarus_datac_error(dc, f, line, "too many words in duration setting");
            continue;
        }
        enum dc_section_kind section = dc_timing_section(w[0]);
        if (n == 1 && section != DC_ADJUSTMENTS) {
            if (dc_parse_scalar(dc, f, i + 1, unit, section) < 0)
                return -1;
            break;
        }
        if (!strcmp(w[0], "scale-nucleus")) {
            nucleus(dc, f, line, w, n);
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
        dc_setting *d = &dc->duration.items[dc->duration.count++];

        *d = (dc_setting){ f, settings[k].output, line, settings[k].unit, value, NULL };
        if (settings[k].type == TRANSITION)
            transition = d;
        if (settings[k].type == RESOLUTION)
            unit = value;
    }
    if (!dc->duration.count && !dc->timing_programs)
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
