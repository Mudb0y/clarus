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

bool dc_timed_level_add(clarus_datac *dc, dc_timed_level **levels, char **w, int n, int count, bool db)
{
    if (n != 2 + count || *w[1] < 'a' || *w[1] > 'z' || !strcmp(w[1], "omit") ||
        (db && !strcmp(w[1], "burst")) ||
        w[1][strspn(w[1], "abcdefghijklmnopqrstuvwxyz0123456789-")] || lookup(*levels, w[1]))
        return false;
    dc_timed_level *l = clarus_datac_alloc(dc, sizeof *l);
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
            if (!decibels(token, &l->value[j]))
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

/* A level applies until the next level name. A point need not
   advance time. Downstream voice rules address points by position. */
bool dc_timed_action(dc_select **tracks, int count, unsigned row, int line,
                     const dc_timed_level *levels, char **w, int n, bool db)
{
    dc_select *s = tracks[0];
    int limit = db ? 5 : 4;
    dc_timed_level literal;
    const dc_timed_level *level = NULL;
    bool needs_time = false;
    if (n == 1 && !strcmp(w[0], "omit")) {
        for (int j = 0; j < count; j++)
            tracks[j]->actions[row].width = 1;   /* An explicit empty shape. */
        return true;
    }
    bool release = db && n == 2 && !strcmp(w[0], "burst");
    for (int i = release ? 1 : 0; i < n; i++) {
        const dc_timed_level *next = lookup(levels, w[i]);
        /* One unambiguous column can use a dB value directly. */
        if (!next && db && count == 1 && decibels(w[i], literal.value))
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
        if (!level || !dc_time_form(s->dc, s->file, line, w[i], &time))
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
    for (unsigned i = 0; i < s->header.rules; i++) {
        if (!s->actions[i].width) {
            if (i + 1 == s->header.rules)
                return false;
            continue;
        }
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
