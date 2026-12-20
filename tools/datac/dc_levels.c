/* Timed levels shared across one or more acoustic tracks.
   Columns can follow the same gesture with separate values and traces. */
#include <string.h>

#include "dc_select.h"

struct dc_timed_level {
    dc_timed_level *next;
    const char *name;
    int16_t value[DC_LEVEL_COLUMNS];
};

static const dc_timed_level *lookup(const dc_timed_level *levels, const char *name)
{
    for (; levels; levels = levels->next)
        if (!strcmp(levels->name, name))
            return levels;
    return NULL;
}

static bool decibels(char *token, int16_t *value)
{
    size_t n = strlen(token);
    long long k;
    if (n < 3 || *token < '0' || *token > '9' || strcmp(token + n - 2, "dB"))
        return false;
    token[n - 2] = 0;
    if (!clarus_datac_int(token, 0, 100, &k))
        return false;
    *value = (int16_t)k;
    return true;
}

/* One named level and an optional signed offset. Look up whole names
   first since a hyphen is also legal inside a name. */
static bool gain(const dc_timed_level *levels, char *word, int column, int16_t *value)
{
    if (*word >= '0' && *word <= '9')
        return decibels(word, value);
    if (*word < 'a' || *word > 'z')
        return false;
    const dc_timed_level *level = lookup(levels, word);
    int delta = 0;
    if (!level) {
        char *sign = strchr(word, '+');
        if (!sign)
            sign = strrchr(word, '-');
        int16_t amount;
        if (!sign || sign == word || !decibels(sign + 1, &amount))
            return false;
        delta = *sign == '-' ? -amount : amount;
        *sign = 0;
        level = lookup(levels, word);
    }
    if (!level || level->value[column] < 0)
        return false;
    int v = level->value[column] + delta;
    if (v < 0 || v > 100)
        return false;
    *value = (int16_t)v;
    return true;
}

static bool excitation(const dc_select *s)
{
    return !strcmp(s->name, "AH") || !strcmp(s->name, "AV");
}

bool dc_timed_level_add(const dc_select *s, dc_timed_level **levels, char **w, int n, int count, bool db)
{
    if (n != 2 + count || *w[1] < 'a' || *w[1] > 'z' || !strcmp(w[1], "omit") ||
        (db && !strcmp(w[1], "burst")) ||
        (excitation(s) && (!strcmp(w[1], "down") || !strcmp(w[1], "pulse"))) ||
        (!strcmp(s->name, "TL") && (!strcmp(w[1], "reset") || !strcmp(w[1], "step"))) ||
        (!strcmp(s->name, "AF") && (!strcmp(w[1], "peak") || !strcmp(w[1], "decay"))) ||
        w[1][strspn(w[1], "abcdefghijklmnopqrstuvwxyz0123456789-")] || lookup(*levels, w[1]))
        return false;
    dc_timed_level *l = clarus_datac_alloc(s->dc, sizeof *l);
    l->name = w[1];
    bool active = false;
    for (int j = 0; j < count; j++) {
        char *token = w[2 + j];
        size_t len = strlen(token);
        long long value;
        if (!strcmp(token, "-")) {
            l->value[j] = -1;
            continue;
        }
        active = true;
        if (db) {
            if (!gain(*levels, token, j, &l->value[j]))
                return false;
            continue;
        }
        if (!strncmp(token, "third(", 6) && token[len - 1] == ')') {
            token[len - 1] = 0;
            const dc_timed_level *base = lookup(*levels, token + 6);
            if (!base || base->value[j] < 0)
                return false;
            value = base->value[j] / 3;
        } else if (!clarus_datac_int(token, 0, 100, &value)) {
            return false;
        }
        l->value[j] = (int16_t)value;
    }
    if (!active)
        return false;
    l->next = *levels;
    *levels = l;
    return true;
}

/* The closure ends where the burst starts. Keep both R points even
   if they have the same value. A dash skips the entire gesture. */
static bool burst(dc_select **tracks, int count, unsigned row, const dc_timed_level *level)
{
    static const clarus_clm_tform times[] = {
        { CLARUS_AN_A, CLARUS_AN_A, 0, 1, 0 },
        { CLARUS_AN_R, CLARUS_AN_R, 0, 1, 0 },
        { CLARUS_AN_R, CLARUS_AN_R, 0, 1, 0 },
        { CLARUS_AN_B, CLARUS_AN_B, 0, 1, 0 }
    };
    for (int j = 0; j < count; j++) {
        if (level->value[j] < 0)
            continue;
        dc_action *a = &tracks[j]->actions[row];
        a->points = clarus_datac_alloc(tracks[j]->dc, sizeof times);
        memcpy(a->points, times, sizeof times);
        a->width = 5;
        a->values[1] = a->values[2] = 0;
        a->values[3] = a->values[4] = level->value[j];
    }
    return true;
}

/* The overall noise track has two recurring envelopes. Compute the
   levels here so the VM can return ordinary records. Keep the times
   symbolic, including a midpoint that coincides with another anchor. */
static bool envelope(dc_select *s, unsigned row, int line, const dc_timed_level *levels,
                     char **w, int n)
{
    dc_action *a = &s->actions[row];
    bool peak = !strcmp(w[0], "peak");
    int16_t high;
    if (n < 2 || !gain(levels, w[1], 0, &high) || high < (peak ? 10 : 15))
        return false;
    const clarus_clm_tform start = { CLARUS_AN_A, CLARUS_AN_A, 0, 1, 0 };
    const clarus_clm_tform release = { CLARUS_AN_R, CLARUS_AN_R, 0, 1, 0 };
    const clarus_clm_tform end = { CLARUS_AN_B, CLARUS_AN_B, 0, 1, 0 };
    if (peak) {
        clarus_clm_tform top = { CLARUS_AN_A, CLARUS_AN_R, 1, 2, 0 };
        if (n != 2 && (n != 4 || strcmp(w[2], "at") || !dc_time_form(s->dc, s->file, line, w[3], &top)))
            return false;
        a->points = clarus_datac_alloc(s->dc, 3 * sizeof *a->points);
        a->points[0] = start;
        a->points[1] = top;
        a->points[2] = release;
        a->values[1] = a->values[3] = (int16_t)(high - 10);
        a->values[2] = high;
        a->width = 4;
        return true;
    }

    int i = 2;
    int16_t initial = 0;
    bool closure = true;
    if (i < n && !strcmp(w[i], "release-only")) {
        closure = false;
        i++;
    } else if (i < n && !strcmp(w[i], "from")) {
        if (i + 1 == n || !gain(levels, w[i + 1], 0, &initial))
            return false;
        i += 2;
    }
    clarus_clm_tform hold = release, drop = release;
    hold.offset = 5;
    drop.offset = 6;
    if (i != n && (i + 3 != n || strcmp(w[i], "at") ||
                   !dc_time_form(s->dc, s->file, line, w[i + 1], &hold) ||
                   !dc_time_form(s->dc, s->file, line, w[i + 2], &drop)))
        return false;
    int k = closure ? 2 : 0;
    a->points = clarus_datac_alloc(s->dc, (size_t)(k + 4) * sizeof *a->points);
    if (closure) {
        a->points[0] = start;
        a->points[1] = release;
        a->values[1] = a->values[2] = initial;
    }
    a->points[k] = release;
    a->points[k + 1] = hold;
    a->points[k + 2] = drop;
    a->points[k + 3] = end;
    a->values[k + 1] = a->values[k + 2] = high;
    a->values[k + 3] = (int16_t)(high - 5);
    a->values[k + 4] = (int16_t)(high - 15);
    a->width = k + 5;
    return true;
}

/* Spectral tilt is held over intervals. A reset returns to zero at
   the first boundary, retaining two independently adjustable points
   at every joint. A step has two separate transition times. */
static bool tilt_intervals(dc_select *s, unsigned row, int line, const dc_timed_level *levels,
                           char **w, int n)
{
    dc_action *a = &s->actions[row];
    bool step = !strcmp(w[0], "step");
    int16_t first;
    if ((step ? n != 5 : n < 4 || n > 6) || !gain(levels, w[1], 0, &first))
        return false;
    int pairs = step ? 2 : n - 2;
    a->points = clarus_datac_alloc(s->dc, (size_t)(2 * pairs) * sizeof *a->points);
    a->width = 1 + 2 * pairs;
    a->points[0] = (clarus_clm_tform){ CLARUS_AN_A, CLARUS_AN_A, 0, 1, 0 };
    a->values[1] = a->values[2] = first;
    if (step) {
        if (!dc_time_form(s->dc, s->file, line, w[2], &a->points[1]) ||
            !gain(levels, w[3], 0, &a->values[3]) ||
            !dc_time_form(s->dc, s->file, line, w[4], &a->points[2]))
            return false;
        a->values[4] = a->values[3];
        a->points[3] = (clarus_clm_tform){ CLARUS_AN_R, CLARUS_AN_R, 0, 1, 0 };
        return true;
    }
    for (int i = 0; i < pairs; i++) {
        if (i) {
            a->points[2 * i] = a->points[2 * i - 1];
            a->values[2 * i + 1] = a->values[2 * i + 2] = 0;
        }
        if (!dc_time_form(s->dc, s->file, line, w[i + 2], &a->points[2 * i + 1]))
            return false;
    }
    return true;
}

/* A relative time follows the previous written point, including across
   a level change. A zero denominator marks it only in the compiler,
   until timed_attack has made both versions of the first point. */
static bool point_time(dc_select *s, int line, char *word, clarus_clm_tform *time)
{
    if (*word != '+' || !excitation(s))
        return dc_time_form(s->dc, s->file, line, word, time);
    char *unit = word + 1 + strspn(word + 1, "0123456789");
    if (unit == word + 1 || strcmp(unit, "ms"))
        return false;
    *unit = 0;
    long long delta;
    if (!clarus_datac_int(word + 1, 0, INT32_MAX, &delta))
        return false;
    *time = (clarus_clm_tform){ .offset = (int32_t)delta };
    return true;
}

static bool resolve_times(const dc_select *s, unsigned row)
{
    const dc_action *a = &s->actions[row];
    for (int i = 0; i + 1 < a->width; i++) {
        clarus_clm_tform *time = &a->points[i];
        if (time->den)
            continue;
        int32_t delta = time->offset;
        if (!i || time[-1].offset > INT32_MAX - delta) {
            clarus_datac_error(s->dc, s->file, s->lines[row],
                               i ? "relative time exceeds the signed offset limit" :
                                   "the first point needs an absolute time anchor");
            return false;
        }
        *time = time[-1];
        time->offset += delta;
    }
    return true;
}

/* Three or four holds alternate between two levels. Each hold keeps
   both of its time anchors, including coincident boundaries. */
static bool pulse(dc_select *s, unsigned row, int line, const dc_timed_level *levels, char **w, int n)
{
    dc_action *a = &s->actions[row];
    int16_t value[2];
    int points = n - 3;
    if ((points != 6 && points != 8) ||
        !gain(levels, w[1], 0, &value[0]) || !gain(levels, w[2], 0, &value[1]))
        return false;
    a->points = clarus_datac_alloc(s->dc, (size_t)points * sizeof *a->points);
    for (int i = 0; i < points; i++) {
        if (!point_time(s, line, w[i + 3], &a->points[i]))
            return false;
        a->values[i + 1] = value[(i / 2) % 2];
    }
    a->width = points + 1;
    return true;
}

/* A level applies until the next level name. A point need not
   advance time. Downstream voice rules address points by position. */
bool dc_timed_action(dc_select **tracks, int count, unsigned row, int line,
                     const dc_timed_level *levels, char **w, int n, bool db)
{
    dc_select *s = tracks[0];
    bool overall = db && !strcmp(s->name, "AF");
    bool tilt = db && !strcmp(s->name, "TL");
    bool source = db && excitation(s);
    int limit = (tilt || source) ? 8 : overall ? 6 : db ? 5 : 4;
    if (source && n && !strcmp(w[0], "pulse"))
        return pulse(s, row, line, levels, w, n);
    if (tilt && n && (!strcmp(w[0], "reset") || !strcmp(w[0], "step")))
        return tilt_intervals(s, row, line, levels, w, n);
    if (overall && n && (!strcmp(w[0], "peak") || !strcmp(w[0], "decay")))
        return envelope(s, row, line, levels, w, n);
    dc_timed_level literal;
    const dc_timed_level *level = NULL;
    bool needs_time = false;
    if (n == 1 && !strcmp(w[0], "omit")) {
        for (int j = 0; j < count; j++)
            tracks[j]->actions[row].width = 1;   /* An explicit empty shape. */
        return true;
    }
    bool release = db && !tilt && !source && n == 2 && !strcmp(w[0], "burst");
    for (int i = release ? 1 : 0; i < n; i++) {
        const dc_timed_level *next = lookup(levels, w[i]);
        /* One unambiguous column can use a dB value directly. */
        if (source && !strcmp(w[i], "down")) {
            int16_t amount;
            if (!level || needs_time || ++i == n ||
                !gain(levels, w[i], 0, &amount) || amount > level->value[0])
                return false;
            literal.value[0] = (int16_t)(level->value[0] - amount);
            next = &literal;
        } else if (!next && db && count == 1 && gain(levels, w[i], 0, literal.value))
            next = &literal;
        if (release)
            return next && burst(tracks, count, row, next);
        if (next) {
            if (needs_time)
                return false;
            level = next;
            needs_time = true;
            continue;
        }
        clarus_clm_tform time;
        if (!level || !point_time(s, line, w[i], &time))
            return false;
        needs_time = false;
        for (int j = 0; j < count; j++) {
            if (level->value[j] < 0)
                continue;
            dc_action *a = &tracks[j]->actions[row];
            if (!a->width) {
                a->points = clarus_datac_alloc(s->dc, (size_t)limit * sizeof *a->points);
                a->width = 1;
            }
            if (a->width > limit)
                return false;
            a->points[a->width - 1] = time;
            a->values[a->width++] = level->value[j];
        }
    }
    return level && !needs_time;
}

/* A dash in every point for this column leaves the decision to a
   later rule. Keep row indices aligned until all scopes are closed,
   then remove these rows before proof and instruction selection. */
bool dc_timed_finish(dc_select *s)
{
    unsigned n = 0;
    bool source = excitation(s);
    for (unsigned i = 0; i < s->header.rules; i++) {
        if (!s->actions[i].width) {
            if (i + 1 == s->header.rules)
                return false;
            continue;
        }
        if (source && !resolve_times(s, i))
            return false;
        if (i != n) {
            s->actions[n] = s->actions[i];
            s->rules[n] = s->rules[i];
            s->lines[n] = s->lines[i];
        }
        n++;
    }
    if (n != s->header.rules) {
        /* Remove tests used only by other tracks before the
           compiler creates sound sets and diagnostic predicates. */
        uint16_t *ids = clarus_datac_alloc(s->dc, s->header.terms * sizeof *ids);
        for (unsigned i = 0; i < n; i++)
            for (unsigned j = 0; j < s->rules[i].n; j++)
                ids[s->rules[i].ops[j] & DC_TEST_ID] = 1;
        unsigned kept = 0;
        for (unsigned i = 0; i < s->header.terms; i++) {
            if (ids[i]) {
                s->tests[kept] = s->tests[i];
                ids[i] = (uint16_t)kept++;
            }
        }
        for (unsigned i = 0; i < n; i++)
            for (unsigned j = 0; j < s->rules[i].n; j++) {
                uint16_t *op = &s->rules[i].ops[j];
                *op = (uint16_t)((*op & DC_NEGATE) | ids[*op & DC_TEST_ID]);
            }
        s->header.terms = (uint16_t)kept;
        s->header.rules = (uint16_t)n;
    }
    return n != 0;
}
