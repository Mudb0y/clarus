/*
 * clarus-datac -- the data compiler.
 *
 * A host program (built for the build machine by build.zig, C library only). It checks every
 * data file of a language and compiles them into one pack (src/pack/pack.h), validating each
 * file's provenance header.
 *
 *   clarus-datac [options] -o OUT FILE...                  compile; write the pack as a file
 *   clarus-datac [options] --embed SYMBOL -o OUT.c FILE... compile; write the pack as a C array
 *   clarus-datac --bundle [--procedural] [--rules] -o OUT.c [TAG=PACK...]  embed packs, optionally listing rules
 *   clarus-datac [options] --check FILE...                 compile and write nothing
 *   clarus-datac [options] --coverage TRACK/FEATURE FILE... print line, entry and inclusive bounds
 *   clarus-datac --list-groups FILE...                   show the sounds in each shared group
 *   clarus-datac --audit-rules PACK                        find reference trees and measure fused rules
 *   clarus-datac [options] --dump PACK [--as KIND[:NAME]]  list a pack, or what it holds of a kind
 *   clarus-datac [options] --explain MODEL/OUTPUT (--pack PACK [--symbols] | FILE...) NAME=VALUE...
 *                                                       which model entry answers, and why
 *   clarus-datac [options] --eval MODEL (--pack PACK [--symbols] | [--preview] FILE...)
 *                                                       answer the queries on standard input
 *   clarus-datac --kinds                                   the back ends this compiler was built with
 * options:
 *   --schema FILE   feature lists to bind models to, in place of the engine's own
 *   --root DIR      where notices/ is looked for (default: the directory the
 *                   compiler is run in, which is the top of a checkout)
 *
 * It exits 0 when all is well, 1 when a data file or a pack was refused (every reason on
 * standard error, as "clarus-datac: PATH:LINE: message"), 2 when it was called wrongly, 3 when
 * memory ran out.
 *
 * One back end per kind of data file ("#: kind" in its header), each in a file of its own,
 * tools/datac/kind_<name>.c, which defines `const clarus_datac_kind clarus_datac_kind_<name>`
 * (tools/datac/datac.h). The build lists the back ends it finds in the generated file
 * datac_kinds.inc, one line CLARUS_DATAC_KIND(<name>) each, and this file includes that list to
 * declare them and to build its dispatch table. A new data kind back end can be added without
 * editing this file; a data file whose kind has no back end is a build failure naming the kind.
 *
 * Contract: docs/DESIGN.md and docs/FORMATS.md.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#  include <fcntl.h>
#  include <io.h>
#endif

#include "datac_int.h"

/* ---- the back ends --------------------------------------------------------------------------- */

#define CLARUS_DATAC_KIND(name) extern const clarus_datac_kind clarus_datac_kind_##name;
#include "datac_kinds.inc"
#undef CLARUS_DATAC_KIND

static const clarus_datac_kind *const kind_table[] = {
#define CLARUS_DATAC_KIND(name) &clarus_datac_kind_##name,
#include "datac_kinds.inc"
#undef CLARUS_DATAC_KIND
    NULL
};

int dc_kind_count(void)
{
    return (int)CLARUS_COUNT(kind_table) - 1;
}

const clarus_datac_kind *dc_kind_at(int i)
{
    return i >= 0 && i < dc_kind_count() ? kind_table[i] : NULL;
}

const clarus_datac_kind *dc_kind_find(const char *name)
{
    for (int i = 0; i < dc_kind_count(); i++)
        if (strcmp(kind_table[i]->name, name) == 0)
            return kind_table[i];
    return NULL;
}

/* ---- sections -------------------------------------------------------------------------------- */

const dc_section *dc_section_find(const clarus_datac *dc, const char *name)
{
    for (int i = 0; i < dc->nsection; i++)
        if (strcmp(dc->section[i].name, name) == 0)
            return &dc->section[i];
    return NULL;
}

int clarus_datac_emit(clarus_datac *dc, const char *name, const void *bytes, size_t size,
                   uint32_t count, uint32_t schema)
{
    dc_section *s;
    size_t n = strlen(name);

    if (n == 0 || n >= CLARUS_PACK_NAME_N) {
        clarus_datac_error(dc, NULL, 0, "section name '%s' is not 1 to %d characters", name, CLARUS_PACK_NAME_N - 1);
        return -1;
    }
    if (dc_section_find(dc, name) != NULL) {
        clarus_datac_error(dc, NULL, 0, "section '%s' is written twice", name);
        return -1;
    }
    if (size > 0x7FFFFFFFu) {
        clarus_datac_error(dc, NULL, 0, "section '%s' is too large for a pack", name);
        return -1;
    }
    if (dc->nsection == dc->capsection) {
        dc->capsection = dc->capsection * 2 + 16;
        dc->section = dc_grow(dc->section, (size_t)dc->capsection * sizeof *dc->section);
    }
    s = &dc->section[dc->nsection++];
    memset(s, 0, sizeof *s);
    memcpy(s->name, name, n);
    s->bytes = dc_grow(NULL, size);
    if (size > 0)
        memcpy(s->bytes, bytes, size);
    s->size = size;
    s->count = count;
    s->schema = schema;
    return 0;
}

static int by_section_name(const void *a, const void *b)
{
    return strcmp(((const dc_section *)a)->name, ((const dc_section *)b)->name);
}

static size_t align8(size_t n)
{
    return (n + 7u) & ~(size_t)7u;
}

uint8_t *dc_pack_build(clarus_datac *dc, size_t *size)
{
    clarus_pk_header h;
    size_t at, total;
    uint8_t *out;

    if (dc->nsection > 1)
        qsort(dc->section, (size_t)dc->nsection, sizeof *dc->section, by_section_name);
    at = sizeof h + (size_t)dc->nsection * sizeof(clarus_pk_dirent);
    for (int i = 0; i < dc->nsection; i++)
        at = align8(at + dc->section[i].size);
    total = at;
    if (total > 0x7FFFFFFFu) {
        clarus_datac_error(dc, NULL, 0, "the pack would be %zu bytes: too large", total);
        return NULL;
    }
    out = dc_grow(NULL, total);         /* from the allocator: aligned for anything */
    memset(out, 0, total);
    at = sizeof h + (size_t)dc->nsection * sizeof(clarus_pk_dirent);
    for (int i = 0; i < dc->nsection; i++) {
        const dc_section *s = &dc->section[i];
        clarus_pk_dirent d;

        memset(&d, 0, sizeof d);
        memcpy(d.name, s->name, sizeof d.name);
        d.offset = (uint32_t)at;
        d.size = (uint32_t)s->size;
        d.count = s->count;
        d.schema = s->schema;
        memcpy(out + sizeof h + (size_t)i * sizeof d, &d, sizeof d);
        if (s->size > 0)
            memcpy(out + at, s->bytes, s->size);
        at = align8(at + s->size);
    }
    memset(&h, 0, sizeof h);
    memcpy(h.magic, CLARUS_PACK_MAGIC, 4);
    h.format = CLARUS_PACK_FORMAT;
    h.total_size = (uint32_t)total;
    h.nsection = (uint32_t)dc->nsection;
    h.content_hash = clarus_pack_hash(out + sizeof h, total - sizeof h, CLARUS_FNV_SEED);
    memcpy(out, &h, sizeof h);
    *size = total;
    return out;
}

/* ---- compiling ------------------------------------------------------------------------------- */

static int by_name(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

/* The manifest: the provenance header of every source file with the file's hash, and the notices
   the data depends on (docs/FORMATS.md section 3.4). Text, so that a binary can be asked. */
static void emit_manifest(clarus_datac *dc)
{
    size_t cap = 256, n = 0;
    char *text;

    for (int i = 0; i < dc->nfile; i++)
        cap += strlen(dc->file[i]->base) + strlen(dc->file[i]->header) + 128;
    for (int i = 0; i < dc->nnotice; i++)
        cap += strlen(dc->notice[i]) + 16;
    text = dc_grow(NULL, cap);
    n += (size_t)snprintf(text + n, cap - n, "clarus-manifest 1\nlang %s\n", dc->tag);
    for (int i = 0; i < dc->nfile; i++) {
        const clarus_datac_file *f = dc->file[i];
        int lines = 0;

        for (const char *c = f->header; *c != '\0'; c++)
            lines += *c == '\n';
        n += (size_t)snprintf(text + n, cap - n, "file %s sha256:%s %d\n%s", f->base, f->sha256, lines, f->header);
    }
    if (dc->nnotice > 1)
        qsort(dc->notice, (size_t)dc->nnotice, sizeof *dc->notice, by_name);
    for (int i = 0; i < dc->nnotice; i++)
        n += (size_t)snprintf(text + n, cap - n, "notice %s\n", dc->notice[i]);
    clarus_datac_emit(dc, "manifest", text, n, 0, CLARUS_PK_LAYOUT);
    free(text);
}

int dc_compile(clarus_datac *dc, char *const *path, int npath)
{
    static const int phase[] = {
        CLARUS_DP_FACTS, CLARUS_DP_ALPHABET, CLARUS_DP_INVENTORY, CLARUS_DP_ATTRIBUTES, CLARUS_DP_TABLES,
        CLARUS_DP_SETUP, CLARUS_DP_WORDS, CLARUS_DP_MODELS
    };
    clarus_datac_file **group = clarus_datac_alloc(dc, (size_t)(npath + 1) * sizeof *group);

    dc->file = dc_grow(dc->file, (size_t)(npath + 1) * sizeof *dc->file);
    dc->nfile = 0;
    for (int i = 0; i < npath; i++) {
        clarus_datac_file *f;

        for (int k = 0; k < i; k++)
            if (strcmp(path[k], path[i]) == 0) {
                clarus_datac_error(dc, NULL, 0, "%s is named twice", path[i]);
                break;
            }
        f = dc_read_file(dc, path[i]);
        if (f == NULL)
            continue;
        dc->file[dc->nfile++] = f;
        if (f->kind == NULL)
            continue;               /* its header was refused */
        /* One run compiles one language. A file of no language ("-") goes with any. */
        if (strcmp(f->lang, "-") != 0) {
            if (strcmp(dc->tag, "-") == 0)
                dc->tag = f->lang;
            else if (strcmp(dc->tag, f->lang) != 0)
                clarus_datac_error(dc, f, 0, "the file is of language '%s' and the files before it of '%s': "
                                "a pack is one language's", f->lang, dc->tag);
        }
        if (dc_kind_find(f->kind) == NULL)
            clarus_datac_error(dc, f, 0, "kind '%s' has no back end in this build of clarus-datac: "
                            "tools/datac/kind_%s.c is not written yet", f->kind, f->kind);
    }
    /* Nothing is compiled from a set of files one of which was refused. */
    if (dc->nerror != 0)
        return -1;

    for (size_t p = 0; p < CLARUS_COUNT(phase); p++)
        for (int k = 0; k < dc_kind_count(); k++) {
            const clarus_datac_kind *kind = dc_kind_at(k);
            int n = 0;

            if (kind->phase != phase[p])
                continue;
            for (int i = 0; i < dc->nfile; i++)
                if (strcmp(dc->file[i]->kind, kind->name) == 0)
                    group[n++] = dc->file[i];
            if (n > 0)
                kind->compile(dc, group, n);
        }
    for (int k = 0; k < dc_kind_count(); k++) {
        bool known = false;

        for (size_t p = 0; p < CLARUS_COUNT(phase); p++)
            known = known || dc_kind_at(k)->phase == phase[p];
        if (!known)
            clarus_datac_error(dc, NULL, 0, "back end '%s' names a phase the compiler does not have",
                            dc_kind_at(k)->name);
    }
    if (dc->nerror != 0)
        return -1;

    if ((dc->duration.count || dc->timing_programs) && !dc_section_find(dc, "model/timing")) {
        clarus_datac_error(dc, NULL, 0, "duration settings need a timing model");
        return -1;
    }
    if (dc->adjustments && !dc_section_find(dc, "model/targets")) {
        clarus_datac_error(dc, NULL, 0, "voice adjustments need a targets model");
        return -1;
    }
    if ((dc->pitch.count || dc->pitch_programs || dc->accents) && !dc_section_find(dc, "model/pitch")) {
        clarus_datac_error(dc, NULL, 0, "pitch settings need a pitch model");
        return -1;
    }
    /* The inventory is written once everything said of its sounds has been heard. */
    if (dc->has_inventory) {
        clarus_datac_emit(dc, "phonemes", dc->phoneme, (size_t)dc->nphoneme * sizeof *dc->phoneme,
                       (uint32_t)dc->nphoneme, CLARUS_PK_LAYOUT);
        clarus_datac_emit(dc, "sounds", dc->sound, (size_t)dc->nsound * sizeof *dc->sound,
                       (uint32_t)dc->nsound, CLARUS_PK_LAYOUT);
    }
    if (dc->nfile > 0)
        emit_manifest(dc);
    return dc->nerror != 0 ? -1 : 0;
}

/* ---- writing --------------------------------------------------------------------------------- */

static int write_file(const char *path, const uint8_t *pack, size_t size)
{
    FILE *fp = fopen(path, "wb");

    if (fp == NULL || fwrite(pack, 1, size, fp) != size || fclose(fp) != 0) {
        fprintf(stderr, "clarus-datac: %s: cannot be written\n", path);
        if (fp != NULL)
            remove(path);
        return -1;
    }
    return 0;
}

static bool symbol_ok(const char *s)
{
    if (!clarus_is_alpha((unsigned char)s[0]) && s[0] != '_')
        return false;
    for (const char *c = s; *c != '\0'; c++)
        if (!clarus_is_alpha((unsigned char)*c) && !clarus_is_digit((unsigned char)*c) && *c != '_')
            return false;
    return true;
}

/* The pack as a C array, in the form of build.zig's empty pack: SYMBOL[] and SYMBOL_size,
   the array aligned to eight bytes as clarus_pack_open requires. */
static int write_embed(const char *path, const char *symbol, const uint8_t *pack, size_t size, int nfile)
{
    FILE *fp = fopen(path, "wb");

    if (fp == NULL) {
        fprintf(stderr, "clarus-datac: %s: cannot be written\n", path);
        return -1;
    }
    fprintf(fp, "/* generated by clarus-datac from %d data file%s; do not edit */\n", nfile, nfile == 1 ? "" : "s");
    fprintf(fp, "#include <stddef.h>\n\n");
    fprintf(fp, "extern const unsigned char %s[];\nextern const size_t %s_size;\n\n", symbol, symbol);
    fprintf(fp, "_Alignas(8) const unsigned char %s[%zu] = {", symbol, size);
    for (size_t i = 0; i < size; i++)
        fprintf(fp, "%s%u,", i % 20 == 0 ? "\n    " : " ", (unsigned)pack[i]);
    fprintf(fp, "\n};\nconst size_t %s_size = %zu;\n", symbol, size);
    if (ferror(fp) || fclose(fp) != 0) {
        fprintf(stderr, "clarus-datac: %s: cannot be written\n", path);
        remove(path);
        return -1;
    }
    return 0;
}

/* ---- the command line ------------------------------------------------------------------------ */

static void usage(FILE *out)
{
    fputs("usage: clarus-datac [--procedural | --schema FILE] [--root DIR] [--fuse-rules] -o OUT [--embed SYMBOL] FILE...\n"
          "       clarus-datac --bundle [--procedural] [--rules] -o OUT.c [TAG=PACK...]\n"
          "       clarus-datac [--schema FILE] [--root DIR] [--fuse-rules] --check [--against PACK] FILE...\n"
          "       clarus-datac --audit-rules PACK\n"
          "       clarus-datac --list-groups FILE...\n"
          "       clarus-datac [--schema FILE] --coverage TRACK/FEATURE FILE...\n"
          "       clarus-datac [--schema FILE] --dump PACK [--as KIND[:NAME]]\n"
          "       clarus-datac [--schema FILE] --explain MODEL/OUTPUT (--pack PACK [--symbols] | FILE...) NAME=VALUE...\n"
          "       clarus-datac [--schema FILE] --eval MODEL (--pack PACK [--symbols] | [--preview] FILE...)   < queries\n"
          "       clarus-datac --kinds\n"
          "docs/FORMATS.md describes every kind of data file, the pack and these commands.\n", out);
}

int main(int argc, char **argv)
{
    clarus_datac dc;
    const char *out = NULL, *embed = NULL, *dump = NULL, *as = NULL, *explain = NULL, *eval = NULL;
    const char *pack_path = NULL, *schema = NULL, *audit = NULL, *against = NULL;
    bool check = false, kinds = false, bundle = false, rules = false, groups = false;
    char **file, **assign;
    int nfile = 0, nassign = 0, status = 0;
    uint8_t *pack = NULL, *loaded = NULL;
    size_t size = 0;
    clarus_pack p;

    dc_init(&dc);
#ifdef _WIN32
    /* Byte for byte, as on every other system: the queries of --eval come on standard input, and
       what --dump, --eval and --explain print is compared with files. */
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    file = dc_grow(NULL, (size_t)(argc + 1) * sizeof *file);
    assign = dc_grow(NULL, (size_t)(argc + 1) * sizeof *assign);
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char **value = NULL;

        if (strcmp(a, "-o") == 0)                value = &out;
        else if (strcmp(a, "--embed") == 0)      value = &embed;
        else if (strcmp(a, "--dump") == 0)       value = &dump;
        else if (strcmp(a, "--audit-rules") == 0) value = &audit;
        else if (strcmp(a, "--against") == 0)    value = &against;
        else if (strcmp(a, "--as") == 0)         value = &as;
        else if (strcmp(a, "--explain") == 0)    value = &explain;
        else if (strcmp(a, "--eval") == 0)       value = &eval;
        else if (strcmp(a, "--coverage") == 0)   value = &dc.coverage;
        else if (strcmp(a, "--pack") == 0)       value = &pack_path;
        else if (strcmp(a, "--schema") == 0)     value = &schema;
        else if (strcmp(a, "--root") == 0)       value = &dc.root;
        else if (strcmp(a, "--symbols") == 0)    dc.symbols = true;
        else if (strcmp(a, "--preview") == 0)    dc.preview = true;
        else if (strcmp(a, "--check") == 0)      check = true;
        else if (strcmp(a, "--list-groups") == 0) groups = true;
        else if (strcmp(a, "--kinds") == 0)      kinds = true;
        else if (strcmp(a, "--procedural") == 0) dc.procedural = true;
        else if (strcmp(a, "--fuse-rules") == 0) dc.fuse_rules = true;
        else if (strcmp(a, "--rules") == 0)      rules = true;
        else if (strcmp(a, "--bundle") == 0)     bundle = true;
        else if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0) {
            usage(stdout);
            goto done;
        } else if (a[0] == '-' && a[1] != '\0') {
            fprintf(stderr, "clarus-datac: unknown option %s\n", a);
            usage(stderr);
            status = 2;
            goto done;
        } else {
            file[nfile++] = argv[i];
        }
        if (value != NULL) {
            if (i + 1 >= argc) {
                fprintf(stderr, "clarus-datac: %s needs a value\n", a);
                status = 2;
                goto done;
            }
            *value = argv[++i];
        }
    }
    /* What --explain is asked about stands among the files: NAME=VALUE. */
    if (explain != NULL) {
        int keep = 0;

        for (int i = 0; i < nfile; i++) {
            if (strchr(file[i], '=') != NULL)
                assign[nassign++] = file[i];
            else
                file[keep++] = file[i];
        }
        nfile = keep;
    }

    if (audit) {
        if (argc != 3) {
            usage(stderr);
            status = 2;
        } else {
            status = dc_audit_rules(audit) == 0 ? 0 : 1;
        }
        goto done;
    }
    if ((groups && (kinds || bundle || !nfile)) ||
        (dc.coverage && (kinds || bundle || !nfile || !strchr(dc.coverage, '/'))) ||
        (dc.preview && (!eval || pack_path || kinds)) ||
        (against && (!check || kinds)) ||
        (dc.fuse_rules && (bundle || kinds || (!out && !check))) ||
        (dc.symbols && (!pack_path || (!explain && !eval) || kinds)) ||
        (rules && (!bundle || kinds)) || (dc.procedural && (!out || kinds || schema))) {
        usage(stderr);
        status = 2;
        goto done;
    }
    if (kinds) {
        for (int i = 0; i < dc_kind_count(); i++)
            printf("%s\n", dc_kind_at(i)->name);
        goto done;
    }
    if (bundle) {
        if (out == NULL || embed != NULL || dump != NULL || explain != NULL || eval != NULL ||
            check || pack_path != NULL || schema != NULL) {
            usage(stderr);
            status = 2;
            goto done;
        }
        status = dc_bundle(out, file, nfile, rules ? stdout : NULL, dc.procedural) == 0 ? 0 : 1;
        if (rules && (fflush(stdout) != 0 || ferror(stdout)))
            status = 1;
        goto done;
    }
    if (schema != NULL && dc_load_schema(&dc, schema) != 0) {
        status = 1;
        goto done;
    }
    if ((dump != NULL) + (explain != NULL) + (eval != NULL) + check + groups +
            (dc.coverage != NULL) + (out != NULL) != 1 ||
        (embed != NULL && out == NULL) || (as != NULL && dump == NULL) ||
        (pack_path != NULL && explain == NULL && eval == NULL) ||
        (pack_path != NULL && nfile > 0) || (dump != NULL && nfile > 0) ||
        (embed != NULL && !symbol_ok(embed)) ||
        (pack_path == NULL && nfile == 0 && (explain != NULL || eval != NULL))) {
        usage(stderr);
        status = 2;
        goto done;
    }
    if (dump != NULL) {
        status = dc_dump(&dc, dump, as) == 0 ? 0 : 1;
        goto done;
    }

    if (pack_path != NULL) {
        if (dc_pack_load(pack_path, &p, &loaded) != 0) {
            status = 1;
            goto done;
        }
    } else {
        /* A language with no data file has the empty pack, and that is what is written. */
        dc.check = check;
        /* Source batches need the value and diagnostic entry. Let the
           verifier combine them when possible. --explain still needs
           the original source clauses, including their line numbers. */
        if (eval != NULL)
            dc.fuse_rules = true;
        if (dc_compile(&dc, file, nfile) != 0 || dc_check_segments(&dc, check) != 0 ||
            (pack = dc_pack_build(&dc, &size)) == NULL) {
            fprintf(stderr, "clarus-datac: %d error%s; nothing written\n", dc.nerror, dc.nerror == 1 ? "" : "s");
            status = 1;
            goto done;
        }
        if (clarus_pack_open(&p, pack, size) != CLARUS_E_OK || clarus_pack_verify(&p) != CLARUS_E_OK) {
            fprintf(stderr, "clarus-datac: internal error: the pack just built is refused by its own reader\n");
            status = 3;
            goto done;
        }
    }
    if (dc.coverage) {
        if (!dc.coverage_found) {
            fprintf(stderr, "clarus-datac: unknown duration, band, timed track or feature for '%s'\n", dc.coverage);
            status = 1;
        } else if (fflush(stdout) != 0 || ferror(stdout)) {
            status = 1;
        }
    } else if (against)
        status = dc_compare_rules(&dc, against) == 0 ? 0 : 1;
    else if (groups)
        status = dc_list_groups(&dc) == 0 ? 0 : 1;
    else if (explain != NULL)
        status = dc_explain(&dc, &p, explain, assign, nassign) == 0 ? 0 : 1;
    else if (eval != NULL)
        status = dc_eval(&dc, &p, eval) == 0 ? 0 : 1;
    else if (embed != NULL)
        status = write_embed(out, embed, pack, size, nfile) == 0 ? 0 : 1;
    else if (out != NULL)
        status = write_file(out, pack, size) == 0 ? 0 : 1;
done:
    free(pack);
    free(loaded);
    free(file);
    free(assign);
    dc_free(&dc);
    return status;
}
