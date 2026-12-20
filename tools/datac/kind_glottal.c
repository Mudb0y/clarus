/* Glottal source levels and their ordered time anchors. Both tracks
   can follow one gesture, with separate values and entry histories. */
#include <string.h>

#include "dc_select.h"

struct dc_glottal_level {
    dc_glottal_level *next;
    const char *name;
    int16_t value[2];
};

static const dc_glottal_level *lookup(const dc_glottal_level *levels, const char *name)
{
    for (; levels; levels = levels->next)
        if (!strcmp(levels->name, name))
            return levels;
    return NULL;
}

bool dc_glottal_level_add(clarus_datac *dc, dc_glottal_level **levels, char **w, int n, int count)
{
    if (n != 2 + count || *w[1] < 'a' || *w[1] > 'z' || !strcmp(w[1], "omit") ||
        w[1][strspn(w[1], "abcdefghijklmnopqrstuvwxyz0123456789-")] || lookup(*levels, w[1]))
        return false;
    dc_glottal_level *l = clarus_datac_alloc(dc, sizeof *l);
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
        if (!strncmp(token, "third(", 6) && token[len - 1] == ')') {
            token[len - 1] = 0;
            const dc_glottal_level *base = lookup(*levels, token + 6);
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

/* A level applies until the next level name. A point need not
   advance time. Downstream voice rules address points by position. */
bool dc_glottal_action(dc_select **tracks, int count, unsigned row, int line,
                       const dc_glottal_level *levels, char **w, int n)
{
    dc_select *s = tracks[0];
    const dc_glottal_level *level = NULL;
    bool needs_time = false;
    if (n == 1 && !strcmp(w[0], "omit")) {
        for (int j = 0; j < count; j++)
            tracks[j]->actions[row].width = 1;   /* An explicit empty shape. */
        return true;
    }
    for (int i = 0; i < n; i++) {
        const dc_glottal_level *next = lookup(levels, w[i]);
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
                a->points = clarus_datac_alloc(s->dc, 4 * sizeof *a->points);
                a->width = 1;
            }
            if (a->width > 4)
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
bool dc_glottal_finish(dc_select *s)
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
        /* Remove tests used only by the other track before the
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

static int compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    if (nfile != 1 || file[0]->kind_arg) {
        clarus_datac_error(dc, file[0], 0, "expected one glottal source file without arguments");
        return -1;
    }
    return dc_parse_scalar(dc, file[0], 0, 1, DC_GLOTTAL);
}

const clarus_datac_kind clarus_datac_kind_glottal = { "glottal", CLARUS_DP_SETUP, compile, NULL };
