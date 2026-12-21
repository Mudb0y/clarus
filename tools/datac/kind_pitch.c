/*
 * kind_pitch.c -- name the frame, target assignment and accent choices used
 * by model/pitch.c. Compile the target lists with the runtime's own kind IDs.
 */
#include <string.h>

#include "dc_select.h"
#include "model/pitch.h"
#include "pack/clm_int.h"

static const char *const targets[CLARUS_LAW_KINDS + 1] = {
    [CLARUS_LAW_I0]    = "opening",
    [CLARUS_LAW_I1]    = "second-opening",
    [CLARUS_LAW_I1C]   = "conditional-opening",
    [CLARUS_LAW_EARLY] = "early-low",
    [CLARUS_LAW_LC]    = "leading-low",
    [CLARUS_LAW_L]     = "stress-low",
    [CLARUS_LAW_HSAME] = "stress-high",
    [CLARUS_LAW_HNEXT] = "delayed-high",
    [CLARUS_LAW_FB]    = "fallback-low",
    [CLARUS_LAW_PL]    = "following-low",
    [CLARUS_LAW_PLX]   = "optional-low-1",
    [CLARUS_LAW_PLX2]  = "optional-low-2",
    [CLARUS_LAW_PLS]   = "optional-stress-low",
    [CLARUS_LAW_PLW]   = "optional-word-low",
    [CLARUS_LAW_END]   = "ending",
    [CLARUS_LAW_I0W]   = "prestress-opening"
};

enum { CHOICE, DROP, MASK, COUNT, HEIGHT };
static const struct {
    const char *key, *output;
    int type;
    const char *zero, *one;
} settings[] = {
    { "tonal-frame",           "frame.tonal",  CHOICE, "off",        "on" },
    { "flat-floor",            "frame.flat",   CHOICE, "off",        "on" },
    { "group-declination",     "frame.group",  CHOICE, "off",        "on" },
    { "frame-products",        "frame.wrap32", CHOICE, "wide",       "wrap32" },
    { "height-order",          "h.next",       CHOICE, "forward",    "backward" },
    { "locate-syllable",       "made_on.time", CHOICE, "span-start", "target-time" },
    { "count-from",            "law.count",    CHOICE, "model",      "accent" },
    { "empty-accent",          "law.leave",    CHOICE, "silent",     "fallback" },
    { "phrase-drop",           "frame.drop",   DROP,   NULL,         NULL },
    { "accent-targets",        "law.kinds",    MASK,   NULL,         NULL },
    { "assign-to-emitter",     "law.own",      MASK,   NULL,         NULL },
    { "first-count",           "count-f",      COUNT,  NULL,         NULL },
    { "last-count",            "count-l",      COUNT,  NULL,         NULL },
    { "pause-count",           "count-p",      COUNT,  NULL,         NULL },
    { "ordinary-third-height", "h-o2",         HEIGHT, NULL,         NULL },
    { "nuclear-third-height",  "h-n2",         HEIGHT, NULL,         NULL }
};

/* The compiled pack only contains an integer. Reconstruct the source line
   for the inspector, without relying on the presence of the source file. */
void dc_explain_pitch(const char *output, int32_t value)
{
    for (size_t k = 0; k < CLARUS_COUNT(settings); k++) {
        if (strcmp(settings[k].output, output))
            continue;
        if (settings[k].type == CHOICE && value != 0 && value != 1)
            return;
        if (settings[k].type == MASK && (uint32_t)value >> CLARUS_LAW_KINDS)
            return;
        printf("  %s", settings[k].key);
        switch (settings[k].type) {
        case CHOICE:
            printf(" %s", value ? settings[k].one : settings[k].zero);
            break;
        case MASK:
            if (!value)
                printf(" none");
            for (int j = 0; j < CLARUS_LAW_KINDS; j++)
                if (value & (1 << j))
                    printf(" %s", targets[j]);
            break;
        case DROP:
            printf(" %d tenths-hz", (int)value);
            break;
        case COUNT:
            printf(" %d", (int)value);
            break;
        case HEIGHT:
            printf(" %d%%", (int)value);
            break;
        }
        printf("\n");
        return;
    }
}

static bool parse_value(size_t k, char **w, int n, int32_t *value)
{
    long long v;
    size_t len;

    if (n < 2)
        return false;
    switch (settings[k].type) {
    case CHOICE:
        if (n != 2 || (strcmp(w[1], settings[k].zero) && strcmp(w[1], settings[k].one)))
            return false;
        *value = !strcmp(w[1], settings[k].one);
        return true;
    case MASK:
        *value = 0;
        if (n == 2 && !strcmp(w[1], "none"))
            return true;
        for (int i = 1; i < n; i++) {
            int id = dc_name_find(targets, w[i]);
            if (id < 0 || (*value & (1 << id)))
                return false;
            *value |= 1 << id;
        }
        return true;
    case DROP:
        if (n != 3 || strcmp(w[2], "tenths-hz") || !clarus_datac_int(w[1], 0, INT32_MAX, &v))
            return false;
        break;
    case COUNT:
        if (n != 2 || !clarus_datac_int(w[1], 0, CLARUS_PITCH_MAX, &v))
            return false;
        break;
    case HEIGHT:
        len = strlen(w[1]);
        if (n != 2 || len < 2 || w[1][len - 1] != '%')
            return false;
        w[1][len - 1] = 0;
        if (!clarus_datac_int(w[1], CLARUS_PITCH_H_NONE + 1, INT16_MAX, &v))
            return false;
        break;
    default:
        return false;
    }
    *value = (int32_t)v;
    return true;
}

static int compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    const clarus_datac_file *f = file[0];
    bool seen[CLARUS_COUNT(settings)] = { false };

    if (nfile != 1 || f->kind_arg) {
        clarus_datac_error(dc, f, 0, "expected one pitch settings file");
        return -1;
    }
    dc->pitch.items = clarus_datac_alloc(dc, CLARUS_COUNT(settings) * sizeof *dc->pitch.items);
    for (int i = 0; i < f->nline; i++) {
        char *w[CLARUS_LAW_KINDS + 1];
        int n = clarus_datac_words(f->line[i].text, w, CLARUS_COUNT(w));
        int line = f->line[i].no;
        size_t k = 0;
        int32_t value;

        if (n == 0 || (n > 0 && w[0][0] == '#'))
            continue;
        if (n < 0) {
            clarus_datac_error(dc, f, line, "too many words in pitch setting");
            continue;
        }
        if (n == 1 && !strcmp(w[0], "ownership"))
            return dc_parse_scalar(dc, f, i + 1, 1, DC_OWNERSHIP);
        while (k < CLARUS_COUNT(settings) && strcmp(settings[k].key, w[0]))
            k++;
        if (k == CLARUS_COUNT(settings) || seen[k]) {
            clarus_datac_error(dc, f, line, "unknown or repeated pitch setting '%s'", w[0]);
            continue;
        }
        if (!parse_value(k, w, n, &value)) {
            clarus_datac_error(dc, f, line, "invalid value, unit or target list for '%s'", w[0]);
            continue;
        }
        seen[k] = true;
        dc->pitch.items[dc->pitch.count++] = (dc_setting){ f, settings[k].output, line, CLM_U_INT, value, NULL };
    }
    if (!dc->pitch.count)
        clarus_datac_error(dc, f, 0, "empty pitch settings");
    return dc->nerror ? -1 : 0;
}

const clarus_datac_kind clarus_datac_kind_pitch = { "pitch", CLARUS_DP_SETUP, compile, NULL };
