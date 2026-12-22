/*
 * tools/datac/dc_dump.c -- reading a pack back: `clarus-datac --dump PACK [--as KIND[:NAME]]`.
 *
 * Without --as it lists the pack: its directory, the state of every model against the feature
 * lists in force (the engine's own, or those of --schema), and the manifest. With --as it hands
 * the pack to the back end of that kind, which prints what the pack holds of it in the syntax
 * of the kind's source file as far as that can be done; the tests compile a file, read it back
 * so and compare (tests/vectors/pack). docs/FORMATS.md.
 */
#include <stdlib.h>
#include <string.h>

#include "datac_int.h"
#include "pack/clm_int.h"
#include "pack/rule_vm.h"

int dc_pack_load(const char *path, clarus_pack *p, uint8_t **mem)
{
    size_t size = 0;
    uint8_t *raw = dc_slurp(path, &size);       /* from the allocator: aligned for anything */
    int rc;

    *mem = NULL;
    if (raw == NULL) {
        fprintf(stderr, "clarus-datac: %s: cannot be read\n", path);
        return -1;
    }
    rc = clarus_pack_open(p, raw, size);
    if (rc != CLARUS_E_OK) {
        fprintf(stderr, "clarus-datac: %s: not a pack (%s)\n", path, clarus_err_name(rc));
        free(raw);
        return -1;
    }
    rc = clarus_pack_verify(p);
    if (rc != CLARUS_E_OK) {
        fprintf(stderr, "clarus-datac: %s: a damaged pack: its content hash or its padding is wrong (%s)\n",
                path, clarus_err_name(rc));
        free(raw);
        return -1;
    }
    *mem = raw;
    return 0;
}

/* --check evaluates the supplied rules. A missing file can leave an
   original tree in the installed model without failing that comparison.
   Count the origin of the answers separately from their representation.
   Earlier fused rules ran binary trees. Format 5 uses ordered rows. */
int dc_audit_rules(const char *path)
{
    clarus_pack p;
    uint8_t *mem;
    unsigned rules = 0, trees = 0, fixtures = 0, fused = 0, ordered = 0;
    if (dc_pack_load(path, &p, &mem) != 0)
        return -1;
    for (uint32_t i = 0; i < p.nsection; i++) {
        const clarus_pk_dirent *d = clarus_pack_at(&p, i);
        if (strncmp(d->name, "model/", 6))
            continue;
        clarus_clm e;
        if (clarus_clm_open(&e, clarus_pack_data(&p, d), d->size, NULL, NULL) != CLARUS_E_OK ||
            e.bound != d->schema) {
            fprintf(stderr, "%s: invalid model %s\n", path, d->name);
            free(mem);
            return -1;
        }
        const clm_hdr *h = (const clm_hdr *)(const void *)e.blob;
        const clm_out *out = (const clm_out *)(const void *)(e.blob + h->tab[CLM_T_OUT].off);
        unsigned maps = 0, tests = 0, bytes = 0, biggest = 0;
        int largest = -1;
        for (int j = 0; j < clarus_clm_outputs(&e); j++) {
            unsigned type = out[j].type;
            bool tree = type == CLM_O_TREE_INT || type == CLM_O_TREE_REC;
            if (clm_rows(type) && out[j].source == CLM_SOURCE_EXPECTED) {
                fprintf(stderr, "%s: %s/%s uses test answers\n", path, d->name, clarus_clm_output_name(&e, j));
                fixtures++;
            } else if (clm_rows(type) || (tree && clm_has_ranks(h->format) && out[j].source == CLM_SOURCE_FUSED)) {
                unsigned length = out[j].b;
                if (clm_rows(type)) {
                    int next = j + 1;
                    while (next < clarus_clm_outputs(&e) && !clm_rows(out[next].type))
                        next++;
                    length = (next < clarus_clm_outputs(&e) ? out[next].a : h->tab[CLM_T_NODE].n) - out[j].a;
                }
                maps++;
                tests += out[j].c - 1;
                bytes += length;
                if (length > biggest) {
                    largest = j;
                    biggest = length;
                }
            } else if (tree) {
                fprintf(stderr, "%s: %s/%s still uses a tree\n", path, d->name, clarus_clm_output_name(&e, j));
                trees++;
            } else if (type != CLM_O_TABLE && type != CLM_O_FORM) {
                rules++;
            }
        }
        if (maps) {
            bool rows = h->format == CLARUS_CLM_FORMAT_ROWS;
            printf("%s: %s has %u fused outputs, %u %s, %u instruction bytes"
                   " (largest %s, %u bytes)\n", path, d->name, maps, tests, rows ? "row guards" : "binary tests",
                   bytes, clarus_clm_output_name(&e, largest), biggest);
            if (rows)
                ordered += maps;
            else
                fused += maps;
        }
    }
    free(mem);
    if (fused)
        printf("%s: %u fused rule maps using branch bytecode\n", path, fused);
    if (ordered)
        printf("%s: %u fused rule maps using ordered rows\n", path, ordered);
    rules += fused + ordered;
    printf("%s: %u rule output%s, %u reference tree output%s\n", path, rules, rules == 1 ? "" : "s",
           trees, trees == 1 ? "" : "s");
    if (fixtures)
        printf("%s: %u outputs using test answers\n", path, fixtures);
    if (!rules && !trees && !fixtures)
        fprintf(stderr, "%s: no model rule outputs to audit\n", path);
    return rules && !trees && !fixtures ? 0 : -1;
}

/* The source manifests differ. Compare every byte of the verified
   programs, including the diagnostic indices and self-check vectors. */
int dc_compare_rules(const clarus_datac *dc, const char *path)
{
    static const char *const names[] = {
        CLARUS_SEG_PROGRAM, "model/timing", "model/pitch", "model/targets", "model/voice"
    };
    clarus_pack p;
    uint8_t *mem;
    unsigned matched = 0;
    if (dc_pack_load(path, &p, &mem) != 0)
        return -1;
    for (size_t i = 0; i < CLARUS_COUNT(names); i++) {
        const dc_section *checked = dc_section_find(dc, names[i]);
        if (!checked)
            continue;
        const clarus_pk_dirent *actual = clarus_pack_find(&p, names[i]);
        if (!actual || actual->size != checked->size || actual->count != checked->count ||
            actual->schema != checked->schema ||
            memcmp(clarus_pack_data(&p, actual), checked->bytes, checked->size)) {
            fprintf(stderr, "%s: %s differs from the verified program\n", path, names[i]);
            free(mem);
            return -1;
        }
        matched++;
    }
    free(mem);
    if (!matched) {
        fprintf(stderr, "%s: no verified program sections to compare\n", path);
        return -1;
    }
    printf("%s: %u verified program section%s identical\n", dc->tag, matched, matched == 1 ? "" : "s");
    return 0;
}

int dc_dump(clarus_datac *dc, const char *path, const char *as)
{
    clarus_pack p;
    uint8_t *mem;
    const clarus_pk_dirent *man;
    int bad = 0;

    if (dc_pack_load(path, &p, &mem) != 0)
        return -1;
    if (as != NULL) {
        char *kind = clarus_datac_strdup(dc, as);
        char *arg = strchr(kind, ':');
        const clarus_datac_kind *k;

        if (arg != NULL)
            *arg++ = '\0';
        k = dc_kind_find(kind);
        if (k == NULL || k->dump == NULL) {
            fprintf(stderr, "clarus-datac: no back end of this build lists kind '%s'\n", kind);
            free(mem);
            return -1;
        }
        k->dump(&p, arg);
        free(mem);
        return 0;
    }

    printf("pack: %zu bytes, format %u, %u section%s\n", p.size, (unsigned)CLARUS_PACK_FORMAT,
           (unsigned)p.nsection, p.nsection == 1 ? "" : "s");
    for (uint32_t i = 0; i < p.nsection; i++) {
        const clarus_pk_dirent *d = clarus_pack_at(&p, i);

        printf("section %-23s offset %u size %u count %u schema 0x%08X\n", d->name, (unsigned)d->offset,
               (unsigned)d->size, (unsigned)d->count, (unsigned)d->schema);
        if (strncmp(d->name, "model/", 6) == 0) {
            clarus_clm e;
            uint32_t total = 0;
            int rc = clarus_clm_open(&e, clarus_pack_data(&p, d), d->size, NULL, NULL);
            int wrong;

            if (rc != CLARUS_E_OK) {
                printf("  model: malformed (%s)\n", clarus_err_name(rc));
                bad = 1;
                continue;
            }
            if (e.bound != d->schema) {
                printf("  model: its feature hash 0x%08X is not the directory's\n", (unsigned)e.bound);
                bad = 1;
            }
            wrong = clarus_clm_selfcheck(&e, &total);
            printf("  model: %d output%s, %u of %u checks hold\n", clarus_clm_outputs(&e),
                   clarus_clm_outputs(&e) == 1 ? "" : "s", (unsigned)(total - (uint32_t)(wrong > 0 ? wrong : 0)),
                   (unsigned)total);
            if (wrong != 0)
                bad = 1;
            /* Does it bind to the lists in force? Say which feature does not. */
            if (clarus_clm_open(&e, clarus_pack_data(&p, d), d->size, clarus_datac_schema, dc) == CLARUS_E_OK) {
                printf("  model: binds to %s\n", dc->schema_file ? "the feature lists given" : "the engine's feature lists");
            } else {
                clarus_clm_feat u, have;
                int set, pos;

                clarus_clm_open(&e, clarus_pack_data(&p, d), d->size, NULL, NULL);
                for (int k = 0; clarus_clm_uses(&e, k, &set, &pos, &u); k++) {
                    const char *sn = clarus_featset_name(set);

                    if (!clarus_datac_schema(dc, set, pos, &have))
                        printf("  model: reads feature '%s' at position %d of set '%s', and the lists end before it\n",
                               u.name, pos, sn != NULL ? sn : "?");
                    else if (strcmp(have.name, u.name) != 0)
                        printf("  model: reads feature '%s' at position %d of set '%s', where the lists have '%s'\n",
                               u.name, pos, sn != NULL ? sn : "?", have.name);
                    else if (have.kind != u.kind || have.domain != u.domain)
                        printf("  model: feature '%s' of set '%s' has changed its kind or its vocabulary\n",
                               u.name, sn != NULL ? sn : "?");
                }
                printf("  model: does not bind to %s\n", dc->schema_file ? "the feature lists given" : "the engine's feature lists");
                bad = 1;
            }
        }
    }
    man = clarus_pack_find(&p, "manifest");
    if (man != NULL) {
        printf("manifest:\n");
        fwrite(clarus_pack_data(&p, man), 1, man->size, stdout);
    }
    free(mem);
    return bad ? -1 : 0;
}
