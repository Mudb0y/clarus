/*
 * text/dict_carried.c -- the dictionary a language carries: a read-only look into its pack.
 * Contract: text/dict.h.
 *
 * The sections are written by the data compiler's back end (tools/datac/kind_dict.c) from the
 * language's main-*.dict, root-*.dict and abbv-*.dict files; their layout and the search are
 * text/dict_format.h, which both sides compile. Nothing is opened, allocated or remembered here:
 * a lookup is a binary search in const data, safe from any thread.
 */
#include "pack/pack.h"
#include "text/dict_format.h"

/* The volume's section: 1 with its directory entry and its bytes, 0 if the language carries
   none, CLARUS_E_DATA if it is in a layout this library does not read. */
static int cdict_section(const clarus_langdata *L, int volume, const clarus_pk_dirent **de,
                         const uint8_t **sec)
{
    const char *name = clarus_cdict_section_name(volume);

    if (L == NULL || name == NULL || (*de = clarus_pack_find(&L->pack, name)) == NULL)
        return 0;
    if ((*de)->schema != CLARUS_PK_DICT_LAYOUT)
        return CLARUS_E_DATA;
    *sec = clarus_pack_data(&L->pack, *de);
    return 1;
}

int clarus_cdict_get(const clarus_langdata *L, int volume, const uint8_t *key, size_t kn, clarus_buf *out)
{
    const clarus_pk_dirent *de;
    const uint8_t *sec, *tr;
    size_t tn;
    int rc;

    if (key == NULL || kn == 0 || kn > CLARUS_DICT_KEY_MAX || out == NULL)
        return 0;
    if ((rc = cdict_section(L, volume, &de, &sec)) <= 0)
        return rc;
    if ((rc = clarus_cdict_find(sec, de->size, key, kn, &tr, &tn)) <= 0)
        return rc;
    return clarus_buf_append(out, tr, tn) == 0 ? 1 : CLARUS_E_NOMEM;
}

int clarus_cdict_check(const clarus_langdata *L)
{
    for (int volume = CLARUS_DICT_MAIN; volume <= CLARUS_DICT_ABBV; volume++) {
        const clarus_pk_dirent *de;
        const uint8_t *sec;
        int rc = cdict_section(L, volume, &de, &sec);

        if (rc < 0)
            return CLARUS_E_DATA;
        if (rc > 0 && (clarus_cdict_validate(sec, de->size) != 0 || de->count != clarus_cdict_rd32(sec)))
            return CLARUS_E_DATA;
    }
    return 0;
}

uint32_t clarus_cdict_count(const clarus_langdata *L, int volume)
{
    const clarus_pk_dirent *de;
    const uint8_t *sec, *pool;
    uint32_t count, pool_size;

    if (cdict_section(L, volume, &de, &sec) <= 0 ||
        clarus_cdict_frame(sec, de->size, &count, &pool, &pool_size) != 0)
        return 0;
    return count;
}
