/*
 * pack/pack.c -- the compiled data container: opening, finding, verifying.
 *
 * Contract: pack/pack.h; layout: docs/FORMATS.md. Compiled into both the engine and the host
 * tool clarus-datac, so it depends only on pack/pack.h and the C library.
 */
#include <string.h>

#include "pack/pack.h"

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
    if (memcmp(h->magic, CLARUS_PACK_MAGIC, 4) != 0 || h->format != CLARUS_PACK_FORMAT)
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
    return CLARUS_OK;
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
    return CLARUS_OK;
}
