/*
 * tools/datac/dc_bundle.c -- bundles compiled language packs into one C source file with
 * per-family deduplicated, compressed section chunks (pack/pack.h, CLARUS_PACK_FORMAT_POOL).
 *
 * Languages are grouped by their 2-letter family prefix (en, zh, fr, es, ja, ...) so sibling
 * dialects share both exact-duplicate sections and the LZ dictionary window of the family, while
 * opening one language at runtime only decompresses its own family once. Every compressed chunk
 * is roundtrip-verified with the runtime decoders before emission.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "datac_int.h"
#include "model/segment_rule.h"
#include "pack/filter.h"
#include "pack/lzma.h"
#include "pack/rule_vm.h"

typedef struct loaded_pack {
    char       *tag;
    char        fam[3];
    uint32_t    fam_id;
    clarus_pack p;
    uint8_t    *raw;
    uint8_t    *stub;
    size_t      stub_size;
} loaded_pack;

typedef struct sec_ref {
    uint32_t    lang_idx;
    uint32_t    sec_idx;
    const char *name;
} sec_ref;

typedef struct fam_chunk {
    char     fam[3];
    uint8_t *raw;
    size_t   raw_size;
    size_t   filt_size; /* 0 if unfiltered */
    uint8_t *comp;
    size_t   comp_size; /* 0 if stored uncompressed */
    size_t   tree_size; /* rANS suffix, outside the LZ prefix */
    size_t   weight_size; /* part of tree_size used by spelling weights */
    uint8_t  lzma_prop; /* flags | (pb << 4) | lc */
} fam_chunk;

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

/* Sort sections within a family by section name first so sibling dialects share the same LZ history. */
static int cmp_sec_ref(const void *pa, const void *pb)
{
    const sec_ref *a = pa, *b = pb;
    int c = strcmp(a->name, b->name);

    if (c != 0)
        return c;
    return a->lang_idx < b->lang_idx ? -1 : a->lang_idx > b->lang_idx ? 1 : 0;
}

/* A VM pack records every rule source in its manifest. Keep that changing
   text after the programs so a source hash cannot disrupt their matches. */
static int cmp_program_ref(const void *pa, const void *pb)
{
    const sec_ref *a = pa, *b = pb;
    bool ma = !strcmp(a->name, "manifest"), mb = !strcmp(b->name, "manifest");
    if (ma != mb)
        return ma ? 1 : -1;
    return cmp_sec_ref(pa, pb);
}

/* An entropy-coded dictionary column can expand if it is compressed
   again. Look for long runs of nearly uniform blocks. A block of 512
   independent uniform bytes has 511 equal pairs on average. This
   estimate only selects candidates for a full compression trial. */
enum { LITERAL_BLOCK = 512, LITERAL_RUN = 32 * LITERAL_BLOCK };

static bool literal_block(const uint8_t *data)
{
    uint16_t frequency[256] = { 0 };
    unsigned pairs = 0;
    for (unsigned i = 0; i < LITERAL_BLOCK; i++)
        pairs += frequency[data[i]]++;
    return pairs <= 608;
}

static void try_literals(const uint8_t *data, size_t size, uint8_t **comp, size_t *comp_len,
                          uint8_t *properties)
{
    if (size < LITERAL_RUN || size > UINT32_MAX || *comp_len <= LITERAL_RUN || *comp_len > UINT32_MAX)
        return;

    uint8_t *trial = NULL, *plain = NULL, *packed = NULL;
    size_t start = 8, gap = 0, tail = 0;
    for (size_t pos = 0; size - pos >= LITERAL_BLOCK;) {
        size_t off = pos;
        while (size - pos >= LITERAL_BLOCK && literal_block(data + pos))
            pos += LITERAL_BLOCK;
        size_t len = pos - off;
        if (len >= LITERAL_RUN) {
            if (*comp_len - start < 8 || len >= *comp_len - start - 8)
                goto done;
            if (!trial) {
                trial = dc_grow(NULL, *comp_len);
                plain = dc_grow(NULL, size);
            }
            memcpy(plain + tail - gap, data + tail, off - tail);
            uint32_t run[2] = { (uint32_t)off, (uint32_t)len };
            memcpy(trial + start, run, sizeof run);
            memcpy(trial + start + 8, data + off, len);
            start += 8 + len;
            gap += len;
            tail = pos;
        }
        if (size - pos < LITERAL_BLOCK)
            break;
        pos += LITERAL_BLOCK;
    }
    if (!trial || gap == size)
        goto done;
    memcpy(plain + tail - gap, data + tail, size - tail);
    size_t bytes;
    uint8_t mode;
    unsigned lc = *properties & 15u, pb = (*properties >> 4) & 3u;
    if (dc_lz_pack(plain, size - gap, lc, pb, &packed, &bytes, &mode) ||
        bytes >= *comp_len - start)
        goto done;
    uint32_t header[2] = { (uint32_t)gap, (uint32_t)start };
    memcpy(trial, header, sizeof header);
    memcpy(trial + start, packed, bytes);
    mode |= CLARUS_LZ_LITERALS;
    if (clarus_lz_unpack(trial, start + bytes, plain, size, mode) ||
        memcmp(plain, data, size))
        goto done;
    free(*comp);
    *comp = trial;
    *comp_len = start + bytes;
    *properties = mode;
    trial = NULL;
done:
    free(plain);
    free(packed);
    free(trial);
}

static int build_family_chunk(fam_chunk *fc, uint32_t fam_id, loaded_pack *packs, int npacks,
                              FILE *report, bool procedural)
{
    sec_ref *refs = NULL;
    size_t nref = 0, cap_ref = 0;
    uint8_t *pool = NULL, *trees = NULL, *compact = NULL;
    uint8_t *encoded = NULL;
    size_t pool_len = 0, pool_cap = 0;
    dc_pool_ent *ents = NULL;
    uint32_t nent = 0, cap_ent = 0;
    uint32_t *htab = NULL;
    uint32_t hcap = 0;
    bool programs = false;
    int rc = 0;

    for (int i = 0; i < npacks; i++) {
        if (packs[i].fam_id != fam_id)
            continue;
        if (clarus_pack_find(&packs[i].p, CLARUS_SEG_PROGRAM))
            programs = true;
        for (uint32_t s = 0; s < packs[i].p.nsection; s++) {
            const clarus_pk_dirent *d = clarus_pack_at(&packs[i].p, s);

            if (report && strcmp(d->name, SEG_RULE_SECTION) == 0)
                fprintf(report, "%s direct sound spelling, %u phonemes, %u bytes\n",
                        packs[i].tag, (unsigned)d->count, (unsigned)d->size);
            if (nref == cap_ref) {
                cap_ref = cap_ref > 0 ? cap_ref * 2u : 64u;
                refs = dc_grow(refs, cap_ref * sizeof *refs);
            }
            refs[nref].lang_idx = (uint32_t)i;
            refs[nref].sec_idx = s;
            refs[nref].name = d->name;
            nref++;
        }
    }
    if (nref > 1)
        qsort(refs, nref, sizeof *refs, programs ? cmp_program_ref : cmp_sec_ref);

    for (size_t r = 0; r < nref; r++) {
        loaded_pack *lp = &packs[refs[r].lang_idx];
        uint32_t s = refs[r].sec_idx;
        const clarus_pk_dirent *src = clarus_pack_at(&lp->p, s);
        const uint8_t *sdata = clarus_pack_data(&lp->p, src);
        clarus_pk_dirent dst = *src;
        /* Only the runtime bundle uses typed columns. Standalone packs
           and diagnostic tools continue to see the author's text. */
        bool readings = !strcmp(fc->fam, "ja") && !strcmp(src->name, "table/dict");
        size_t encoded_size = 0;
        if (!strcmp(fc->fam, "en") && !strcmp(src->name, "lexicon"))
            compact = dc_compact_lexicon(sdata, &dst.size, &encoded, &encoded_size);
        else if (readings || (!strcmp(fc->fam, "zh") && !strcmp(src->name, "table/lex")))
            compact = dc_compact_dictionary(sdata, &dst.size, readings, &encoded, &encoded_size);
        else if (!strcmp(fc->fam, "zh") && (!strcmp(src->name, "table/hanzi") ||
                 !strcmp(src->name, "table/big5") || !strcmp(src->name, "table/gb2312")))
            compact = dc_compact_hex(sdata, &dst.size);
        else if (!strcmp(fc->fam, "ja") && !strcmp(src->name, "table/conn"))
            compact = dc_compact_table(sdata, &dst.size);
        if (compact) {
            if (report)
                fprintf(report, "%s %s decoded size %u -> %u bytes\n",
                        lp->tag, src->name, src->size, dst.size);
            sdata = compact;
        }
        uint32_t fnv = clarus_pack_hash(sdata, dst.size, CLARUS_FNV_SEED ^ dst.size);
        char sha[65];
        uint32_t slot, found_off = UINT32_MAX;

        dc_sha256(sdata, dst.size, sha);
        if (hcap > 0) {
            for (slot = fnv & (hcap - 1u); htab[slot] != 0; slot = (slot + 1u) & (hcap - 1u)) {
                const dc_pool_ent *e = &ents[htab[slot] - 1u];

                if (e->size == dst.size && e->hash == fnv && memcmp(e->sha, sha, 64) == 0 &&
                    (dst.size == 0 || memcmp(pool + e->offset, sdata, dst.size) == 0)) {
                    found_off = e->offset;
                    break;
                }
            }
        }
        if (found_off == UINT32_MAX) {
            size_t padded = align8(dst.size);
            uint32_t off;

            if (pool_len + padded > 0x7FFFFFFFu) {
                fprintf(stderr, "clarus-datac: family chunk '%s' exceeds 2 GiB\n", fc->fam);
                rc = -1;
                goto done;
            }
            if (pool_len + padded > pool_cap) {
                size_t ncap = pool_cap > 0 ? pool_cap * 2u : 262144u;

                while (ncap < pool_len + padded)
                    ncap *= 2u;
                pool = dc_grow(pool, ncap);
                pool_cap = ncap;
            }
            off = (uint32_t)pool_len;
            if (dst.size > 0)
                memcpy(pool + off, sdata, dst.size);
            if (padded > dst.size)
                memset(pool + off + dst.size, 0, padded - dst.size);
            pool_len += padded;

            if (nent == cap_ent) {
                cap_ent = cap_ent > 0 ? cap_ent * 2u : 128u;
                ents = dc_grow(ents, (size_t)cap_ent * sizeof *ents);
            }
            ents[nent].offset = off;
            ents[nent].size = dst.size;
            ents[nent].hash = fnv;
            ents[nent].tag = lp->tag;
            ents[nent].name = src->name;
            ents[nent].encoded = encoded;
            ents[nent].encoded_size = encoded_size;
            encoded = NULL;
            memcpy(ents[nent].sha, sha, sizeof sha);
            nent++;

            if ((nent + 1u) * 2u > hcap) {
                hcap = hcap > 0 ? hcap * 2u : 256u;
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
        free(encoded);
        free(compact);
        encoded = compact = NULL;
        dst.offset = found_off;
        memcpy(lp->stub + sizeof(clarus_pk_header) + (size_t)s * sizeof dst, &dst, sizeof dst);
    }

    fc->raw = pool;
    fc->raw_size = pool_len;
    pool = NULL;

    if (fc->raw_size > 0) {
        uint8_t *filt = NULL, *comp = NULL, *check = NULL;
        size_t filt_len = 0, comp_len = 0, tree_len = 0, weight_len = 0;
        const uint8_t *in_buf = fc->raw;
        size_t in_len = fc->raw_size;

        if (nent > 0) {
            int frc = dc_filter_chunk(fc->raw, fc->raw_size, ents, nent, &filt, &filt_len,
                                      &trees, &tree_len, &weight_len, report, procedural);
            if (frc < 0) {
                fprintf(stderr, "clarus-datac: pre-filter failed for family '%s'\n", fc->fam);
                rc = -1;
                goto done;
            }
            if (frc > 0) {
                in_buf = filt;
                in_len = filt_len;
            }
        }

        unsigned lc = filt != NULL ? 2u : 3u;
        unsigned pb = filt != NULL ? 0u : 2u;
        uint8_t properties;

        if (dc_lz_pack(in_buf, in_len, lc, pb, &comp, &comp_len, &properties) != 0) {
            fprintf(stderr, "clarus-datac: compression failed for family '%s'\n", fc->fam);
            free(filt);
            rc = -1;
            goto done;
        }
        if (filt != NULL) {
            filt_len = dc_try_spellings(filt, filt_len, &comp, &comp_len, &properties);
            uint8_t *dtmp = dc_grow(NULL, filt_len);

            check = dc_grow(NULL, fc->raw_size);
            int drc = clarus_lz_unpack(comp, comp_len, dtmp, filt_len, properties);
            if (drc == CLARUS_E_OK)
                try_literals(dtmp, filt_len, &comp, &comp_len, &properties);
            if (drc != CLARUS_E_OK ||
                clarus_pk_expand(dtmp, filt_len, trees, tree_len, check, fc->raw_size, NULL, NULL) != CLARUS_E_OK ||
                memcmp(check, fc->raw, fc->raw_size) != 0) {
                fprintf(stderr, "clarus-datac: internal error: filtered roundtrip mismatch for family '%s'\n", fc->fam);
                free(dtmp);
                free(check);
                free(comp);
                free(filt);
                rc = -1;
                goto done;
            }
            free(dtmp);
            free(check);
            free(filt);
        } else {
            check = dc_grow(NULL, fc->raw_size);
            if (clarus_lz_unpack(comp, comp_len, check, fc->raw_size, properties) != CLARUS_E_OK ||
                memcmp(check, fc->raw, fc->raw_size) != 0) {
                fprintf(stderr, "clarus-datac: internal error: roundtrip mismatch for family '%s'\n", fc->fam);
                free(comp);
                free(check);
                rc = -1;
                goto done;
            }
            free(check);
        }
        if (comp_len > 0 && comp_len < fc->raw_size && tree_len < fc->raw_size - comp_len) {
            /* The suffix streams already have their own entropy coding. Passing
               them through the LZ coder again costs bytes and two extra memory passes. */
            if (tree_len) {
                comp = dc_grow(comp, comp_len + tree_len);
                memcpy(comp + comp_len, trees, tree_len);
            }
            fc->comp = comp;
            fc->comp_size = comp_len + tree_len;
            fc->tree_size = tree_len;
            fc->weight_size = weight_len;
            fc->filt_size = filt_len;
            fc->lzma_prop = properties;
        } else {
            free(comp);
        }
    }

done:
    for (uint32_t i = 0; i < nent; i++)
        free(ents[i].encoded);
    free(encoded);
    free(compact);
    free(trees);
    free(refs);
    free(htab);
    free(ents);
    free(pool);
    return rc;
}

/* Directory names, counts and schemas repeat across families. Store
   the complete directory bytes in a separate chunk so that the reader
   can choose which sibling sections to defer before opening a family. */
static bool share_directories(fam_chunk *index, loaded_pack *packs, int count,
                              uint32_t id, FILE *report)
{
    size_t size = 0, at = 0;
    for (int i = 0; i < count; i++) {
        size_t bytes = packs[i].stub_size - sizeof(clarus_pk_header);
        if (bytes > UINT32_MAX - size)
            return false;
        size += bytes;
    }
    if (size <= sizeof(clarus_pk_chunk))
        return false;
    uint8_t *raw = dc_grow(NULL, size);
    for (int i = 0; i < count; i++) {
        size_t bytes = packs[i].stub_size - sizeof(clarus_pk_header);
        memcpy(raw + at, packs[i].stub + sizeof(clarus_pk_header), bytes);
        at += bytes;
    }

    uint8_t *check = dc_grow(NULL, size);
    size_t best = size - sizeof(clarus_pk_chunk);
    /* Also try the standard raw settings on the aligned directory. */
    for (unsigned lc = 0; lc <= 3; lc++) {
        uint8_t *data = NULL;
        size_t bytes = 0;
        uint8_t properties;
        unsigned pb = lc == 3 ? 2 : 0;
        if (dc_lz_pack(raw, size, lc, pb, &data, &bytes, &properties) == 0 &&
            align8(bytes) < best &&
            clarus_lz_unpack(data, bytes, check, size, properties) == CLARUS_E_OK &&
            !memcmp(check, raw, size)) {
            free(index->comp);
            index->comp = data;
            index->comp_size = bytes;
            index->lzma_prop = properties;
            best = align8(bytes);
        } else {
            free(data);
        }
    }
    free(check);
    free(raw);
    if (!index->comp)
        return false;
    index->raw_size = size;
    at = 0;
    for (int i = 0; i < count; i++) {
        clarus_pk_header h;
        memcpy(&h, packs[i].stub, sizeof h);
        h.format = CLARUS_PACK_FORMAT_DIRECTORY;
        h.reserved[1] = id;
        h.reserved[2] = (uint32_t)at;
        at += packs[i].stub_size - sizeof h;
        h.total_size = sizeof h;
        packs[i].stub_size = sizeof h;
        memcpy(packs[i].stub, &h, sizeof h);
    }
    if (report)
        fprintf(report, "%zu directory bytes in %zu bytes outside the families\n", size, index->comp_size);
    return true;
}

/* Polish voice 1 borrows US acoustic predictions for segments that
   are already realised. Give it a directory into the same family so
   it never requests the English lexicon or spelling weights. */
static bool acoustic_directory(loaded_pack *packs, int count)
{
    const loaded_pack *us = NULL;
    bool polish = false;
    const char tag[] = "enus_acoustic";
    for (int i = 0; i < count; i++) {
        if (!strcmp(packs[i].tag, "enus"))
            us = &packs[i];
        if (!strcmp(packs[i].tag, "plpl"))
            polish = true;
        if (!strcmp(packs[i].tag, tag))
            return false;
    }
    if (!us || !polish)
        return false;

    loaded_pack *view = &packs[count];
    view->tag = dc_grow(NULL, sizeof tag);
    memcpy(view->tag, tag, sizeof tag);
    view->fam_id = us->fam_id;
    view->stub = dc_grow(NULL, us->stub_size);
    view->stub_size = sizeof(clarus_pk_header);
    for (uint32_t i = 0; i < us->p.nsection; i++) {
        const char *name = us->p.dir[i].name;
        if (strcmp(name, "language") && strcmp(name, "codes") && strcmp(name, "phonemes") &&
            strcmp(name, "sounds") && strcmp(name, "presets") && strcmp(name, "setup") &&
            strncmp(name, "model/", 6))
            continue;
        size_t pos = sizeof(clarus_pk_header) + i * sizeof(clarus_pk_dirent);
        memcpy(view->stub + view->stub_size, us->stub + pos, sizeof(clarus_pk_dirent));
        view->stub_size += sizeof(clarus_pk_dirent);
        view->p.nsection++;
    }
    return true;
}

int dc_bundle(const char *out_path, char *const *spec, int nspec, FILE *report, bool procedural)
{
    loaded_pack *packs = NULL;
    fam_chunk *fams = NULL;
    uint32_t nfam = 0, chunks = 0;
    int rc = 0;
    FILE *fp = NULL;
    size_t tot_raw = 0, tot_stored = 0, tot_tree = 0, tot_weights = 0;

    if (nspec > 0) {
        /* Reserve one extra directory for the Polish acoustic view. */
        packs = dc_grow(NULL, ((size_t)nspec + 1) * sizeof *packs);
        memset(packs, 0, ((size_t)nspec + 1) * sizeof *packs);
        fams = dc_grow(NULL, ((size_t)nspec + 1) * sizeof *fams);
        memset(fams, 0, ((size_t)nspec + 1) * sizeof *fams);
    }

    for (int i = 0; i < nspec; i++) {
        const char *eq = strchr(spec[i], '=');
        const char *path;
        size_t tlen;
        uint32_t fid = UINT32_MAX;

        if (eq == NULL || eq[1] == '\0' || !tag_ok(spec[i], (size_t)(eq - spec[i]))) {
            fprintf(stderr, "clarus-datac: --bundle expects TAG=PACK, got '%s'\n", spec[i]);
            rc = -1;
            goto done;
        }
        tlen = (size_t)(eq - spec[i]);
        path = eq + 1;
        packs[i].tag = dc_grow(NULL, tlen + 1u);
        memcpy(packs[i].tag, spec[i], tlen);
        packs[i].tag[tlen] = '\0';
        packs[i].fam[0] = packs[i].tag[0];
        packs[i].fam[1] = tlen >= 2 ? packs[i].tag[1] : '\0';
        packs[i].fam[2] = '\0';

        for (uint32_t f = 0; f < nfam; f++)
            if (strcmp(fams[f].fam, packs[i].fam) == 0) {
                fid = f;
                break;
            }
        if (fid == UINT32_MAX) {
            fid = nfam++;
            memcpy(fams[fid].fam, packs[i].fam, sizeof fams[fid].fam);
        }
        packs[i].fam_id = fid;

        if (dc_pack_load(path, &packs[i].p, &packs[i].raw) != 0) {
            rc = -1;
            goto done;
        }
        packs[i].stub_size = sizeof(clarus_pk_header) + (size_t)packs[i].p.nsection * sizeof(clarus_pk_dirent);
        packs[i].stub = dc_grow(NULL, packs[i].stub_size);
        memset(packs[i].stub, 0, packs[i].stub_size);
    }

    for (uint32_t f = 0; f < nfam; f++) {
        if (build_family_chunk(&fams[f], f, packs, nspec, report, procedural) != 0) {
            rc = -1;
            goto done;
        }
        tot_raw += fams[f].raw_size;
        tot_stored += fams[f].comp_size > 0 ? fams[f].comp_size : fams[f].raw_size;
        tot_tree += fams[f].tree_size - fams[f].weight_size;
        tot_weights += fams[f].weight_size;
    }
    if (report) {
        /* Sibling packs share a stream. Count its bytes once, at the same
           boundary as the library, excluding alignment and pack stubs. */
        for (uint32_t f = 0; f < nfam; f++) {
            const fam_chunk *ch = &fams[f];
            size_t stored = ch->comp_size ? ch->comp_size : ch->raw_size;

            fprintf(report, "family %s  raw=%zu  stored=%zu  instructions=%zu  spelling=%zu\n",
                    ch->fam, ch->raw_size, stored, ch->tree_size - ch->weight_size, ch->weight_size);
        }
        if (tot_weights)
            fprintf(report, "%zu bytes in separate spelling weight streams\n", tot_weights);
        fprintf(report, "%zu stored family bytes, including %zu bytes in separate instruction streams\n",
                tot_stored, tot_tree);
    }

    if (acoustic_directory(packs, nspec))
        nspec++;
    for (int i = 0; i < nspec; i++) {
        clarus_pk_header h;

        memset(&h, 0, sizeof h);
        memcpy(h.magic, CLARUS_PACK_MAGIC, 4);
        h.format = CLARUS_PACK_FORMAT_POOL;
        h.total_size = (uint32_t)packs[i].stub_size;
        h.nsection = packs[i].p.nsection;
        h.content_hash = clarus_pack_hash(packs[i].stub + sizeof h, packs[i].stub_size - sizeof h, CLARUS_FNV_SEED);
        h.reserved[0] = packs[i].fam_id;
        memcpy(packs[i].stub, &h, sizeof h);
    }

    chunks = nfam;
    if (nfam && nfam < CLARUS_PK_CACHE_MAX &&
        share_directories(&fams[nfam], packs, nspec, nfam, report)) {
        tot_raw += fams[nfam].raw_size;
        tot_stored += fams[nfam].comp_size;
        chunks++;
    }

    fp = fopen(out_path, "wb");
    if (fp == NULL) {
        fprintf(stderr, "clarus-datac: %s: cannot be written\n", out_path);
        rc = -1;
        goto done;
    }
    fprintf(fp, "/* generated by clarus-datac --bundle (%d pack%s, %u chunk%s, %zu raw -> %zu stored bytes); do not edit */\n",
            nspec, nspec == 1 ? "" : "s", (unsigned)chunks, chunks == 1 ? "" : "s", tot_raw, tot_stored);
    fputs("#include <stddef.h>\n#include <stdint.h>\n\n#include \"pack/pack.h\"\n\n", fp);
    fputs("extern const clarus_pk_bundle clarus_pack_bundle;\n\n", fp);
    if (chunks > 0) {
        for (uint32_t f = 0; f < chunks; f++) {
            char cname[64];
            const uint8_t *cdata = fams[f].comp_size > 0 ? fams[f].comp : fams[f].raw;
            size_t clen = fams[f].comp_size > 0 ? fams[f].comp_size : fams[f].raw_size;

            if (clen == 0)
                continue;
            if (f == nfam)
                fprintf(fp, "/* shared directories, %zu raw bytes, %zu stored */\n", fams[f].raw_size, clen);
            else
                fprintf(fp, "/* %.2s family, %zu raw bytes, %zu stored including %zu instruction bytes */\n",
                        fams[f].fam, fams[f].raw_size, clen, fams[f].tree_size);
            snprintf(cname, sizeof cname, "clarus_pack_chunk_%u", (unsigned)f);
            if (write_u64_array(fp, cname, cdata, clen) != 0) {
                rc = -1;
                goto done;
            }
        }
        fprintf(fp, "static const clarus_pk_chunk clarus_pack_chunks[%u] = {\n", (unsigned)chunks);
        for (uint32_t f = 0; f < chunks; f++) {
            size_t clen = fams[f].comp_size > 0 ? fams[f].comp_size : fams[f].raw_size;

            if (clen > 0)
                fprintf(fp, "    { (const uint8_t *)clarus_pack_chunk_%u, %zuu, %zuu, %zuu, 0x%02xu, %zuu },\n",
                        (unsigned)f, fams[f].comp_size, fams[f].raw_size, fams[f].filt_size,
                        (unsigned)fams[f].lzma_prop, fams[f].tree_size);
            else
                fprintf(fp, "    { NULL, 0u, 0u, 0u, 0u, 0u },\n");
        }
        fprintf(fp, "};\nconst clarus_pk_bundle clarus_pack_bundle = { %uu, clarus_pack_chunks };\n\n", (unsigned)chunks);
    } else {
        fputs("const clarus_pk_bundle clarus_pack_bundle = { 0u, NULL };\n\n", fp);
    }

    for (int i = 0; i < nspec; i++) {
        fprintf(fp, "extern const unsigned char clarus_pack_%s[];\n"
                    "extern const size_t clarus_pack_%s_size;\n",
                packs[i].tag, packs[i].tag);
        fprintf(fp, "_Alignas(8) const unsigned char clarus_pack_%s[%zu] = {", packs[i].tag, packs[i].stub_size);
        for (size_t k = 0; k < packs[i].stub_size; k++)
            fprintf(fp, "%s%u,", k % 20 == 0 ? "\n    " : " ", (unsigned)packs[i].stub[k]);
        fprintf(fp, "\n};\nconst size_t clarus_pack_%s_size = %zu;\n\n", packs[i].tag, packs[i].stub_size);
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
    if (packs != NULL) {
        for (int i = 0; i < nspec; i++) {
            free(packs[i].tag);
            free(packs[i].raw);
            free(packs[i].stub);
        }
        free(packs);
    }
    if (fams != NULL) {
        for (uint32_t f = 0; f < nfam + 1; f++) {
            free(fams[f].raw);
            free(fams[f].comp);
        }
        free(fams);
    }
    return rc;
}
