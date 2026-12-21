/* Shared articulatory classes are sets of inventory IDs. Resolve these
   before compiling the timing and acoustic rules. The VM never needs
   class or feature inputs to stand in for a sound ID. */
#include <string.h>

#include "dc_select.h"

static bool define(clarus_datac *dc, char **w, int n)
{
    if (n < 4 || strcmp(w[0], "group") || strcmp(w[2], "where") ||
        dc_group_sound(dc, w[1]) >= 0 || !strcmp(w[1], "unlisted") || strchr(w[1], ','))
        return false;
    for (dc_group *g = dc->sound_groups; g; g = g->next)
        if (!strcmp(g->name, w[1]))
            return false;

    /* Each alternative has its own attribute mask. Combine their
       matches before applying the inventory-specific exceptions. */
    bool *selected = clarus_datac_alloc(dc, (size_t)dc->nsound * sizeof *selected);
    int i = 3;
    for (;;) {
        int first = i, klass = -1;
        uint32_t mask = 0, value = 0;
        for (; i < n && strcmp(w[i], "or") && strcmp(w[i], "plus") && strcmp(w[i], "except"); i++) {
            if (!strncmp(w[i], "class=", 6)) {
                if (klass >= 0 || (klass = dc_name_find(dc_class_name, w[i] + 6)) <= 0)
                    return false;
            } else if (!dc_sound_filter(w[i], &mask, &value)) {
                return false;
            }
        }
        if (first == i)
            return false;
        for (int k = 0; k < dc->nsound; k++)
            if ((klass < 0 || dc->sound[k].klass == klass) && (dc->sound[k].feat & mask) == value)
                selected[k] = true;
        if (i == n || strcmp(w[i], "or"))
            break;
        i++;
    }
    if (i == n - 1)
        return false;
    if (i < n) {
        bool add = !strcmp(w[i], "plus");
        while (++i < n) {
            int k = dc_group_sound(dc, w[i]);
            if (k < 0 || k >= dc->nsound || selected[k] == add)
                return false;
            selected[k] = add;
        }
    }
    dc_group *g = clarus_datac_alloc(dc, sizeof *g);
    g->name = w[1];
    g->members = clarus_datac_alloc(dc, (size_t)dc->nsound * sizeof *g->members);
    for (int k = 0; k < dc->nsound; k++)
        if (selected[k])
            g->members[g->n++] = k;
    if (!g->n)
        return false;
    g->next = dc->sound_groups;
    dc->sound_groups = g;
    return true;
}

static int compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    if (!dc->has_features) {
        clarus_datac_error(dc, file[0], 0, "shared sound groups need phones.tsv and phones-features.tsv");
        return -1;
    }
    for (int i = 0; i < nfile; i++) {
        clarus_datac_file *f = file[i];
        if (f->kind_arg) {
            clarus_datac_error(dc, f, 0, "unexpected groups argument");
            return -1;
        }
        for (int j = 0; j < f->nline; j++) {
            clarus_datac_line *l = &f->line[j];
            if (clarus_datac_skip(l))
                continue;
            char *w[128];
            int n = clarus_datac_words(l->text, w, CLARUS_COUNT(w));
            if (!define(dc, w, n)) {
                clarus_datac_error(dc, f, l->no, "expected a unique, nonempty sound group: "
                                  "group NAME where FEATURES [or FEATURES ...] [plus|except SOUNDS]");
                return -1;
            }
        }
    }
    return 0;
}

const clarus_datac_kind clarus_datac_kind_groups = { "groups", CLARUS_DP_TABLES, compile, NULL };
