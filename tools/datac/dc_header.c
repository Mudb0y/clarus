/*
 * tools/datac/dc_header.c -- reading a data file and holding it to the provenance rules.
 *
 * Every data file begins with a provenance header (`#: clarus-data 1`, docs/FORMATS.md). This checks
 * header syntax, origin validity for the file's kind and location, third-party notice/citation
 * registration, readback size bounds, and measured-model output metadata (`unseen_n`, `unseen_exact`,
 * and entry-to-context ratio checks).
 */
#include <stdlib.h>
#include <string.h>

#include "datac_int.h"

/* Synthetic fixture language tags accepted in test fixture packs with authored data. */
static const char *const test_only_lang[] = { "zz", NULL };

/* Maximum byte size for readback metadata tables. */
enum { READBACK_MAX = 65536 };

/* Minimum held-out evaluation count required for measured model outputs by class. */
static const struct { const char *klass; long long floor; } unseen_floor[] = {
    { "constant", 1000 }, { "tree", 1000 }, { "form", 1000 }, { "table", 1000 }
};

#define O(x) (1u << CLARUS_DO_##x)

/* Data kinds, allowed origins, and whether the kind defines acoustic/sound parameters. */
static const struct kind_rule {
    const char *kind;
    unsigned    origins;
    bool        sound;
} kind_rule[] = {
    { "language",  O(AUTHORED) | O(SPEC),                                 false },
    { "charset",   O(AUTHORED) | O(SPEC),                                 false },
    { "inventory", O(SPEC) | O(AUTHORED),                                 false },
    { "segments",  O(AUTHORED) | O(MEASURED),                             false },
    { "rhythm",    O(MEASURED),                                           true  },
    { "pitch",     O(MEASURED),                                           true  },
    { "counts",    O(MEASURED),                                           true  },
    { "frication", O(MEASURED),                                           true  },
    { "excitation", O(MEASURED),                                          true  },
    { "tilt", O(MEASURED),                                                true  },
    { "glottal", O(MEASURED),                                             true  },
    { "bands", O(MEASURED),                                               true  },
    { "heights", O(MEASURED),                                             true  },
    { "placement", O(MEASURED),                                           true  },
    { "adjustments", O(MEASURED),                                         true  },
    { "accents",   O(MEASURED),                                           true  },
    { "duration",  O(MEASURED),                                           true  },
    { "groups",    O(MEASURED),                                           true  },
    { "features",  O(AUTHORED) | O(LITERATURE),                           false },
    { "mouth",     O(READBACK),                                           true  },
    { "presets",   O(SPEC),                                               true  },
    { "setup",     O(READBACK),                                           true  },
    { "codes",     O(READBACK),                                           true  },
    { "model",     O(MEASURED),                                           true  },
    { "voice",     O(MEASURED),                                           true  },
    { "layout",    O(MEASURED),                                           true  },
    { "expected",  O(MEASURED),                                           true  },
    { "dict",      O(OPEN_DATA) | O(AUTHORED) | O(LITERATURE),            false },
    { "lexicon",   O(OPEN_DATA) | O(AUTHORED) | O(LITERATURE),            false },
    { "lts",       O(AUTHORED) | O(OPEN_DATA),                            false },
    { "verbs",     O(AUTHORED) | O(OPEN_DATA),                            false },
    { "table",     O(AUTHORED) | O(LITERATURE) | O(OPEN_DATA) | O(SPEC),  false }
};

/* Kinds a header may name that are not data files: clarus-datac is not given those. */
static const char *const test_kind[] = {
    "cases", "vector", "session", "text", "selfhash", "baseline", "mask", NULL
};

static const struct kind_rule *rule_of(const char *kind)
{
    for (size_t i = 0; i < CLARUS_COUNT(kind_rule); i++)
        if (strcmp(kind_rule[i].kind, kind) == 0)
            return &kind_rule[i];
    return NULL;
}

static char *trim(char *s)
{
    size_t n;

    while (*s == ' ')
        s++;
    n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\r'))
        s[--n] = '\0';
    return s;
}

static bool starts(const char *s, const char *prefix)
{
    return strncmp(s, prefix, strlen(prefix)) == 0;
}

/* "spec NN ..." or "readme <tool> ...": specification or tool reference source format. */
static bool lab_source(const char *s)
{
    if (starts(s, "spec "))
        return clarus_is_digit((unsigned char)s[5]) && clarus_is_digit((unsigned char)s[6]);
    return starts(s, "readme ") && s[7] != '\0' && s[7] != ' ';
}

/* The length of the name s begins with ([A-Za-z0-9._-]+), or 0 if what follows it is neither the
   end nor a space. */
static size_t name_len(const char *s)
{
    size_t n = strspn(s, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-");

    return s[n] == '\0' || s[n] == ' ' ? n : 0;
}

/* ---- where a file lies ----------------------------------------------------------------------- */

/* The place of a path as it was named: .../lang/<tag>/data/<file> is a language's data, with its
   tag in *tag; .../tests/vectors/<module>/packs/<name>/<file> is a fixture pack. */
static int place_of(clarus_datac *dc, const char *path, const char **tag)
{
    const char *comp[6] = { "", "", "", "", "", "" };   /* the last six components, last first */
    size_t len[6] = { 0, 0, 0, 0, 0, 0 };
    const char *end = path + strlen(path);
    int n = 0;

    while (n < 6 && end > path) {
        const char *start = end;

        while (start > path && start[-1] != '/')
            start--;
        if (end > start) {              /* an empty component ("a//b") is passed over */
            comp[n] = start;
            len[n] = (size_t)(end - start);
            n++;
        }
        end = start > path ? start - 1 : path;
    }
#define IS(i, word) (len[i] == strlen(word) && memcmp(comp[i], word, len[i]) == 0)
    if (n >= 4 && IS(1, "data") && IS(3, "lang")) {
        char *t = clarus_datac_alloc(dc, len[2] + 1);

        memcpy(t, comp[2], len[2]);
        *tag = t;
        return CLARUS_DPL_DATA;
    }
    if (n >= 6 && IS(2, "packs") && IS(4, "vectors") && IS(5, "tests"))
        return CLARUS_DPL_FIXTURE;
#undef IS
    return CLARUS_DPL_OTHER;
}

/* ---- third-party material -------------------------------------------------------------------- */

/* An open data set by name: its notice exists and names a licence of the lead's list. Add the
   notice to the pack's manifest. */
static void check_dataset(clarus_datac *dc, const clarus_datac_file *f, int line, const char *s,
                          const char *what)
{
    size_t n = name_len(s), size = 0;
    char *name, *path, *text, *lic, *eol;
    uint8_t *raw;

    if (n == 0) {
        clarus_datac_error(dc, f, line, "%s begins with the data set's name (letters, digits, . _ -)", what);
        return;
    }
    name = clarus_datac_alloc(dc, n + 1);
    memcpy(name, s, n);
    if (!dc_root_has(dc, "notices", name, ".txt")) {
        clarus_datac_error(dc, f, line, "data set '%s' is third-party data and has no notice: "
                        "%s/notices/%s.txt does not exist", name, dc->root, name);
        return;
    }
    /* The notice's licence must be listed in notices/LICENCES. */
    path = clarus_datac_alloc(dc, strlen(dc->root) + n + 32);
    sprintf(path, "%s/notices/%s.txt", dc->root, name);
    raw = dc_slurp(path, &size);
    text = clarus_datac_alloc(dc, size + 2);
    if (raw != NULL)
        memcpy(text + 1, raw, size);
    free(raw);
    text[0] = '\n';
    lic = strstr(text, "\nLicence:");
    if (lic == NULL) {
        clarus_datac_error(dc, f, line, "the notice of data set '%s' names no licence ('Licence: ...')", name);
        return;
    }
    lic = lic + 9 + strspn(lic + 9, " \t");
    eol = lic + strcspn(lic, "\r\n");
    *eol = '\0';
    while (eol > lic && (eol[-1] == ' ' || eol[-1] == '\t'))
        *--eol = '\0';
    /* A notice names one licence, or several of them separated by semicolons (a source that is under
       two: each is read and listed). */
    sprintf(path, "%s/notices/LICENCES", dc->root);
    raw = dc_slurp(path, &size);
    {
        char *all = NULL;

        if (raw != NULL) {
            all = clarus_datac_alloc(dc, size + 1);
            memcpy(all, raw, size);
            free(raw);
        }
        for (char *piece = lic, *more; piece != NULL; piece = more) {
            char *want;
            bool listed = false;

            more = strchr(piece, ';');
            if (more != NULL)
                *more++ = '\0';
            want = trim(piece);
            for (const char *l = all; l != NULL && *l != '\0';) {
                size_t len = strcspn(l, "\n");
                const char *e = l + len;
                const char *b = l;

                while (b < e && *b == ' ')
                    b++;
                while (e > b && (e[-1] == ' ' || e[-1] == '\r'))
                    e--;
                if (l[0] != '#' && *want != '\0' && strlen(want) == (size_t)(e - b) && memcmp(b, want, (size_t)(e - b)) == 0)
                    listed = true;
                l += len + (l[len] == '\n');
            }
            if (!listed)
                clarus_datac_error(dc, f, line, "the licence of data set '%s', '%s', is not one of %s/notices/LICENCES",
                                name, want, dc->root);
        }
    }
    dc_notice_add(dc, name);
}

static void check_secondary_source(clarus_datac *dc, const clarus_datac_file *f, int line, char *seg,
                                   const char *kind)
{
    static const char tok_chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-";
    size_t n;
    char *tok;

    seg = trim(seg);
    if (*seg == '\0')
        return;
    if (strcmp(seg, "cite") == 0 || starts(seg, "cite ")) {
        if (seg[4] == '\0' || seg[5] == '\0') {
            clarus_datac_error(dc, f, line, "a citation begins with the key of its source "
                            "(letters, digits, . _ -): 'cite <key> ...'");
            return;
        }
        dc_cite_check(dc, f, line, seg + 5, strcspn(seg + 5, " "), kind);
        return;
    }
    n = strspn(seg, tok_chars);
    if (n == 0 || (seg[n] != '\0' && seg[n] != ' ' && seg[n] != ',' && seg[n] != '('))
        return;
    tok = clarus_datac_alloc(dc, n + 1);
    memcpy(tok, seg, n);
    if (dc_root_has(dc, "notices/cite", tok, ".txt"))
        dc_cite_check(dc, f, line, tok, n, kind);
    else if (dc_root_has(dc, "notices", tok, ".txt"))
        check_dataset(dc, f, line, tok, "a secondary open-data source");
}

static void scan_note_datasets(clarus_datac *dc, const clarus_datac_file *f, int line, const char *note)
{
    static const char tok_chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-";

    for (const char *p = note; *p != '\0';) {
        size_t n;
        char *tok;

        if (strchr(tok_chars, (unsigned char)*p) == NULL) {
            p++;
            continue;
        }
        n = strspn(p, tok_chars);
        tok = clarus_datac_alloc(dc, n + 1);
        memcpy(tok, p, n);
        if (dc_root_has(dc, "notices", tok, ".txt")) {
            check_dataset(dc, f, line, tok, "a note");
        } else if (p >= note + 8 && memcmp(p - 8, "notices/", 8) == 0 &&
                   n > 4 && strcmp(tok + n - 4, ".txt") == 0) {
            tok[n - 4] = '\0';
            if (dc_root_has(dc, "notices", tok, ".txt"))
                check_dataset(dc, f, line, tok, "a note");
        }
        p += n;
    }
}

/* ---- "#: output" ----------------------------------------------------------------------------- */

/* "#: output NAME class=K observations=N contexts=N entries=N unseen_n=N unseen_exact=X": how
   much of a model an output of a measured model is, and what it must keep to. */
static void parse_output(clarus_datac *dc, clarus_datac_file *f, int line, char *rest, clarus_datac_output *o)
{
    char *w[24];
    int n = clarus_datac_words(rest, w, 24);
    bool has_obs = false, has_ctx = false, has_ent = false;

    memset(o, 0, sizeof *o);
    o->line = line;
    o->unseen_n = -1;
    o->support = -1;
    if (n < 1) {
        clarus_datac_error(dc, f, line, "'#: output' names an output of the model and says class=, "
                        "observations=, contexts=, entries=, unseen_n= and unseen_exact=");
        return;
    }
    o->name = w[0];
    for (int i = 1; i < n; i++) {
        char *eq = strchr(w[i], '=');
        const char *v;

        if (eq == NULL) {
            clarus_datac_error(dc, f, line, "output %s: '%s' is not of the form key=value", o->name, w[i]);
            continue;
        }
        *eq = '\0';
        v = eq + 1;
        if (strcmp(w[i], "class") == 0) {
            o->klass = v;
        } else if (strcmp(w[i], "observations") == 0) {
            has_obs = clarus_datac_int(v, 1, 0x7FFFFFFFFFFFLL, &o->observations);
        } else if (strcmp(w[i], "contexts") == 0) {
            has_ctx = clarus_datac_int(v, 1, 0x7FFFFFFFFFFFLL, &o->contexts);
        } else if (strcmp(w[i], "entries") == 0) {
            has_ent = clarus_datac_int(v, 1, 0x7FFFFFFFFFFFLL, &o->entries);
        } else if (strcmp(w[i], "unseen_n") == 0) {
            if (!clarus_datac_int(v, 0, 0x7FFFFFFFFFFFLL, &o->unseen_n)) {
                o->unseen_n = -1;
                clarus_datac_error(dc, f, line, "output %s: unseen_n=%s is not a whole number", o->name, v);
            }
        } else if (strcmp(w[i], "unseen_exact") == 0) {
            char *end = NULL;
            double x = strtod(v, &end);

            o->has_unseen = end != v && *end == '\0' && x >= 0.0 && x <= 1.0;
            if (!o->has_unseen)
                clarus_datac_error(dc, f, line, "output %s: unseen_exact=%s is not a share between 0 and 1",
                                o->name, v);
        } else if (strcmp(w[i], "ground") == 0) {
            /* the second ground of docs/FORMATS.md section 2: supportN, N a whole number */
            if (strncmp(v, "support", 7) != 0 || !clarus_datac_int(v + 7, 0, 0x7FFFFFFFFFFFLL, &o->support)) {
                o->support = -1;
                clarus_datac_error(dc, f, line, "output %s: ground=%s is not of the form supportN (docs/FORMATS.md "
                                "section 2)", o->name, v);
            }
        }
        /* Anything else a fitter adds for its readers (fit_exact=...) is its own business. */
    }
    if (o->klass == NULL || (strcmp(o->klass, "constant") != 0 && strcmp(o->klass, "tree") != 0 &&
                             strcmp(o->klass, "form") != 0 && strcmp(o->klass, "table") != 0)) {
        clarus_datac_error(dc, f, line, "output %s: class= must be constant, tree, form or table", o->name);
        o->klass = NULL;
    }
    if (!has_obs || !has_ctx || !has_ent) {
        clarus_datac_error(dc, f, line, "output %s: observations=, contexts= and entries= must each be "
                        "given, as a whole number above 0", o->name);
        return;
    }
    if (o->contexts > o->observations)
        clarus_datac_error(dc, f, line, "output %s: %lld distinct contexts cannot come from %lld observations",
                        o->name, o->contexts, o->observations);
    if (!o->has_unseen)
        clarus_datac_error(dc, f, line, "output %s: no unseen_exact=: a measured model says how it does on "
                        "contexts its fit never saw", o->name);
    if (o->klass != NULL) {
        long long floor = 0;

        for (size_t k = 0; k < CLARUS_COUNT(unseen_floor); k++)
            if (strcmp(unseen_floor[k].klass, o->klass) == 0)
                floor = unseen_floor[k].floor;
        if (o->unseen_n < floor)
            clarus_datac_error(dc, f, line, "output %s: unseen_n=%lld is below %lld, the least an output of "
                            "class %s must have been tried on: it has not been shown to generalise",
                            o->name, o->unseen_n < 0 ? 0 : o->unseen_n, floor, o->klass);
    }
    /* A table spends an entry a cell, and a table of readings is what the quarter is there to
       refuse. A tree is held to it where its leaves can be counted (kind_model.c), because the
       least tree is exempt: see there. */
    if (o->klass != NULL && strcmp(o->klass, "table") == 0 && o->entries > o->contexts / 4)
        clarus_datac_error(dc, f, line, "output %s: %lld entries for %lld distinct contexts is more than a "
                        "quarter: that is a list of readings, not a model",
                        o->name, o->entries, o->contexts);
}

/* ---- the header ------------------------------------------------------------------------------ */

/* The header: lines[0..n). Returns how many lines it took, and leaves f->kind NULL if the file
   cannot be compiled at all. */
static int parse_header(clarus_datac *dc, clarus_datac_file *f, clarus_datac_line *line, int n, size_t size)
{
    const char *kind = NULL, *lang = NULL, *origin = NULL, *source = NULL;
    const char *rule_line = NULL, *dir_tag = NULL;
    int nkind = 0, nlang = 0, norigin = 0, nsource = 0, ncorpus = 0, noutput = 0, capoutput = 0;
    int nnote = 0, capnote = 0;
    int source_line = 0;
    clarus_datac_output *output = NULL;
    struct { int line; const char *text; } *notes = NULL;
    const struct kind_rule *rule;
    int errors = dc->nerror;
    int i, o = -1;
    char *src_copy, *seg0, *semi;

    if (n == 0 || strcmp(trim(line[0].text), "#: clarus-data 1") != 0) {
        clarus_datac_error(dc, f, 1, "does not begin with the provenance header: the first line of every "
                        "data file is '#: clarus-data 1'");
        return 0;
    }
    for (i = 1; i < n && starts(line[i].text, "#:"); i++) {
        char *key, *rest;

        if (strchr(line[i].text, '\t') != NULL) {
            clarus_datac_error(dc, f, line[i].no, "a header line holds no tab");
            continue;
        }
        key = trim(line[i].text + 2);
        rest = key + strcspn(key, " ");
        if (*rest != '\0')
            *rest++ = '\0';
        rest = trim(rest);
        if (strcmp(key, "kind") == 0) {
            char *arg = rest + strcspn(rest, " ");

            if (*arg != '\0')
                *arg++ = '\0';
            arg = trim(arg);
            if (strchr(arg, ' ') != NULL)
                clarus_datac_error(dc, f, line[i].no, "'#: kind' takes a kind and at most one name");
            kind = rest;
            f->kind_arg = *arg != '\0' ? arg : NULL;
            nkind++;
        } else if (strcmp(key, "lang") == 0) {
            lang = rest;
            nlang++;
        } else if (strcmp(key, "origin") == 0) {
            origin = rest;
            norigin++;
        } else if (strcmp(key, "source") == 0) {
            source = rest;
            source_line = line[i].no;
            nsource++;
        } else if (strcmp(key, "corpus") == 0) {
            ncorpus++;
            if (*rest == '\0')
                clarus_datac_error(dc, f, line[i].no, "'#: corpus' says nothing");
        } else if (strcmp(key, "tool") == 0) {
            (void)rest;
        } else if (strcmp(key, "result") == 0) {
            (void)rest;
        } else if (strcmp(key, "rule") == 0) {
            rule_line = rest;
        } else if (strcmp(key, "output") == 0) {
            if (noutput == capoutput) {
                clarus_datac_output *more = clarus_datac_alloc(dc, (size_t)(capoutput * 2 + 16) * sizeof *more);

                if (noutput > 0)
                    memcpy(more, output, (size_t)noutput * sizeof *more);
                output = more;
                capoutput = capoutput * 2 + 16;
            }
            parse_output(dc, f, line[i].no, rest, &output[noutput++]);
        } else if (strcmp(key, "note") == 0) {
            if (nnote == capnote) {
                void *more = clarus_datac_alloc(dc, (size_t)(capnote * 2 + 8) * sizeof *notes);

                if (nnote > 0)
                    memcpy(more, notes, (size_t)nnote * sizeof *notes);
                notes = more;
                capnote = capnote * 2 + 8;
            }
            notes[nnote].line = line[i].no;
            notes[nnote].text = rest;
            nnote++;
        } else {
            clarus_datac_error(dc, f, line[i].no, "'#: %s' is not a line of the provenance header (clarus-data, "
                            "kind, lang, origin, source, corpus, tool, rule, output, result, note)", key);
        }
    }
    f->output = output;
    f->noutput = noutput;
    for (int j = i; j < n; j++)
        if (starts(line[j].text, "#:"))
            clarus_datac_error(dc, f, line[j].no, "a header line after the header's end: the header is the "
                            "'#:' lines the file begins with");

    if (nkind != 1 || kind == NULL || *kind == '\0')
        clarus_datac_error(dc, f, 0, "the header needs one '#: kind' line and has %d", nkind);
    if (nlang != 1 || lang == NULL || *lang == '\0')
        clarus_datac_error(dc, f, 0, "the header needs one '#: lang' line (a language's tag, or - for none) "
                        "and has %d", nlang);
    if (norigin != 1 || origin == NULL || *origin == '\0')
        clarus_datac_error(dc, f, 0, "the header needs one '#: origin' line and has %d: a file has one "
                        "origin, and a table whose parts differ in origin is several files", norigin);
    if (nsource != 1 || source == NULL || *source == '\0')
        clarus_datac_error(dc, f, 0, "the header needs one '#: source' line and has %d", nsource);
    if (dc->nerror != errors)
        return i;

    rule = rule_of(kind);
    if (rule == NULL) {
        if (dc_name_find(test_kind, kind) >= 0)
            clarus_datac_error(dc, f, 0, "kind '%s' is a kind of test file; clarus-datac compiles data files", kind);
        else
            clarus_datac_error(dc, f, 0, "unknown kind '%s'", kind);
        return i;
    }
    if (strcmp(lang, "-") != 0 &&
        (strlen(lang) < 2 || strlen(lang) > 7 || strspn(lang, "abcdefghijklmnopqrstuvwxyz") != strlen(lang))) {
        clarus_datac_error(dc, f, 0, "'#: lang %s' is neither a language's tag nor -", lang);
        return i;
    }
    for (int k = 0; k < CLARUS_DO_N; k++)
        if (strcmp(origin, dc_origin_name(k)) == 0)
            o = k;
    if (o < 0) {
        clarus_datac_error(dc, f, 0, "unknown origin '%s': the origins are literature, open-data, spec, "
                        "authored, measured, readback and own-output, and no others", origin);
        return i;
    }

    /* Where the file lies decides whose language it belongs to and whether it is a fixture file. */
    f->place = place_of(dc, f->path, &dir_tag);
    if (f->place == CLARUS_DPL_DATA) {
        if (strcmp(lang, dir_tag) != 0)
            clarus_datac_error(dc, f, 0, "'#: lang %s' in the directory of language '%s'", lang, dir_tag);
        f->test_only = dc_name_find(test_only_lang, dir_tag) >= 0;
    } else if (f->place == CLARUS_DPL_FIXTURE) {
        if (strcmp(lang, "-") != 0 && dc_name_find(test_only_lang, lang) < 0)
            clarus_datac_error(dc, f, 0, "a fixture pack uses a fixture language or none (-), not '%s'",
                            lang);
        f->test_only = true;
    }

    if (!((rule->origins >> o) & 1u) && !(f->test_only && o == CLARUS_DO_AUTHORED)) {
        if (o == CLARUS_DO_AUTHORED && rule->sound)
            clarus_datac_error(dc, f, 0, "a file of kind '%s' may not have origin 'authored' here: the kind "
                            "defines sound, and numbers that define sound must be measured or read back "
                            "outside a fixture pack", kind);
        else
            clarus_datac_error(dc, f, 0, "a file of kind '%s' may not have origin '%s'", kind, origin);
    }
    src_copy = clarus_datac_strdup(dc, source);
    semi = strchr(src_copy, ';');
    if (semi != NULL)
        *semi++ = '\0';
    seg0 = trim(src_copy);

    switch (o) {
    case CLARUS_DO_LITERATURE:
        if (!starts(seg0, "cite ") || seg0[5] == '\0')
            clarus_datac_error(dc, f, source_line, "a literature source is 'cite <key> ...', the key "
                            "registered under notices/cite/");
        else
            dc_cite_check(dc, f, source_line, seg0 + 5, strcspn(seg0 + 5, " "), kind);
        break;
    case CLARUS_DO_SPEC:
        if (!lab_source(seg0))
            clarus_datac_error(dc, f, source_line, "a spec source is 'spec NN <section>' or 'readme <tool> "
                            "<section>'");
        break;
    case CLARUS_DO_AUTHORED:
        if (strcmp(seg0, "cite") == 0 || starts(seg0, "cite ")) {
            if (seg0[4] == '\0' || seg0[5] == '\0')
                clarus_datac_error(dc, f, source_line, "a citation begins with the key of its source "
                                "(letters, digits, . _ -): 'cite <key> ...'");
            else
                dc_cite_check(dc, f, source_line, seg0 + 5, strcspn(seg0 + 5, " "), kind);
        }
        break;
    case CLARUS_DO_OPEN_DATA:
        check_dataset(dc, f, source_line, seg0, "an open-data source");
        break;
    case CLARUS_DO_MEASURED:
        if (ncorpus == 0)
            clarus_datac_error(dc, f, 0, "a measured file needs a '#: corpus' line: what was measured");
        break;
    case CLARUS_DO_READBACK:
        if (size > READBACK_MAX)
            clarus_datac_error(dc, f, 0, "a readback file of %zu bytes: these kinds hold a row a sound, a "
                            "preset or a category, never more than %d bytes", size, READBACK_MAX);
        break;
    default:
        break;
    }
    while (semi != NULL) {
        char *next_semi = strchr(semi, ';');

        if (next_semi != NULL)
            *next_semi++ = '\0';
        check_secondary_source(dc, f, source_line, semi, kind);
        semi = next_semi;
    }
    if (o != CLARUS_DO_MEASURED) {
        for (int k = 0; k < nnote; k++)
            scan_note_datasets(dc, f, notes[k].line, notes[k].text);
    }
    if (noutput > 0 && strcmp(kind, "model") != 0 && strcmp(kind, "voice") != 0)
        clarus_datac_error(dc, f, 0, "'#: output' lines belong to a model; this file is of kind '%s'", kind);
    /* A hand-written file of pronunciations says by which committed rule its entries were taken
       from its source, so that it can be made again and compared. */
    if ((strcmp(kind, "dict") == 0 || strcmp(kind, "lexicon") == 0) && !f->test_only &&
        (o == CLARUS_DO_AUTHORED || o == CLARUS_DO_LITERATURE) && (rule_line == NULL || *rule_line == '\0'))
        clarus_datac_error(dc, f, 0, "a hand-written file of kind '%s' needs a '#: rule' line: the committed "
                        "rule by which its entries were taken from its source", kind);

    f->lang = lang;
    f->origin = o;
    f->source = source;
    if (dc->nerror == errors)
        f->kind = kind;
    return i;
}

clarus_datac_file *dc_read_file(clarus_datac *dc, const char *path)
{
    size_t size = 0, hlen = 0;
    uint8_t *raw = dc_slurp(path, &size);
    clarus_datac_file *f;
    clarus_datac_line *line;
    const char *slash;
    char *text, *header;
    int n = 0, used;

    if (raw == NULL) {
        clarus_datac_error(dc, NULL, 0, "%s: cannot be read", path);
        return NULL;
    }
    f = clarus_datac_alloc(dc, sizeof *f);
    f->path = clarus_datac_strdup(dc, path);
    slash = strrchr(f->path, '/');
    f->base = slash != NULL ? slash + 1 : f->path;
    f->lang = "-";
    f->source = "";
    f->header = "";
    dc_sha256(raw, size, f->sha256);
    if (memchr(raw, 0, size) != NULL) {
        clarus_datac_error(dc, f, 0, "holds a zero byte: a data file is text");
        free(raw);
        return f;
    }
    text = clarus_datac_alloc(dc, size + 1);
    memcpy(text, raw, size);
    free(raw);

    /* The header as it stands, for the manifest: the "#:" lines the file begins with. */
    while (hlen < size && text[hlen] == '#' && hlen + 1 < size && text[hlen + 1] == ':') {
        const char *nl = memchr(text + hlen, '\n', size - hlen);

        hlen = nl != NULL ? (size_t)(nl - text) + 1 : size;
    }
    header = clarus_datac_alloc(dc, hlen + 2);
    memcpy(header, text, hlen);
    if (hlen > 0 && header[hlen - 1] != '\n')
        header[hlen] = '\n';
    f->header = header;

    for (size_t i = 0; i < size; i++)
        if (text[i] == '\n')
            n++;
    if (size > 0 && text[size - 1] != '\n')
        n++;
    line = clarus_datac_alloc(dc, (size_t)(n + 1) * sizeof *line);
    n = 0;
    for (char *p = text, *end = text + size; p < end; n++) {
        char *nl = memchr(p, '\n', (size_t)(end - p));
        size_t len = nl != NULL ? (size_t)(nl - p) : (size_t)(end - p);

        if (len > 0 && p[len - 1] == '\r')
            len--;
        p[len] = '\0';
        line[n].text = p;
        line[n].len = len;
        line[n].no = n + 1;
        p = nl != NULL ? nl + 1 : end;
    }
    used = parse_header(dc, f, line, n, size);
    f->line = line + used;
    f->nline = n - used;
    return f;
}
