/*
 * eci/dicts.c -- ECI dictionary handles and volume access.
 *
 * Set storage, limits, and file format live in text/dict.h. This file implements handle
 * tracking per instance, active set assignment per language, speaking-state guards, and the
 * per-instance lookup result buffer (valid until the next dictionary call).
 *
 * A dictionary set belongs to its creation language for life; supported volumes follow that
 * language even if the instance switches to another language later.
 *
 * The engine receives updates through the worker command queue (clarus_core_set_dict) and retains
 * its own reference so caller handles may be deleted safely at any time.
 */
#include <stdlib.h>
#include <string.h>

#include "eci/eci_int.h"

/* The handle, if it is one of this instance's; else NULL. */
static eci_dict *known(eci_inst *in, ECIDictHand h)
{
    eci_dict *d;

    for (d = in->dicts; d != NULL; d = d->next)
        if ((ECIDictHand)d == h)
            return d;
    return NULL;
}

static int tell_engine(eci_inst *in, uint32_t language, clarus_dictset *set)
{
    eci_cmd *c = eci_cmd_new(in, ECI_CMD_DICT, NULL, 0);

    if (c == NULL)
        return CLARUS_E_NOMEM;
    c->language = language;
    c->set = set;
    if (set != NULL)
        clarus_dictset_retain(set);
    return eci_enqueue(in, c);
}

ECIDictHand eci_do_new_dict(eci_inst *in)
{
    uint32_t language = (uint32_t)in->param[eciLanguageDialect] & 0xFFFF00FFu;
    eci_dict *d = calloc(1, sizeof *d);

    if (d == NULL)
        return NULL_DICT_HAND;
    d->set = clarus_dictset_new(language);
    if (d->set == NULL) {
        free(d);
        return NULL_DICT_HAND;
    }
    d->language = language;
    d->volumes = in->cur.d.inv.facts->dict_volumes;
    d->next = in->dicts;
    in->dicts = d;
    return (ECIDictHand)d;      /* made, not in force */
}

ECIDictHand eci_do_get_dict(eci_inst *in)
{
    int i = eci_lang_index((uint32_t)in->param[eciLanguageDialect]);

    return i < 0 ? NULL_DICT_HAND : (ECIDictHand)in->in_force[i];
}

int eci_do_set_dict(eci_inst *in, ECIDictHand dict)
{
    eci_dict *d;
    int i;

    if (dict == NULL_DICT_HAND) {       /* every set of every language goes out of force */
        for (i = 0; i < clarus_lang_count(); i++) {
            if (in->in_force[i] == NULL)
                continue;
            if (tell_engine(in, in->in_force[i]->language, NULL) != 0)
                return eciDictOutOfMemory;
            in->in_force[i] = NULL;
        }
        return eciDictNoError;
    }
    d = known(in, dict);
    if (d == NULL)
        return eciDictAccessError;
    i = eci_lang_index(d->language);
    if (i < 0)
        return eciDictAccessError;
    if (in->in_force[i] != d) {         /* for the set's own language, whatever the instance is in */
        if (tell_engine(in, d->language, d->set) != 0)
            return eciDictOutOfMemory;
        in->in_force[i] = d;
    }
    return eciDictNoError;
}

ECIDictHand eci_do_delete_dict(eci_inst *in, ECIDictHand dict)
{
    eci_dict *d = known(in, dict), **link;
    int i;

    if (d == NULL)
        return NULL_DICT_HAND;
    i = eci_lang_index(d->language);
    if (i >= 0 && in->in_force[i] == d) {
        (void)tell_engine(in, d->language, NULL);
        in->in_force[i] = NULL;
    }
    for (link = &in->dicts; *link != d; link = &(*link)->next)
        ;
    *link = d->next;
    clarus_dictset_release(d->set);
    free(d);
    return NULL_DICT_HAND;      /* always null */
}

void eci_dicts_free(eci_inst *in)
{
    eci_dict *d, *next;

    for (d = in->dicts; d != NULL; d = next) {
        next = d->next;
        clarus_dictset_release(d->set);
        free(d);
    }
    in->dicts = NULL;
}

/* Both load and save return eciDictAccessError (6) on any error, including unsupported volumes. */
int eci_do_load_dict(eci_inst *in, ECIDictHand dict, int volume, const void *filename)
{
    eci_dict *d = known(in, dict);
    eci_langinfo li;
    const clarus_pk_char *charset = NULL;

    if (d == NULL || filename == NULL)
        return eciDictAccessError;
    if (eci_lang_info(d->language, &li) == 0)
        charset = li.d.charset;
    return clarus_dictset_load(d->set, volume, d->volumes, filename, charset) == CLARUS_DICT_OK
               ? eciDictNoError : eciDictAccessError;
}

int eci_do_save_dict(eci_inst *in, ECIDictHand dict, int volume, const void *filename)
{
    eci_dict *d = known(in, dict);

    if (d == NULL || filename == NULL)
        return eciDictAccessError;
    return clarus_dictset_save(d->set, volume, d->volumes, filename) == CLARUS_DICT_OK
               ? eciDictNoError : eciDictAccessError;
}

int eci_do_update_dict(eci_inst *in, ECIDictHand dict, int volume, const void *key,
                       const void *translation)
{
    eci_dict *d = known(in, dict);

    if (d == NULL || key == NULL)
        return eciDictAccessError;
    return clarus_dictset_update(d->set, volume, d->volumes, key, strlen(key),
                           translation, translation != NULL ? strlen(translation) : 0);
}

/* Looks the key up into this instance's buffer. An CLARUS_DICT_* value. */
static int lookup(eci_inst *in, eci_dict *d, int volume, const void *key)
{
    clarus_buf_clear(&in->dict_tr);
    if (clarus_buf_reserve(&in->dict_tr, 1) != 0)
        return CLARUS_DICT_NOMEM;
    return clarus_dictset_get(d->set, volume, d->volumes, key, strlen(key), &in->dict_tr);
}

const char *eci_do_dict_lookup(eci_inst *in, ECIDictHand dict, int volume, const void *key)
{
    eci_dict *d = known(in, dict);

    if (d == NULL || key == NULL || *(const char *)key == 0)
        return NULL;
    if (lookup(in, d, volume, key) != CLARUS_DICT_OK)
        return NULL;
    return (const char *)in->dict_tr.p;
}

/*
 * eciDictLookupA: returns 0 with translation when found, or 4 (eciDictNoEntry) when missing.
 * Out-of-range volumes (< 0 or >= CLARUS_DICT_VOLUMES) return 4 and set *translation = NULL. For
 * volumes valid structurally but unsupported by the language, returns 7 if caller left a non-NULL
 * pointer in *translation or 4 if NULL, leaving *translation unchanged. Part-of-speech is untouched
 * for volumes 0..2.
 */
int eci_do_dict_lookup_a(eci_inst *in, ECIDictHand dict, int volume, const void *key,
                         ECIInputText *translation, ECIPartOfSpeech *part)
{
    eci_dict *d = known(in, dict);
    int rc;

    (void)part;
    if (d == NULL)
        return eciDictNoEntry;
    if (volume < 0 || volume >= CLARUS_DICT_VOLUMES) {
        if (translation != NULL)
            *translation = NULL;
        return eciDictNoEntry;
    }
    if ((d->volumes & 1u << volume) == 0)
        return translation != NULL && *translation != NULL ? eciDictInvalidVolume : eciDictNoEntry;
    if (key == NULL || *(const char *)key == 0)
        return eciDictNoEntry;
    rc = lookup(in, d, volume, key);
    if (rc != CLARUS_DICT_OK)
        return rc == CLARUS_DICT_NOMEM ? eciDictOutOfMemory : eciDictNoEntry;
    if (translation != NULL)
        *translation = in->dict_tr.p;
    return eciDictNoError;
}

/* The walk calls: 0 with an entry, 4 when there are no more. Each volume of a set has one walk
   position. */
int eci_do_dict_find(eci_inst *in, ECIDictHand dict, int volume, ECIInputText *key,
                     ECIInputText *translation, bool first)
{
    eci_dict *d = known(in, dict);
    int rc;

    if (d == NULL || volume < 0 || volume >= CLARUS_DICT_VOLUMES)
        return eciDictAccessError;
    if (first)
        d->cursor[volume] = 0;
    clarus_buf_clear(&in->dict_key);
    clarus_buf_clear(&in->dict_tr);
    if (clarus_buf_reserve(&in->dict_key, 1) != 0 || clarus_buf_reserve(&in->dict_tr, 1) != 0)
        return eciDictOutOfMemory;
    rc = clarus_dictset_walk(d->set, volume, d->volumes, &d->cursor[volume], &in->dict_key, &in->dict_tr);
    if (rc != CLARUS_DICT_OK)
        return rc;
    if (key != NULL)
        *key = in->dict_key.p;
    if (translation != NULL)
        *translation = in->dict_tr.p;
    return eciDictNoError;
}
