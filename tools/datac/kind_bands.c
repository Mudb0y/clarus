/* Frequency and placement of acoustic targets. */
#include <string.h>

#include "dc_select.h"

/* Some measured formant values are signed, even on active tracks.
   Preserve them through later adjustments and interpolation. */
static bool formant_value(char *token, int16_t *value)
{
    size_t n = strlen(token);
    bool raw = n >= 6 && !strncmp(token, "raw(", 4) && token[n - 1] == ')';
    if (!raw && (n <= 2 || strcmp(token + n - 2, "Hz")))
        return false;
    token[n - (raw ? 1 : 2)] = 0;
    long long v;
    if (!clarus_datac_int(token + (raw ? 4 : 0), raw ? INT16_MIN : 0, INT16_MAX, &v))
        return false;
    *value = (int16_t)v;
    return true;
}

struct dc_frequency {
    const dc_frequency *next;
    const char *name;
    int16_t hz;
};

static const dc_frequency *frequency(const dc_frequency *list, const char *name)
{
    for (; list; list = list->next)
        if (!strcmp(list->name, name))
            return list;
    return NULL;
}

static bool endpoint(const dc_frequency *list, char *token, int16_t *value)
{
    const dc_frequency *f = frequency(list, token);
    if (!f)
        return formant_value(token, value);
    *value = f->hz;
    return true;
}

/* Define a reusable point on a glide. References only go backwards,
   so even a chain of successive halvings needs no recursion. */
bool dc_frequency_add(clarus_datac *dc, dc_frequency **list, char **w, int n)
{
    if (n != 3 || *w[1] < 'a' || *w[1] > 'z' || !strcmp(w[1], "omit") ||
        w[1][strspn(w[1], "abcdefghijklmnopqrstuvwxyz0123456789-")] || frequency(*list, w[1]))
        return false;
    char *arg = w[2];
    int16_t hz;
    if (!strncmp(arg, "mean(", 5)) {
        size_t len = strlen(arg);
        char *right = strchr(arg + 5, ',');
        if (!right || arg[len - 1] != ')')
            return false;
        arg[len - 1] = 0;
        *right++ = 0;
        int16_t a, b;
        if (!endpoint(*list, arg + 5, &a) || !endpoint(*list, right, &b))
            return false;
        hz = (int16_t)(((int32_t)a + b) / 2);
    } else if (!formant_value(arg, &hz)) {
        return false;
    }
    dc_frequency *f = clarus_datac_alloc(dc, sizeof *f);
    f->name = w[1];
    f->hz = hz;
    f->next = *list;
    *list = f;
    return true;
}

bool dc_formant_level(dc_action *a, char *token, const dc_frequency *list)
{
    char *next = strchr(token, ',');
    if (next)
        *next++ = 0;
    if (!endpoint(list, token, a->values + 1))
        return false;
    a->values[2] = a->values[1];
    return !next || endpoint(list, next, a->values + 2);
}

/* Matched pairs in the Clarus formant measurements share a frequency
   rounded down to an even value. Below 3904 the alternate is odd.
   Apply this relation only where an author explicitly asks for it. */
bool dc_formant_alternate(dc_action *a, char *token, const dc_frequency *list, int part, bool reverse)
{
    if ((part && !strchr(token, ',')) || !dc_formant_level(a, token, list))
        return false;
    a[1] = a[0];
    for (int i = 1; i <= 2; i++) {
        int32_t hz = a[0].values[i];
        if (hz < 0)
            return false;
        if (part && part != i)
            continue;
        int32_t offset = hz / 2 * 2 - 3904;
        a[reverse ? 1 : 0].values[i] = (int16_t)(offset + (offset < 0));
    }
    return true;
}

/* Both points can coincide at the transition end. Keep their order. */
bool dc_band_span(dc_action *a, char *name)
{
    if (!strcmp(name, "release") || !strcmp(name, "end") || !strcmp(name, "repeat")) {
        a->width = 3;
        a->start = CLARUS_AN_A;
        a->end = !strcmp(name, "release") ? CLARUS_AN_R :
                 !strcmp(name, "repeat") ? CLARUS_AN_A : CLARUS_AN_B;
        return true;
    }
    a->width = 2;
    a->time = (clarus_clm_tform){ CLARUS_AN_A, CLARUS_AN_A, 0, 1, 0 };
    if (!strcmp(name, "point"))
        return true;
    if (!strcmp(name, "at-release")) {
        a->time.a = a->time.b = CLARUS_AN_R;
    } else if (!strcmp(name, "at-end")) {
        a->time.a = a->time.b = CLARUS_AN_B;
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
    for (int i = 0; i < nfile; i++) {
        if (file[i]->kind_arg) {
            clarus_datac_error(dc, file[i], 0, "unexpected bands argument");
            return -1;
        }
        if (dc_parse_scalar(dc, file[i], 0, 1, DC_BANDS) < 0)
            return -1;
    }
    return 0;
}

const clarus_datac_kind clarus_datac_kind_bands = { "bands", CLARUS_DP_SETUP, compile, NULL };
