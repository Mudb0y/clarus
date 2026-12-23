/*
 * pack/pack.c -- the compiled data container: opening, finding, verifying.
 *
 * Contract: pack/pack.h; layout: docs/FORMATS.md. Compiled into both the engine and the host
 * tool clarus-datac, so it depends only on pack/pack.h and the C library.
 */
#include <string.h>

#include "base/utf8.h"
#include "pack/filter.h"
#include "pack/pack.h"
#include "pack/schema.h"
#ifndef CLARUS_HOST_TOOL
#include <stdatomic.h>
#include <stdlib.h>
#include "base/thread.h"
#include "pack/lzma.h"
#endif

uint32_t clarus_pack_hash(const void *bytes, size_t n, uint32_t seed)
{
    const uint8_t *b = bytes;
    uint32_t h = seed;

    for (size_t i = 0; i < n; i++) {
        h ^= b[i];
        h *= 16777619u;             /* the 32-bit FNV prime; unsigned, so it wraps by definition */
    }
    return h;
}

/* A directory name: 1 to 23 characters and nothing but noughts after them. */
static bool name_ok(const char *name)
{
    size_t len = 0;

    while (len < CLARUS_PACK_NAME_N && name[len] != '\0')
        len++;
    if (len == 0 || len == CLARUS_PACK_NAME_N)
        return false;
    for (size_t i = len; i < CLARUS_PACK_NAME_N; i++)
        if (name[i] != '\0')
            return false;
    return true;
}

#ifndef CLARUS_HOST_TOOL
extern const clarus_pk_bundle clarus_pack_bundle;

static clarus_mutex pk_cache_lock = CLARUS_MUTEX_INIT(pk_cache_lock);
static struct {
    atomic_int     ready;  /* All sections published. Partial families stay under the lock. */
    clarus_pk_pending *pending;
    const uint8_t *data;
    uint32_t       size;
} pk_cache[CLARUS_PK_CACHE_MAX];

void clarus_pack_release(void)
{
    clarus_mutex_lock(&pk_cache_lock);
    for (uint32_t i = 0; i < CLARUS_PK_CACHE_MAX; i++) {
        clarus_pk_discard_pending(&pk_cache[i].pending);
        atomic_store_explicit(&pk_cache[i].ready, 0, memory_order_relaxed);
        free((void *)pk_cache[i].data);
        pk_cache[i].data = NULL;
        pk_cache[i].size = 0;
    }
    clarus_mutex_unlock(&pk_cache_lock);
}

static int resolve_chunk(uint32_t cid, const clarus_pack *wanted, const uint8_t **out_data, uint32_t *out_size)
{
    const clarus_pk_chunk *ch;

    if (cid >= clarus_pack_bundle.nchunk || clarus_pack_bundle.chunk == NULL)
        return CLARUS_E_DATA;
    ch = &clarus_pack_bundle.chunk[cid];
    if ((ch->raw_size & 7u) != 0 || ch->tree_size > ch->comp_size ||
        (ch->tree_size && !ch->filt_size))
        return CLARUS_E_DATA;
    if (ch->comp_size == 0) {
        if (ch->raw_size > 0 && ch->data == NULL)
            return CLARUS_E_DATA;
        *out_data = ch->data;
        *out_size = ch->raw_size;
        return CLARUS_E_OK;
    }
    if (ch->data == NULL || cid >= CLARUS_PK_CACHE_MAX)
        return CLARUS_E_DATA;
    if (atomic_load_explicit(&pk_cache[cid].ready, memory_order_acquire) != 0) {
        *out_data = pk_cache[cid].data;
        *out_size = pk_cache[cid].size;
        return CLARUS_E_OK;
    }
    clarus_mutex_lock(&pk_cache_lock);
    if (!pk_cache[cid].data) {
        uint8_t *buf = malloc(ch->raw_size);

        if (buf == NULL) {
            clarus_mutex_unlock(&pk_cache_lock);
            return CLARUS_E_NOMEM;
        }
        if (((uintptr_t)buf & 7u) != 0) {
            free(buf);
            clarus_mutex_unlock(&pk_cache_lock);
            return CLARUS_E_DATA;
        }
        if (ch->filt_size > 0) {
            uint8_t *tmp = malloc(ch->filt_size);
            int drc;

            if (tmp == NULL) {
                free(buf);
                clarus_mutex_unlock(&pk_cache_lock);
                return CLARUS_E_NOMEM;
            }
            size_t prefix = ch->comp_size - ch->tree_size;
            drc = clarus_lzma_decode_ex(ch->data, prefix, tmp, ch->filt_size,
                                        ch->lzma_prop & 0x0Fu, ch->lzma_prop >> 4);
            size_t length = ch->filt_size;
            if (drc == CLARUS_E_OK)
                drc = clarus_pk_restore_words_in(tmp, &length, buf, ch->raw_size, wanted);
            if (drc == CLARUS_E_OK)
                drc = clarus_pk_unfilter_family(tmp, length, ch->data + prefix,
                                                ch->tree_size, buf, ch->raw_size, wanted, &pk_cache[cid].pending);
            free(tmp);
            if (drc != CLARUS_E_OK) {
                clarus_pk_discard_pending(&pk_cache[cid].pending);
                free(buf);
                clarus_mutex_unlock(&pk_cache_lock);
                return drc;
            }
        } else if (clarus_lzma_decode_ex(ch->data, ch->comp_size, buf, ch->raw_size,
                                         ch->lzma_prop & 0x0Fu, ch->lzma_prop >> 4) != CLARUS_E_OK) {
            free(buf);
            clarus_mutex_unlock(&pk_cache_lock);
            return CLARUS_E_DATA;
        }
        pk_cache[cid].data = buf;
        pk_cache[cid].size = ch->raw_size;
    } else {
        int rc = clarus_pk_load_pending(&pk_cache[cid].pending, wanted);
        if (rc != CLARUS_E_OK) {
            clarus_mutex_unlock(&pk_cache_lock);
            return rc;
        }
    }
    if (!pk_cache[cid].pending)
        atomic_store_explicit(&pk_cache[cid].ready, 1, memory_order_release);
    *out_data = pk_cache[cid].data;
    *out_size = pk_cache[cid].size;
    clarus_mutex_unlock(&pk_cache_lock);
    return CLARUS_E_OK;
}
#endif

static int open_pooled(clarus_pack *p, const clarus_pk_header *h, const void *bytes, size_t n)
{
#ifdef CLARUS_HOST_TOOL
    (void)p;
    (void)h;
    (void)bytes;
    (void)n;
    return CLARUS_E_DATA;
#else
    const clarus_pk_dirent *dir;
    const uint8_t *pool_data = NULL;
    uint32_t pool_size = 0;
    int rc;

    if ((size_t)h->total_size != n || (n & 7u) != 0)
        return CLARUS_E_DATA;
    if (h->format == CLARUS_PACK_FORMAT_DIRECTORY) {
        /* The last chunk holds the unfiltered directory arrays. Resolve
           it first, without requesting any sections of another locale. */
        uint32_t id = h->reserved[1], off = h->reserved[2];
        if (n != sizeof *h || h->reserved[0] >= id || id >= clarus_pack_bundle.nchunk ||
            id + 1 != clarus_pack_bundle.nchunk || !clarus_pack_bundle.chunk ||
            clarus_pack_bundle.chunk[id].filt_size || off % sizeof *dir)
            return CLARUS_E_DATA;
        rc = resolve_chunk(id, NULL, &pool_data, &pool_size);
        if (rc != CLARUS_E_OK)
            return rc;
        if (!pool_data || off > pool_size || h->nsection > (pool_size - off) / sizeof *dir)
            return CLARUS_E_DATA;
        dir = (const clarus_pk_dirent *)(const void *)(pool_data + off);
        if (clarus_pack_hash(dir, h->nsection * sizeof *dir, CLARUS_FNV_SEED) != h->content_hash)
            return CLARUS_E_DATA;
    } else {
        if (h->reserved[1] != 0 || h->reserved[2] != 0)
            return CLARUS_E_DATA;
        if (h->nsection > (n - sizeof *h) / sizeof *dir)
            return CLARUS_E_DATA;
        if (sizeof *h + (size_t)h->nsection * sizeof *dir != n)
            return CLARUS_E_DATA;
        dir = (const clarus_pk_dirent *)((const uint8_t *)bytes + sizeof *h);
    }
    const clarus_pack wanted = { .dir = dir, .nsection = h->nsection };
    rc = resolve_chunk(h->reserved[0], &wanted, &pool_data, &pool_size);
    if (rc != CLARUS_E_OK)
        return rc;

    for (uint32_t i = 0; i < h->nsection; i++) {
        const clarus_pk_dirent *d = &dir[i];

        if (!name_ok(d->name))
            return CLARUS_E_DATA;
        if (i > 0 && strcmp(dir[i - 1].name, d->name) >= 0)
            return CLARUS_E_DATA;
        if ((d->offset & 7u) != 0 || d->offset > pool_size || d->size > pool_size - d->offset)
            return CLARUS_E_DATA;
    }

    p->base = pool_data;
    p->size = pool_size;
    p->dir = dir;
    p->nsection = h->nsection;
    return CLARUS_E_OK;
#endif
}

int clarus_pack_open(clarus_pack *p, const void *bytes, size_t n)
{
    const clarus_pk_header *h = bytes;
    const clarus_pk_dirent *dir;
    size_t end;

    if (p == NULL)
        return CLARUS_E_ARG;
    memset(p, 0, sizeof *p);
    if (bytes == NULL || ((uintptr_t)bytes & 7u) != 0)
        return CLARUS_E_ARG;
    if (n < sizeof *h)
        return CLARUS_E_DATA;
    if (memcmp(h->magic, CLARUS_PACK_MAGIC, 4) != 0)
        return CLARUS_E_DATA;
    if (h->format == CLARUS_PACK_FORMAT_POOL || h->format == CLARUS_PACK_FORMAT_DIRECTORY)
        return open_pooled(p, h, bytes, n);
    if (h->format != CLARUS_PACK_FORMAT)
        return CLARUS_E_DATA;
    /* A pack is whole words: the compiler pads it to a multiple of 8. */
    if ((size_t)h->total_size != n || (n & 7u) != 0)
        return CLARUS_E_DATA;
    if (h->reserved[0] != 0 || h->reserved[1] != 0 || h->reserved[2] != 0)
        return CLARUS_E_DATA;
    if (h->nsection > (n - sizeof *h) / sizeof *dir)
        return CLARUS_E_DATA;

    dir = (const clarus_pk_dirent *)((const uint8_t *)bytes + sizeof *h);
    end = sizeof *h + (size_t)h->nsection * sizeof *dir;
    for (uint32_t i = 0; i < h->nsection; i++) {
        const clarus_pk_dirent *d = &dir[i];

        if (!name_ok(d->name))
            return CLARUS_E_DATA;
        if (i > 0 && strcmp(dir[i - 1].name, d->name) >= 0)
            return CLARUS_E_DATA;
        if ((d->offset & 7u) != 0 || d->offset < end || d->offset > n || d->size > n - d->offset)
            return CLARUS_E_DATA;
        end = (size_t)d->offset + d->size;
    }

    p->base = bytes;
    p->size = n;
    p->dir = dir;
    p->nsection = h->nsection;
    return CLARUS_E_OK;
}

const clarus_pk_dirent *clarus_pack_find(const clarus_pack *p, const char *name)
{
    if (p == NULL || name == NULL || p->dir == NULL || strlen(name) >= CLARUS_PACK_NAME_N)
        return NULL;
    for (uint32_t i = 0; i < p->nsection; i++)
        if (strcmp(p->dir[i].name, name) == 0)
            return &p->dir[i];
    return NULL;
}

const clarus_pk_dirent *clarus_pack_at(const clarus_pack *p, uint32_t i)
{
    if (p == NULL || p->dir == NULL || i >= p->nsection)
        return NULL;
    return &p->dir[i];
}

static bool all_zero(const uint8_t *b, size_t from, size_t to)
{
    for (size_t i = from; i < to; i++)
        if (b[i] != 0)
            return false;
    return true;
}

int clarus_pack_verify(const clarus_pack *p)
{
    const clarus_pk_header *h;
    size_t end;

    if (p == NULL || p->base == NULL || p->size < sizeof *h)
        return CLARUS_E_ARG;
    if ((const uint8_t *)p->dir != p->base + sizeof *h)
        return CLARUS_E_DATA;
    h = (const clarus_pk_header *)p->base;
    if (clarus_pack_hash(p->base + sizeof *h, p->size - sizeof *h, CLARUS_FNV_SEED) != h->content_hash)
        return CLARUS_E_DATA;
    end = sizeof *h + (size_t)p->nsection * sizeof *p->dir;
    for (uint32_t i = 0; i < p->nsection; i++) {
        if (!all_zero(p->base, end, p->dir[i].offset))
            return CLARUS_E_DATA;
        end = (size_t)p->dir[i].offset + p->dir[i].size;
    }
    /* After the last section a pack has only the noughts that bring it to a multiple of 8. */
    if (p->size - end >= 8 || (p->size & 7u) != 0 || !all_zero(p->base, end, p->size))
        return CLARUS_E_DATA;
    return CLARUS_E_OK;
}

/* ---- "table/<name>" reader (v1 and compact v2) ------------------------------------------------- */

static uint32_t pk_rd16(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static uint32_t pk_rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int pk_key_cmp(const uint8_t *a, size_t an, const uint8_t *b, size_t bn, bool *prefix)
{
    size_t m = an < bn ? an : bn;
    int c = m > 0 ? memcmp(a, b, m) : 0;

    if (c != 0)
        return c;
    if (prefix && an >= bn)
        *prefix = true;
    return an < bn ? -1 : an > bn ? 1 : 0;
}

/* Decodes one uleb128 length (at most 31 bits) from stream[*pos..limit). */
static bool pk_rd_uleb(const uint8_t *stream, uint32_t limit, uint32_t *pos, uint32_t *out)
{
    uint32_t val = 0, shift = 0;

    for (int i = 0; i < 5; i++) {
        uint8_t byte;

        if (*pos >= limit)
            return false;
        byte = stream[(*pos)++];
        if (i == 4 && (byte & 0xF8u) != 0)
            return false;
        val |= (uint32_t)(byte & 0x7Fu) << shift;
        if ((byte & 0x80u) == 0) {
            *out = val;
            return true;
        }
        shift += 7u;
    }
    return false;
}

static void pk_read_col(const uint8_t *p, clarus_pk_col *c)
{
    c->mode      = p[0];
    c->param     = p[1];
    c->nuniq     = (uint16_t)pk_rd16(p + 2);
    c->index_off = pk_rd32(p + 4);
    c->data_off  = pk_rd32(p + 8);
    c->pool_off  = pk_rd32(p + 12);
}

static const uint8_t *pk_col_cell(const uint8_t *base, size_t size, uint32_t nrow,
                                  const clarus_pk_col *c, uint32_t row, size_t *len)
{
    if (c->mode == CLARUS_PK_COL_FIXED) {
        uint64_t total = (uint64_t)nrow * c->nuniq;

        if (c->data_off > size || total > size - c->data_off)
            return NULL;
        if (len != NULL)
            *len = c->nuniq;
        return base + c->data_off + (size_t)row * c->nuniq;
    }
    bool paired = c->mode == CLARUS_PK_COL_PAIRED;
    if (paired || c->mode == CLARUS_PK_COL_DICT || c->mode == CLARUS_PK_COL_COSTS) {
        uint32_t nuniq = c->nuniq, bits = paired ? 16u : c->param, id = 0, s0, s1;
        if (paired && c->param && c->param != CLARUS_PK_SCORE_BITS)
            return NULL;
        uint64_t idx_bytes, off_bytes;

        if (nuniq == 0)
            return NULL;
        if (bits == 0) {
            if (nuniq != 1)
                return NULL;
            idx_bytes = 0;
        } else if (bits == 1 || bits == 2 || bits == 4 || bits == 8 || bits == 16) {
            if (bits < 16 && nuniq > (1u << bits))
                return NULL;
            idx_bytes = bits == 16 ? (uint64_t)nrow * 2u : ((uint64_t)nrow * bits + 7u) / 8u;
        } else {
            return NULL;
        }
        off_bytes = (uint64_t)(nuniq + 1u) * 4u;
        if (c->index_off > size || idx_bytes > size - c->index_off ||
            c->data_off > size || off_bytes > size - c->data_off || c->pool_off > size)
            return NULL;
        if (bits == 8) {
            id = base[c->index_off + row];
        } else if (bits == 16) {
            id = pk_rd16(base + c->index_off + (size_t)row * 2u);
            if (paired)
                id = c->param ? id >> CLARUS_PK_SCORE_BITS : id & (CLARUS_PK_SCORES - 1);
        } else if (bits != 0) {
            uint32_t per = 8u / bits;
            id = (base[c->index_off + row / per] >> ((row % per) * bits)) & ((1u << bits) - 1u);
        }
        if (id >= nuniq)
            return NULL;
        s0 = pk_rd32(base + c->data_off + (size_t)id * 4u);
        s1 = pk_rd32(base + c->data_off + (size_t)(id + 1u) * 4u);
        if (s0 > s1 || s1 > size - c->pool_off)
            return NULL;
        if (len != NULL)
            *len = s1 - s0;
        return base + c->pool_off + s0;
    }
    if (c->mode == CLARUS_PK_COL_BLOCKED || c->mode == CLARUS_PK_COL_ANALYSES) {
        uint32_t shift = c->param, bsize, blk, in_blk, pos, slen = 0;
        uint64_t nblocks;
        const uint8_t *stream;

        if (shift > 6u)
            return NULL;
        bsize = 1u << shift;
        nblocks = ((uint64_t)nrow + bsize - 1u) >> shift;
        if (c->index_off > size || nblocks * 4u > size - c->index_off ||
            c->data_off > size || c->pool_off > size - c->data_off)
            return NULL;
        blk = row >> shift;
        in_blk = row & (bsize - 1u);
        pos = pk_rd32(base + c->index_off + (size_t)blk * 4u);
        if (pos > c->pool_off)
            return NULL;
        stream = base + c->data_off;
        for (uint32_t k = 0; k <= in_blk; k++) {
            if (!pk_rd_uleb(stream, c->pool_off, &pos, &slen) || slen > c->pool_off - pos)
                return NULL;
            if (k == in_blk) {
                if (len != NULL)
                    *len = slen;
                return stream + pos;
            }
            pos += slen;
        }
    }
    return NULL;
}

const uint8_t *clarus_pk_table_cell(const clarus_pk_table *t, size_t size, uint32_t row,
                                    uint32_t col, size_t *len)
{
    const uint8_t *base = (const uint8_t *)t;

    if (t == NULL || size < sizeof *t || row >= t->nrow || col >= t->ncol)
        return NULL;
    if (t->cells == CLARUS_PK_TABLE_V2) {
        clarus_pk_col cd;

        if (t->pool > size || (size - t->pool) / sizeof(clarus_pk_col) < t->ncol)
            return NULL;
        pk_read_col(base + t->pool + (size_t)col * sizeof(clarus_pk_col), &cd);
        return pk_col_cell(base, size, t->nrow, &cd, row, len);
    }
    if (t->cells > size || t->pool > size ||
        (size - t->cells) / sizeof(clarus_pk_cell) / t->ncol < t->nrow)
        return NULL;
    {
        const clarus_pk_cell *c = (const clarus_pk_cell *)(const void *)(base + t->cells) +
                                  (size_t)row * t->ncol + col;
        if (c->off > size - t->pool || c->len > size - t->pool - c->off)
            return NULL;
        if (len != NULL)
            *len = c->len;
        return base + t->pool + c->off;
    }
}

/* Compare only the changed suffix. If the next spelling keeps more
   characters than we matched, it still sorts below the query. If it
   keeps fewer it is already past the query. Always count complete
   characters, since different letters may share a high byte. */
static int pk_front_block(const uint8_t *s, size_t size, const uint8_t *key, size_t n,
                          uint32_t first, uint32_t stop, bool *prefix)
{
    const uint8_t *end = s + size;
    unsigned last = 0, matched = 0;
    for (uint32_t r = first; r < stop; r++) {
        unsigned keep, len;
        const uint8_t *suffix = clarus_front_span(&s, end, r == first, last, &keep, &len);
        if (!suffix || keep < matched)
            return -1;
        if (keep == matched) {
            while (matched < n && matched < len) {
                const uint8_t *a = suffix + 2u * (matched - keep), *b = key + 2u * matched;
                int cmp = a[0] == b[0] ? a[1] - b[1] : a[0] - b[0];
                if (cmp > 0)
                    return -1;
                if (cmp < 0)
                    break;
                matched++;
            }
            if (matched == n) {
                if (prefix)
                    *prefix = true;
                return matched == len ? (int)r : -1;
            }
        }
        last = len;
    }
    return -1;
}

/* Count keys strictly before this value. One rank and one mask cover
   32 consecutive code points, even across a gap in the character set. */
static unsigned hex_before(const uint8_t *base, const clarus_pk_col *c, unsigned rows, unsigned value)
{
    unsigned group = value >> 5;
    if (group >= c->nuniq)
        return rows;
    uint32_t mask = pk_rd32(base + c->data_off + 4u * group);
    uint32_t bit = 1u << (value & 31u);
    return pk_rd16(base + c->index_off + 2u * group) + clarus_count_ones(mask & (bit - 1));
}

static int hex_find(const uint8_t *base, size_t size, const clarus_pk_col *c, uint32_t rows,
                    const uint8_t *key, size_t n, bool *prefix)
{
    if ((c->param != 4 && c->param != 5) || n > c->param || rows > UINT16_MAX ||
        c->index_off > size || 2u * c->nuniq > size - c->index_off ||
        c->data_off > size || 4u * c->nuniq > size - c->data_off)
        return -1;
    int v = clarus_hex_key(key, n);
    if (v < 0)
        return -1;
    unsigned shift = 4u * (c->param - (unsigned)n);
    unsigned start = (unsigned)v << shift;
    unsigned row = hex_before(base, c, rows, start);
    if (row >= rows)
        return -1;
    if (shift) {
        if (prefix)
            *prefix = row < hex_before(base, c, rows, start + (1u << shift));
        return -1;
    }
    uint32_t mask = pk_rd32(base + c->data_off + 4u * (start >> 5));
    if (!(mask & (1u << (start & 31u))))
        return -1;
    if (prefix)
        *prefix = true;
    return (int)row;
}

int clarus_pk_table_find(const clarus_pk_table *t, size_t size, const void *key, size_t n)
{
    return clarus_pk_table_prefix(t, size, key, n, NULL);
}

int clarus_pk_table_prefix(const clarus_pk_table *t, size_t size, const void *key, size_t n,
                           bool *prefix)
{
    const uint8_t *base = (const uint8_t *)t;
    const uint8_t *k = (const uint8_t *)key;

    if (prefix)
        *prefix = false;
    if (t == NULL || size < sizeof *t || t->ncol == 0 || t->nrow == 0 || (!key && n))
        return -1;
    if (t->cells == CLARUS_PK_TABLE_V2) {
        clarus_pk_col cd;

        if (t->pool > size || (size - t->pool) / sizeof(clarus_pk_col) < t->ncol)
            return -1;
        pk_read_col(base + t->pool, &cd);
        if (cd.mode == CLARUS_PK_COL_HEX)
            return hex_find(base, size, &cd, t->nrow, k, n, prefix);
        bool front = cd.mode == CLARUS_PK_COL_FRONT;
        if (cd.mode == CLARUS_PK_COL_BLOCKED || front) {
            uint8_t query[2 * SORTED_MAX];
            uint32_t shift = cd.param, bsize, blo = 0, bhi, blk, start, end, pos;
            uint64_t nblocks;
            const uint8_t *stream;

            if (shift > 6u)
                return -1;
            bsize = 1u << shift;
            nblocks = ((uint64_t)t->nrow + bsize - 1u) >> shift;
            if (cd.index_off > size || nblocks * 4u > size - cd.index_off ||
                cd.data_off > size || cd.pool_off > size - cd.data_off)
                return -1;
            if (front) {
                size_t used = 0;
                for (size_t i = 0; i < n;) {
                    uint32_t cp;
                    i += clarus_utf8_next(k + i, n - i, &cp);
                    if (cp > UINT16_MAX || cp == 0xfffd || used == sizeof query)
                        return -1;
                    query[used++] = (uint8_t)(cp >> 8);
                    query[used++] = (uint8_t)cp;
                }
                k = query;
                n = used;
            }
            stream = base + cd.data_off;
            bhi = (uint32_t)nblocks;
            while (blo < bhi) {
                uint32_t mid = blo + (bhi - blo) / 2u;
                uint32_t slen = 0;
                int cmp;

                pos = pk_rd32(base + cd.index_off + (size_t)mid * 4u);
                if (pos >= cd.pool_off)
                    return -1;
                if (front) {
                    unsigned len = stream[pos++];
                    if (!len || len > SORTED_MAX)
                        return -1;
                    slen = 2u * len;
                } else if (!pk_rd_uleb(stream, cd.pool_off, &pos, &slen)) {
                    return -1;
                }
                if (slen > cd.pool_off - pos)
                    return -1;
                cmp = pk_key_cmp(stream + pos, slen, k, n, prefix);
                if (cmp == 0)
                    return (int)(mid << shift);
                if (cmp < 0)
                    blo = mid + 1u;
                else
                    bhi = mid;
            }
            if (blo == 0)
                return -1;
            blk = blo - 1u;
            start = blk << shift;
            end = t->nrow - start < bsize ? t->nrow : start + bsize;
            pos = pk_rd32(base + cd.index_off + (size_t)blk * 4u);
            if (pos > cd.pool_off)
                return -1;
            if (front)
                return pk_front_block(stream + pos, cd.pool_off - pos, k, n / 2, start, end, prefix);
            for (uint32_t r = start; r < end; r++) {
                uint32_t slen = 0;
                int cmp;

                if (!pk_rd_uleb(stream, cd.pool_off, &pos, &slen) || slen > cd.pool_off - pos)
                    return -1;
                cmp = pk_key_cmp(stream + pos, slen, k, n, prefix);
                if (cmp == 0)
                    return (int)r;
                if (cmp > 0)
                    return -1;
                pos += slen;
            }
            return -1;
        }
        {
            uint32_t lo = 0, hi = t->nrow;

            while (lo < hi) {
                uint32_t mid = lo + (hi - lo) / 2u;
                size_t clen = 0;
                const uint8_t *cp = pk_col_cell(base, size, t->nrow, &cd, mid, &clen);
                int cmp;

                if (cp == NULL)
                    return -1;
                cmp = pk_key_cmp(cp, clen, k, n, prefix);
                if (cmp == 0)
                    return (int)mid;
                if (cmp < 0)
                    lo = mid + 1u;
                else
                    hi = mid;
            }
            return -1;
        }
    }
    if (t->cells > size || t->pool > size ||
        (size - t->cells) / sizeof(clarus_pk_cell) / t->ncol < t->nrow)
        return -1;
    {
        uint32_t lo = 0, hi = t->nrow;

        while (lo < hi) {
            uint32_t mid = lo + (hi - lo) / 2u;
            const clarus_pk_cell *c = (const clarus_pk_cell *)(const void *)(base + t->cells) +
                                      (size_t)mid * t->ncol;
            int cmp;

            if (c->off > size - t->pool || c->len > size - t->pool - c->off)
                return -1;
            cmp = pk_key_cmp(base + t->pool + c->off, c->len, k, n, prefix);
            if (cmp == 0)
                return (int)mid;
            if (cmp < 0)
                lo = mid + 1u;
            else
                hi = mid;
        }
        return -1;
    }
}
