/* Compile explicit English spelling families into the ordinary sorted
   table/verbs. All morphology is resolved here, before synthesis. */
#include <stdlib.h>
#include <string.h>

#include "datac_int.h"

enum { FORMS = 4, PATTERNS = 64, LETTERS = 64 };
static const char *const roles[] = { "base", "third", "past", "ing", NULL };

typedef struct pattern {
    const char *name;
    const char *end[FORMS];
} pattern;

static bool spelling(const char *s)
{
    size_t n = strspn(s, "abcdefghijklmnopqrstuvwxyz");
    return n && n <= LETTERS && !s[n];
}

static bool define(pattern *p, char **w)
{
    const char *name = w[1];
    if (*name < 'a' || *name > 'z' || name[strspn(name, "abcdefghijklmnopqrstuvwxyz-")] ||
        strlen(name) > 32 || !strcmp(name, "only"))
        return false;
    p->name = name;
    for (int i = 0; i < FORMS; i++) {
        const char *s = w[i + 2];
        if (!strcmp(s, "-"))
            s = "";
        else if (!spelling(s))
            return false;
        for (int k = 0; k < i; k++)
            if (!strcmp(p->end[k], s))
                return false;
        p->end[i] = s;
    }
    return true;
}

static bool noun_roles(char *s, int n, bool noun[FORMS])
{
    if (strncmp(s, "noun=", 5))
        return false;
    for (s += 5; ; ) {
        char *next = strchr(s, ',');
        if (next)
            *next++ = 0;
        int i = dc_name_find(roles, s);
        if (i < 0 || i >= n || noun[i])
            return false;
        noun[i] = true;
        if (!next)
            return true;
        s = next;
    }
}

static int order(const void *a, const void *b)
{
    const clarus_datac_line *x = a, *y = b;
    return strcmp(x->text, y->text);
}

static int compile(clarus_datac *dc, clarus_datac_file *const *file, int nfile)
{
    clarus_datac_file *f = file[0];
    if (nfile != 1 || f->kind_arg) {
        clarus_datac_error(dc, f, 0, "use a single verbs file with no kind argument");
        return -1;
    }
    pattern *all = clarus_datac_alloc(dc, PATTERNS * sizeof *all);
    int count = 0;
    clarus_datac_file *table = clarus_datac_alloc(dc, sizeof *table);
    *table = *f;
    table->kind_arg = "verbs";
    table->nline = 0;
    if (f->nline > 1000000) {
        clarus_datac_error(dc, f, 0, "too many verb source lines");
        return -1;
    }
    table->line = clarus_datac_alloc(dc, (size_t)f->nline * FORMS * sizeof *table->line);
    for (int j = 0; j < f->nline; j++) {
        clarus_datac_line *l = &f->line[j];
        if (clarus_datac_skip(l))
            continue;
        char *w[6];
        int n = clarus_datac_words(l->text, w, CLARUS_COUNT(w));
        if (n == 0)
            continue;
        if (n == 6 && !strcmp(w[0], "@pattern")) {
            if (count == PATTERNS || !define(&all[count], w)) {
                clarus_datac_error(dc, f, l->no, "expected a pattern name and four distinct endings (up to %d patterns)", PATTERNS);
                return -1;
            }
            for (int k = 0; k < count; k++)
                if (!strcmp(all[k].name, w[1])) {
                    clarus_datac_error(dc, f, l->no, "duplicate pattern '%s'", w[1]);
                    return -1;
                }
            count++;
            continue;
        }
        if ((n != 2 && n != 3) || !spelling(w[0])) {
            clarus_datac_error(dc, f, l->no, "expected @pattern NAME BASE THIRD PAST ING or WORD PATTERN [noun=...]");
            return -1;
        }
        const pattern *p = NULL;
        for (int k = 0; k < count; k++)
            if (!strcmp(all[k].name, w[1]))
                p = &all[k];
        if (!p && strcmp(w[1], "only")) {
            clarus_datac_error(dc, f, l->no, "unknown verb pattern '%s'", w[1]);
            return -1;
        }
        int forms = p ? FORMS : 1;
        bool noun[FORMS] = { false };
        if (n == 3 && !noun_roles(w[2], forms, noun)) {
            clarus_datac_error(dc, f, l->no, "expected distinct noun roles from base,third,past,ing (only takes base)");
            return -1;
        }
        size_t len = strlen(w[0]), drop = p ? strlen(p->end[0]) : 0;
        if (p && (drop > len || strcmp(w[0] + len - drop, p->end[0]))) {
            clarus_datac_error(dc, f, l->no, "'%s' must end in '%s' for %s", w[0], p->end[0], p->name);
            return -1;
        }
        size_t stem = len - drop;
        for (int i = 0; i < forms; i++) {
            const char *ending = p ? p->end[i] : "";
            size_t size = stem + strlen(ending);
            if (!size || size > LETTERS) {
                clarus_datac_error(dc, f, l->no, "expanded verb must contain 1..%d letters", LETTERS);
                return -1;
            }
            const char *label = noun[i] ? "\tverb-noun" : "\tverb";
            char *text = clarus_datac_alloc(dc, size + strlen(label) + 1);
            memcpy(text, w[0], stem);
            memcpy(text + stem, ending, size - stem);
            strcpy(text + size, label);
            table->line[table->nline++] = (clarus_datac_line){ text, size + strlen(label), l->no };
        }
    }
    if (!table->nline) {
        clarus_datac_error(dc, f, 0, "empty verb list");
        return -1;
    }
    /* A spelling can have both roles, but only one source. */
    qsort(table->line, (size_t)table->nline, sizeof *table->line, order);
    for (int i = 1; i < table->nline; i++) {
        const clarus_datac_line *l = table->line + i;
        size_t n = strcspn(l->text, "\t");
        if (!strncmp(l->text, l[-1].text, n + 1)) {
            clarus_datac_error(dc, f, l->no, "duplicate verb '%.*s' also from line %d", (int)n, l->text, l[-1].no);
            return -1;
        }
    }
    return dc_kind_find("table")->compile(dc, &table, 1);
}

const clarus_datac_kind clarus_datac_kind_verbs = { "verbs", CLARUS_DP_TABLES, compile, NULL };
