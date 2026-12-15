/*
 * api/dict.c -- clarus_dict: a caller's pronunciation dictionary for one language
 * (include/clarus.h), over a dictionary set (text/dict.h).
 *
 * The set holds UTF-8 whatever the language (clarus_dictset_new_enc with CLARUS_ENC_UTF8_MAPPED),
 * and the engine core recodes at its boundary (engine/engine.c, env_dict), so that what the
 * caller writes is what the caller reads back and what a file holds. A set is thread-safe and
 * reference-counted; the core keeps its own reference to a set in use, so a clarus_dict is no
 * more than the caller's handle and is freed with the caller's reference.
 */
#include <stdlib.h>
#include <string.h>

#include "api/api_int.h"

#include "pack/schema.h"

struct clarus_dict {
    clarus_dictset *set;
    const api_lang *lang;
};

/* The volume a table is, and whether the language has it. The numbers are the same. */
static int volume_of(const clarus_dict *d, clarus_dict_table table, clarus_status *st)
{
    if (d == NULL || (int)table < 0 || (int)table >= CLARUS_DICT_VOLUMES) {
        *st = CLARUS_ERR_INVALID_ARGUMENT;
        return -1;
    }
    if ((d->lang->data.inv.facts->dict_volumes & (1u << table)) == 0) {
        *st = CLARUS_ERR_UNSUPPORTED;
        return -1;
    }
    *st = CLARUS_OK;
    return (int)table;
}

static unsigned volumes(const clarus_dict *d)
{
    return d->lang->data.inv.facts->dict_volumes;
}

static clarus_status dict_status(int rc)
{
    switch (rc) {
    case CLARUS_DICT_OK:         return CLARUS_OK;
    case CLARUS_DICT_NOMEM:      return CLARUS_ERR_OUT_OF_MEMORY;
    case CLARUS_DICT_NO_ENTRY:   return CLARUS_ERR_NOT_FOUND;
    case CLARUS_DICT_BAD_VOLUME: return CLARUS_ERR_UNSUPPORTED;
    case CLARUS_DICT_ACCESS:     return CLARUS_ERR_IO;
    default:                     return CLARUS_ERR_INTERNAL;
    }
}

/* A key or value the API takes: well-formed UTF-8, not empty, and nothing that would not survive
   a save and a load (a line break anywhere; in a key, a tab too). */
static bool good_string(const char *s, bool key)
{
    const uint8_t *p = (const uint8_t *)s;
    size_t n;
    clarus_buf clean = CLARUS_BUF_INIT;
    bool ok;

    if (s == NULL || *s == 0)
        return false;
    n = strlen(s);
    for (size_t i = 0; i < n; i++)
        if (p[i] == '\n' || p[i] == '\r' || (key && p[i] == '\t'))
            return false;
    if (api_utf8_clean(p, n, &clean) != 0) {
        clarus_buf_free(&clean);
        return false;
    }
    ok = clean.len == n && memcmp(clean.p, p, n) == 0;
    clarus_buf_free(&clean);
    return ok;
}

clarus_status clarus_dict_new(const char *language, clarus_dict **dict)
{
    const api_lang *l;
    clarus_dict *d;

    if (dict == NULL)
        return CLARUS_ERR_INVALID_ARGUMENT;
    *dict = NULL;
    l = api_lang_find(language);
    if (l == NULL)
        return CLARUS_ERR_UNSUPPORTED;
    d = calloc(1, sizeof *d);
    if (d == NULL)
        return CLARUS_ERR_OUT_OF_MEMORY;
    d->set = clarus_dictset_new_enc(l->id, CLARUS_ENC_UTF8_MAPPED);
    if (d->set == NULL) {
        free(d);
        return CLARUS_ERR_OUT_OF_MEMORY;
    }
    d->lang = l;
    *dict = d;
    return CLARUS_OK;
}

void clarus_dict_free(clarus_dict *dict)
{
    if (dict == NULL)
        return;
    clarus_dictset_release(dict->set);
    free(dict);
}

const clarus_language *clarus_dict_language(const clarus_dict *dict)
{
    return dict != NULL ? &dict->lang->pub : NULL;
}

int clarus_dict_has_table(const clarus_dict *dict, clarus_dict_table table)
{
    clarus_status st;

    return volume_of(dict, table, &st) >= 0;
}

clarus_status clarus_dict_set(clarus_dict *dict, clarus_dict_table table, const char *key, const char *value)
{
    clarus_status st;
    int v = volume_of(dict, table, &st);

    if (v < 0)
        return st;
    if (!good_string(key, true) || !good_string(value, false))
        return CLARUS_ERR_INVALID_ARGUMENT;
    return dict_status(clarus_dictset_update(dict->set, v, volumes(dict), (const uint8_t *)key, strlen(key),
                                             (const uint8_t *)value, strlen(value)));
}

clarus_status clarus_dict_remove(clarus_dict *dict, clarus_dict_table table, const char *key)
{
    clarus_buf tr = CLARUS_BUF_INIT;
    clarus_status st;
    int v = volume_of(dict, table, &st), rc;

    if (v < 0)
        return st;
    if (key == NULL)
        return CLARUS_ERR_INVALID_ARGUMENT;
    rc = clarus_dictset_get(dict->set, v, volumes(dict), (const uint8_t *)key, strlen(key), &tr);
    clarus_buf_free(&tr);
    if (rc != CLARUS_DICT_OK)
        return dict_status(rc);
    return dict_status(clarus_dictset_update(dict->set, v, volumes(dict), (const uint8_t *)key, strlen(key),
                                             NULL, 0));
}

clarus_status clarus_dict_lookup(const clarus_dict *dict, clarus_dict_table table, const char *key, char **value)
{
    clarus_buf tr = CLARUS_BUF_INIT;
    clarus_status st;
    int v = volume_of(dict, table, &st), rc;

    if (value != NULL)
        *value = NULL;
    if (v < 0)
        return st;
    if (key == NULL || value == NULL)
        return CLARUS_ERR_INVALID_ARGUMENT;
    rc = clarus_dictset_get(dict->set, v, volumes(dict), (const uint8_t *)key, strlen(key), &tr);
    if (rc == CLARUS_DICT_OK && clarus_buf_reserve(&tr, 1) != 0)
        rc = CLARUS_DICT_NOMEM;
    if (rc != CLARUS_DICT_OK) {
        clarus_buf_free(&tr);
        return dict_status(rc);
    }
    *value = (char *)tr.p;              /* malloc'ed, NUL-terminated (base/arena.h): clarus_free */
    return CLARUS_OK;
}

size_t clarus_dict_count(const clarus_dict *dict, clarus_dict_table table)
{
    clarus_status st;
    int v = volume_of(dict, table, &st);

    return v < 0 ? 0 : clarus_dictset_count(dict->set, v);
}

clarus_status clarus_dict_foreach(const clarus_dict *dict, clarus_dict_table table, clarus_dict_fn fn, void *user)
{
    clarus_buf key = CLARUS_BUF_INIT, tr = CLARUS_BUF_INIT;
    clarus_status st;
    uint32_t cursor = 0;
    int v = volume_of(dict, table, &st), rc;

    if (v < 0)
        return st;
    if (fn == NULL)
        return CLARUS_ERR_INVALID_ARGUMENT;
    for (;;) {
        clarus_buf_clear(&key);
        clarus_buf_clear(&tr);
        rc = clarus_dictset_walk(dict->set, v, volumes(dict), &cursor, &key, &tr);
        if (rc == CLARUS_DICT_NO_ENTRY) {
            st = CLARUS_OK;
            break;
        }
        if (rc == CLARUS_DICT_OK && (clarus_buf_reserve(&key, 1) != 0 || clarus_buf_reserve(&tr, 1) != 0))
            rc = CLARUS_DICT_NOMEM;
        if (rc != CLARUS_DICT_OK) {
            st = dict_status(rc);
            break;
        }
        if (fn(user, (const char *)key.p, (const char *)tr.p) != 0) {
            st = CLARUS_OK;
            break;
        }
    }
    clarus_buf_free(&key);
    clarus_buf_free(&tr);
    return st;
}

/* The path as given, but never searched for along $PATH as the set's loader would a bare name. */
static char *local_path(const char *path)
{
    size_t n = strlen(path);
    char *p = malloc(n + 3);

    if (p == NULL)
        return NULL;
#ifdef _WIN32
    if (strpbrk(path, "/\\:") != NULL)
#else
    if (strchr(path, '/') != NULL)
#endif
    {
        memcpy(p, path, n + 1);
    } else {
        p[0] = '.';
        p[1] = '/';
        memcpy(p + 2, path, n + 1);
    }
    return p;
}

clarus_status clarus_dict_load(clarus_dict *dict, clarus_dict_table table, const char *path)
{
    clarus_status st;
    int v = volume_of(dict, table, &st), rc;
    char *p;

    if (v < 0)
        return st;
    if (path == NULL || *path == 0)
        return CLARUS_ERR_INVALID_ARGUMENT;
    if ((p = local_path(path)) == NULL)
        return CLARUS_ERR_OUT_OF_MEMORY;
    rc = clarus_dictset_load(dict->set, v, volumes(dict), p, dict->lang->data.charset);
    free(p);
    return dict_status(rc);
}

clarus_status clarus_dict_save(const clarus_dict *dict, clarus_dict_table table, const char *path)
{
    clarus_status st;
    int v = volume_of(dict, table, &st);

    if (v < 0)
        return st;
    if (path == NULL || *path == 0)
        return CLARUS_ERR_INVALID_ARGUMENT;
    return dict_status(clarus_dictset_save(dict->set, v, volumes(dict), path));
}

/* ---- in an engine (engine.c holds no reference of its own: the core does) ---------------------- */

clarus_status clarus_engine_use_dict(clarus_engine *engine, clarus_dict *dict)
{
    if (engine == NULL || dict == NULL)
        return CLARUS_ERR_INVALID_ARGUMENT;
    if (engine->in_call)
        return CLARUS_ERR_BUSY;
    return api_status(clarus_core_set_dict(engine->core, dict->lang->id, dict->set));
}

clarus_status clarus_engine_drop_dict(clarus_engine *engine, const char *language)
{
    if (engine == NULL)
        return CLARUS_ERR_INVALID_ARGUMENT;
    if (engine->in_call)
        return CLARUS_ERR_BUSY;
    if (language != NULL) {
        const api_lang *l = api_lang_find(language);

        if (l == NULL)
            return CLARUS_ERR_UNSUPPORTED;
        return api_status(clarus_core_set_dict(engine->core, l->id, NULL));
    }
    {
        uint32_t ids[64];
        size_t n = api_lang_ids(ids, CLARUS_COUNT(ids));

        for (size_t i = 0; i < n; i++)
            (void)clarus_core_set_dict(engine->core, ids[i], NULL);
    }
    return CLARUS_OK;
}
