/*
 * tools/datac/dc_bundle.c -- bundles compiled language packs into one C source file with a
 * deduplicated shared read-only section pool (pack/pack.h, CLARUS_PACK_FORMAT_POOL).
 *
 * Each language receives its own clarus_pack_<tag>[] header + directory stub (starting with
 * "CLPK") whose directory offsets index into the shared 8-byte-aligned pool. Byte-identical
 * sections across dialect pairs (such as zhcn/zhtw or frfr/frca) are stored once.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "datac_int.h"

typedef struct pool_ent {
    uint32_t offset;
    uint32_t size;
    uint32_t hash;
    char     sha[65];
} pool_ent;

typedef struct lang_stub {
    char    *tag;
    uint8_t *bytes;
    size_t   size;
} lang_stub;

static bool tag_ok(const char *s, size_t n)
{
    if (n == 0)
        return false;
    if (!clarus_is_alpha((unsigned char)s[0]) && s[0] != '_')
        return false;
    for (size_t i = 0; i < n; i++)
        if (!clarus_is_alpha((unsigned char)s[i]) && !clarus_is_digit((unsigned char)s[i]) && s[i] != '_')
            return false;
    return true;
}

static size_t align8(size_t n)
{
    return (n + 7u) & ~(size_t)7u;
}

static uint64_t rd_le64(const uint8_t *p)
{
    uint64_t v = 0;

    for (unsigned i = 0; i < 8; i++)
        v |= (uint64_t)p[i] << (i * 8u);
    return v;
}

static int write_u64_array(FILE *fp, const char *name, const uint8_t *data, size_t size)
{
    size_t nwords = (size + 7u) / 8u;
    uint8_t tail[8];

    fprintf(fp, "static const uint64_t %s[%zu] = {\n", name, nwords);
    for (size_t i = 0; i < nwords; i++) {
        uint64_t w;

        if ((i + 1u) * 8u <= size) {
            w = rd_le64(data + i * 8u);
        } else {
            memset(tail, 0, sizeof tail);
            memcpy(tail, data + i * 8u, size - i * 8u);
            w = rd_le64(tail);
        }
        if ((i & 3u) == 0)
            fputs("    ", fp);
        fprintf(fp, "0x%016llxULL,", (unsigned long long)w);
        fputc(((i & 3u) == 3u || i + 1u == nwords) ? '\n' : ' ', fp);
    }
    fputs("};\n\n", fp);
    return ferror(fp) ? -1 : 0;
}

int dc_bundle(const char *out_path, char *const *spec, int nspec)
{
    uint8_t *pool = NULL;
    size_t pool_len = 0, pool_cap = 0;
    pool_ent *ents = NULL;
    uint32_t nent = 0, cap_ent = 0;
    uint32_t *htab = NULL;
    uint32_t hcap = 0;
    lang_stub *stubs = NULL;
    int rc = 0;
    FILE *fp = NULL;

    if (nspec > 0)
        stubs = dc_grow(NULL, (size_t)nspec * sizeof *stubs);
    if (stubs != NULL)
        memset(stubs, 0, (size_t)nspec * sizeof *stubs);

    for (int i = 0; i < nspec; i++) {
        const char *eq = strchr(spec[i], '=');
        const char *path;
        size_t tlen;
        clarus_pack p;
        uint8_t *raw = NULL;
        clarus_pk_header h;
        size_t stub_size;
        uint8_t *sb;

        if (eq == NULL || eq[1] == '\0' || !tag_ok(spec[i], (size_t)(eq - spec[i]))) {
            fprintf(stderr, "clarus-datac: --bundle expects TAG=PACK, got '%s'\n", spec[i]);
            rc = -1;
            goto done;
        }
        tlen = (size_t)(eq - spec[i]);
        path = eq + 1;
        stubs[i].tag = dc_grow(NULL, tlen + 1u);
        memcpy(stubs[i].tag, spec[i], tlen);
        stubs[i].tag[tlen] = '\0';

        if (dc_pack_load(path, &p, &raw) != 0) {
            rc = -1;
            goto done;
        }
        stub_size = sizeof(clarus_pk_header) + (size_t)p.nsection * sizeof(clarus_pk_dirent);
        sb = dc_grow(NULL, stub_size);
        memset(sb, 0, stub_size);

        for (uint32_t s = 0; s < p.nsection; s++) {
            const clarus_pk_dirent *src = clarus_pack_at(&p, s);
            const uint8_t *sdata = clarus_pack_data(&p, src);
            clarus_pk_dirent dst = *src;
            uint32_t fnv = clarus_pack_hash(sdata, src->size, CLARUS_FNV_SEED ^ src->size);
            char sha[65];
            uint32_t slot, found_off = UINT32_MAX;

            dc_sha256(sdata, src->size, sha);
            if (hcap > 0) {
                for (slot = fnv & (hcap - 1u); htab[slot] != 0; slot = (slot + 1u) & (hcap - 1u)) {
                    const pool_ent *e = &ents[htab[slot] - 1u];

                    if (e->size == src->size && e->hash == fnv && memcmp(e->sha, sha, 64) == 0 &&
                        (src->size == 0 || memcmp(pool + e->offset, sdata, src->size) == 0)) {
                        found_off = e->offset;
                        break;
                    }
                }
            }
            if (found_off == UINT32_MAX) {
                size_t padded = align8(src->size);
                uint32_t off;

                if (pool_len + padded > 0x7FFFFFFFu) {
                    fprintf(stderr, "clarus-datac: bundled pack pool exceeds 2 GiB\n");
                    free(raw);
                    free(sb);
                    rc = -1;
                    goto done;
                }
                if (pool_len + padded > pool_cap) {
                    size_t ncap = pool_cap > 0 ? pool_cap * 2u : 1048576u;

                    while (ncap < pool_len + padded)
                        ncap *= 2u;
                    pool = dc_grow(pool, ncap);
                    pool_cap = ncap;
                }
                off = (uint32_t)pool_len;
                if (src->size > 0)
                    memcpy(pool + off, sdata, src->size);
                if (padded > src->size)
                    memset(pool + off + src->size, 0, padded - src->size);
                pool_len += padded;

                if (nent == cap_ent) {
                    cap_ent = cap_ent > 0 ? cap_ent * 2u : 256u;
                    ents = dc_grow(ents, (size_t)cap_ent * sizeof *ents);
                }
                ents[nent].offset = off;
                ents[nent].size = src->size;
                ents[nent].hash = fnv;
                memcpy(ents[nent].sha, sha, sizeof sha);
                nent++;

                if ((nent + 1u) * 2u > hcap) {
                    hcap = hcap > 0 ? hcap * 2u : 512u;
                    free(htab);
                    htab = dc_grow(NULL, (size_t)hcap * sizeof *htab);
                    memset(htab, 0, (size_t)hcap * sizeof *htab);
                    for (uint32_t k = 0; k < nent; k++) {
                        uint32_t hs = ents[k].hash & (hcap - 1u);

                        while (htab[hs] != 0)
                            hs = (hs + 1u) & (hcap - 1u);
                        htab[hs] = k + 1u;
                    }
                } else {
                    uint32_t hs = fnv & (hcap - 1u);

                    while (htab[hs] != 0)
                        hs = (hs + 1u) & (hcap - 1u);
                    htab[hs] = nent;
                }
                found_off = off;
            }
            dst.offset = found_off;
            memcpy(sb + sizeof(clarus_pk_header) + (size_t)s * sizeof dst, &dst, sizeof dst);
        }

        memset(&h, 0, sizeof h);
        memcpy(h.magic, CLARUS_PACK_MAGIC, 4);
        h.format = CLARUS_PACK_FORMAT_POOL;
        h.total_size = (uint32_t)stub_size;
        h.nsection = p.nsection;
        h.content_hash = clarus_pack_hash(sb + sizeof h, stub_size - sizeof h, CLARUS_FNV_SEED);
        h.reserved[0] = 0u; /* chunk 0 */
        memcpy(sb, &h, sizeof h);

        stubs[i].bytes = sb;
        stubs[i].size = stub_size;
        free(raw);
    }

    fp = fopen(out_path, "w");
    if (fp == NULL) {
        fprintf(stderr, "clarus-datac: %s: cannot be written\n", out_path);
        rc = -1;
        goto done;
    }
    fprintf(fp, "/* generated by clarus-datac --bundle (%d pack%s, %zu unique pool bytes); do not edit */\n",
            nspec, nspec == 1 ? "" : "s", pool_len);
    fputs("#include <stddef.h>\n#include <stdint.h>\n\n#include \"pack/pack.h\"\n\n", fp);
    fputs("extern const clarus_pk_bundle clarus_pack_bundle;\n\n", fp);
    if (pool_len > 0) {
        if (write_u64_array(fp, "clarus_pack_pool_0", pool, pool_len) != 0) {
            rc = -1;
            goto done;
        }
        fprintf(fp, "static const clarus_pk_chunk clarus_pack_chunks[1] = {\n"
                    "    { (const uint8_t *)clarus_pack_pool_0, 0u, %zuu }\n"
                    "};\n"
                    "const clarus_pk_bundle clarus_pack_bundle = { 1u, clarus_pack_chunks };\n\n",
                pool_len);
    } else {
        fputs("const clarus_pk_bundle clarus_pack_bundle = { 0u, NULL };\n\n", fp);
    }

    for (int i = 0; i < nspec; i++) {
        const lang_stub *st = &stubs[i];

        fprintf(fp, "extern const unsigned char clarus_pack_%s[];\n"
                    "extern const size_t clarus_pack_%s_size;\n",
                st->tag, st->tag);
        fprintf(fp, "_Alignas(8) const unsigned char clarus_pack_%s[%zu] = {", st->tag, st->size);
        for (size_t k = 0; k < st->size; k++)
            fprintf(fp, "%s%u,", k % 20 == 0 ? "\n    " : " ", (unsigned)st->bytes[k]);
        fprintf(fp, "\n};\nconst size_t clarus_pack_%s_size = %zu;\n\n", st->tag, st->size);
    }
    if (ferror(fp) || fclose(fp) != 0) {
        fp = NULL;
        fprintf(stderr, "clarus-datac: %s: cannot be written\n", out_path);
        remove(out_path);
        rc = -1;
        goto done;
    }
    fp = NULL;

done:
    if (fp != NULL) {
        fclose(fp);
        remove(out_path);
    }
    if (stubs != NULL) {
        for (int i = 0; i < nspec; i++) {
            free(stubs[i].tag);
            free(stubs[i].bytes);
        }
        free(stubs);
    }
    free(htab);
    free(ents);
    free(pool);
    return rc;
}
