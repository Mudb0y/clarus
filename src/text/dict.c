/*
 * text/dict.c -- user dictionary sets and volumes (contract: text/dict.h).
 *
 * Each volume stores a hash table for exact lookups plus a monotonic insertion-sequence ordering
 * so concurrent walks never repeat or skip entries that stay present across replacements or
 * deletions.
 *
 * Storage has instance lifetime (allocated on caller updates, freed on last reference drop),
 * protected by one mutex per dictionary set.
 */
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "base/thread.h"
#include "lang/lang.h"
#include "pack/pack.h"
#include "text/dict_format.h"
#include "text/dict_int.h"

struct clarus_dictset_node {
    clarus_dictset_node *next;        /* in its bucket; in a batch before that                */
    uint32_t       hash;
    uint32_t       seq;         /* its place in the volume's order                      */
    uint16_t       kn, tn;
    uint8_t        bytes[];     /* the key, then the translation                        */
};

typedef struct dict_slot {
    uint32_t       seq;
    clarus_dictset_node *node;        /* NULL where an entry was deleted                      */
} dict_slot;

typedef struct dict_vol {
    clarus_dictset_node **bucket;     /* nbucket chains; nbucket is 0 or a power of two       */
    size_t          nbucket;
    dict_slot      *order;      /* ascending seq                                        */
    size_t          norder, cap, holes;
    size_t          count;      /* entries                                              */
    uint32_t        next_seq;   /* the number the next new key gets; never 0            */
} dict_vol;

struct clarus_dictset {
    atomic_uint refs;
    uint32_t    language;
    int         encoding;
    clarus_mutex   lock;
    dict_vol    vol[CLARUS_DICT_VOLUMES];
};

/* ---- entries ------------------------------------------------------------------------------- */

static uint32_t dict_hash(const uint8_t *s, size_t n)
{
    uint32_t h = 2166136261u;                       /* FNV-1a */
    for (size_t i = 0; i < n; i++)
        h = (h ^ s[i]) * 16777619u;
    return h;
}

static clarus_dictset_node *node_new(const uint8_t *key, size_t kn, const uint8_t *tr, size_t tn)
{
    clarus_dictset_node *e = malloc(sizeof *e + kn + tn);
    if (e == NULL)
        return NULL;
    e->next = NULL;
    e->hash = dict_hash(key, kn);
    e->seq = 0;
    e->kn = (uint16_t)kn;
    e->tn = (uint16_t)tn;
    memcpy(e->bytes, key, kn);
    memcpy(e->bytes + kn, tr, tn);
    return e;
}

void clarus_dictset_batch_init(clarus_dictset_batch *b)
{
    b->head = NULL;
    b->tail = &b->head;
    b->n = 0;
}

int clarus_dictset_batch_add(clarus_dictset_batch *b, const uint8_t *key, size_t kn, const uint8_t *tr, size_t tn)
{
    clarus_dictset_node *e;

    if (kn == 0 || kn > CLARUS_DICT_KEY_MAX || tn == 0 || tn > CLARUS_DICT_TR_MAX)
        return CLARUS_E_ARG;
    if ((e = node_new(key, kn, tr, tn)) == NULL)
        return CLARUS_E_NOMEM;
    *b->tail = e;
    b->tail = &e->next;
    b->n++;
    return 0;
}

void clarus_dictset_batch_free(clarus_dictset_batch *b)
{
    for (clarus_dictset_node *e = b->head, *next; e != NULL; e = next) {
        next = e->next;
        free(e);
    }
    clarus_dictset_batch_init(b);
}

/* ---- one volume (the caller holds the set's lock) ------------------------------------------ */

/* The link that holds the entry with this key, or the end of its chain. */
static clarus_dictset_node **vol_find(dict_vol *v, const uint8_t *key, size_t kn, uint32_t hash)
{
    clarus_dictset_node **link = &v->bucket[hash & (v->nbucket - 1)];
    while (*link != NULL) {
        clarus_dictset_node *e = *link;
        if (e->hash == hash && e->kn == kn && memcmp(e->bytes, key, kn) == 0)
            break;
        link = &e->next;
    }
    return link;
}

/* The first slot whose number is at least seq. */
static size_t vol_slot(const dict_vol *v, uint32_t seq)
{
    size_t lo = 0, hi = v->norder;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (v->order[mid].seq < seq)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

static void vol_compact(dict_vol *v)
{
    size_t n = 0;
    for (size_t i = 0; i < v->norder; i++)
        if (v->order[i].node != NULL)
            v->order[n++] = v->order[i];
    v->norder = n;
    v->holes = 0;
}

/* The numbers have run out (four thousand million keys have come in): number what is there from
   1 again. A walk under way at that moment loses its place; nothing else can tell. */
static void vol_renumber(dict_vol *v)
{
    vol_compact(v);
    for (size_t i = 0; i < v->norder; i++)
        v->order[i].seq = v->order[i].node->seq = (uint32_t)(i + 1);
    v->next_seq = (uint32_t)(v->norder + 1);
}

/* More buckets, if they can be had: a volume works with too few, only more slowly. */
static void vol_rehash(dict_vol *v, size_t entries)
{
    size_t nb = v->nbucket ? v->nbucket : 16;
    clarus_dictset_node **bucket;

    while (nb < entries && nb <= SIZE_MAX / (2 * sizeof *bucket))
        nb *= 2;
    if (nb == v->nbucket || (bucket = calloc(nb, sizeof *bucket)) == NULL)
        return;
    for (size_t i = 0; i < v->nbucket; i++)
        for (clarus_dictset_node *e = v->bucket[i], *next; e != NULL; e = next) {
            next = e->next;
            e->next = bucket[e->hash & (nb - 1)];
            bucket[e->hash & (nb - 1)] = e;
        }
    free(v->bucket);
    v->bucket = bucket;
    v->nbucket = nb;
}

/* Room for `extra` more keys, so that putting them cannot fail. */
static bool vol_reserve(dict_vol *v, size_t extra)
{
    size_t want = v->norder + extra;

    if (want < extra || want > SIZE_MAX / sizeof *v->order)
        return false;
    if (want > v->cap) {
        size_t cap = v->cap < 8 ? 16 : v->cap * 2;
        dict_slot *order;
        if (cap < want || cap > SIZE_MAX / sizeof *order)
            cap = want;
        if ((order = realloc(v->order, cap * sizeof *order)) == NULL)
            return false;
        v->order = order;
        v->cap = cap;
    }
    if (v->count + extra > v->nbucket)
        vol_rehash(v, v->count + extra);
    return v->nbucket != 0;
}

/* Puts an entry in, in place of the one with its key if there is one. Room has been reserved. */
static void vol_put(dict_vol *v, clarus_dictset_node *e)
{
    clarus_dictset_node **link = vol_find(v, e->bytes, e->kn, e->hash);
    clarus_dictset_node *old = *link;

    if (old != NULL) {                              /* the key keeps its place in the order */
        e->seq = old->seq;
        e->next = old->next;
        *link = e;
        v->order[vol_slot(v, e->seq)].node = e;
        free(old);
        return;
    }
    if (v->next_seq == UINT32_MAX)
        vol_renumber(v);
    e->seq = v->next_seq++;
    e->next = NULL;
    *link = e;
    v->order[v->norder].seq = e->seq;
    v->order[v->norder].node = e;
    v->norder++;
    v->count++;
}

static void vol_remove(dict_vol *v, const uint8_t *key, size_t kn)
{
    clarus_dictset_node **link, *e;

    if (v->nbucket == 0)
        return;
    link = vol_find(v, key, kn, dict_hash(key, kn));
    if ((e = *link) == NULL)
        return;
    *link = e->next;
    v->order[vol_slot(v, e->seq)].node = NULL;
    v->holes++;
    v->count--;
    free(e);
    if (v->holes > 16 && v->holes > v->norder / 2)
        vol_compact(v);
}

static void vol_clear(dict_vol *v)
{
    for (size_t i = 0; i < v->norder; i++)
        free(v->order[i].node);
    free(v->order);
    free(v->bucket);
    memset(v, 0, sizeof *v);
}

/* ---- sets ---------------------------------------------------------------------------------- */

/* What the language's own data says its published encoding is: the "language" section of the
   pack the build's registry holds for it. One byte a character when nothing says otherwise. */
static int language_encoding(uint32_t language)
{
    const clarus_lang *lang = clarus_lang_find(language);
    const clarus_pk_dirent *de;
    clarus_pack pack;

    if (lang == NULL || lang->pack == NULL || lang->pack_size == NULL ||
        clarus_pack_open(&pack, lang->pack, *lang->pack_size) != 0 ||
        (de = clarus_pack_find(&pack, "language")) == NULL || de->size < sizeof(clarus_pk_lang))
        return CLARUS_ENC_CP1252;
    return ((const clarus_pk_lang *)clarus_pack_data(&pack, de))->encoding;
}

clarus_dictset *clarus_dictset_new_enc(uint32_t language, int encoding)
{
    clarus_dictset *d = calloc(1, sizeof *d);

    if (d == NULL)
        return NULL;
    if (clarus_mutex_init(&d->lock) != 0) {
        free(d);
        return NULL;
    }
    atomic_init(&d->refs, 1u);
    d->language = language;
    d->encoding = encoding;
    for (int i = 0; i < CLARUS_DICT_VOLUMES; i++)
        d->vol[i].next_seq = 1;
    return d;
}

clarus_dictset *clarus_dictset_new(uint32_t language)
{
    return clarus_dictset_new_enc(language, language_encoding(language));
}

void clarus_dictset_retain(clarus_dictset *d)
{
    if (d != NULL)
        atomic_fetch_add_explicit(&d->refs, 1u, memory_order_relaxed);
}

void clarus_dictset_release(clarus_dictset *d)
{
    if (d == NULL || atomic_fetch_sub_explicit(&d->refs, 1u, memory_order_acq_rel) != 1u)
        return;
    for (int i = 0; i < CLARUS_DICT_VOLUMES; i++)
        vol_clear(&d->vol[i]);
    clarus_mutex_destroy(&d->lock);
    free(d);
}

uint32_t clarus_dictset_language(const clarus_dictset *d)
{
    return d != NULL ? d->language : 0;
}

int clarus_dictset_encoding(const clarus_dictset *d)
{
    return d != NULL ? d->encoding : CLARUS_ENC_CP1252;
}

/* ---- the calls ----------------------------------------------------------------------------- */

int clarus_dictset_volume_check(int volume, unsigned volumes)
{
    if (volume < 0 || volume >= CLARUS_DICT_VOLUMES)
        return CLARUS_DICT_ACCESS;
    return (volumes >> volume) & 1u ? CLARUS_DICT_OK : CLARUS_DICT_BAD_VOLUME;
}

int clarus_dictset_update(clarus_dictset *d, int volume, unsigned volumes,
                    const uint8_t *key, size_t kn, const uint8_t *tr, size_t tn)
{
    clarus_dictset_node *e = NULL;
    dict_vol *v;
    int rc;

    if (d == NULL)
        return CLARUS_DICT_ACCESS;
    if ((rc = clarus_dictset_volume_check(volume, volumes)) != CLARUS_DICT_OK)
        return rc;
    if (key == NULL || kn == 0 || (tr != NULL && tn == 0))
        return CLARUS_DICT_ACCESS;
    kn = clarus_dictfmt_cut(d->encoding, key, kn, CLARUS_DICT_KEY_MAX);
    if (tr != NULL) {
        tn = clarus_dictfmt_cut(d->encoding, tr, tn, CLARUS_DICT_TR_MAX);
        if ((e = node_new(key, kn, tr, tn)) == NULL)
            return CLARUS_DICT_NOMEM;
    }
    v = &d->vol[volume];
    rc = CLARUS_DICT_OK;
    clarus_mutex_lock(&d->lock);
    if (e == NULL)
        vol_remove(v, key, kn);
    else if (vol_reserve(v, 1))
        vol_put(v, e);
    else
        rc = CLARUS_DICT_NOMEM;
    clarus_mutex_unlock(&d->lock);
    if (rc != CLARUS_DICT_OK)
        free(e);
    return rc;
}

int clarus_dictset_get(clarus_dictset *d, int volume, unsigned volumes,
                 const uint8_t *key, size_t kn, clarus_buf *out)
{
    dict_vol *v;
    int rc;

    if (d == NULL || out == NULL)
        return CLARUS_DICT_ACCESS;
    if ((rc = clarus_dictset_volume_check(volume, volumes)) != CLARUS_DICT_OK)
        return rc;
    if (key == NULL || kn == 0 || kn > CLARUS_DICT_KEY_MAX)
        return CLARUS_DICT_NO_ENTRY;
    v = &d->vol[volume];
    rc = CLARUS_DICT_NO_ENTRY;
    clarus_mutex_lock(&d->lock);
    if (v->nbucket != 0) {
        const clarus_dictset_node *e = *vol_find(v, key, kn, dict_hash(key, kn));
        if (e != NULL)
            rc = clarus_buf_append(out, e->bytes + e->kn, e->tn) == 0 ? CLARUS_DICT_OK : CLARUS_DICT_NOMEM;
    }
    clarus_mutex_unlock(&d->lock);
    return rc;
}

int clarus_dictset_walk(clarus_dictset *d, int volume, unsigned volumes,
                  uint32_t *cursor, clarus_buf *key, clarus_buf *tr)
{
    dict_vol *v;
    size_t i;
    int rc;

    if (d == NULL || cursor == NULL || key == NULL || tr == NULL)
        return CLARUS_DICT_ACCESS;
    if ((rc = clarus_dictset_volume_check(volume, volumes)) != CLARUS_DICT_OK)
        return rc;
    v = &d->vol[volume];
    rc = CLARUS_DICT_NO_ENTRY;
    clarus_mutex_lock(&d->lock);
    for (i = vol_slot(v, *cursor); i < v->norder && v->order[i].node == NULL; i++)
        ;
    if (i < v->norder) {
        const clarus_dictset_node *e = v->order[i].node;
        size_t key_len = key->len;
        if (clarus_buf_append(key, e->bytes, e->kn) != 0) {
            rc = CLARUS_DICT_NOMEM;
        } else if (clarus_buf_append(tr, e->bytes + e->kn, e->tn) != 0) {
            key->len = key_len;                     /* all or nothing */
            key->p[key_len] = 0;
            rc = CLARUS_DICT_NOMEM;
        } else {
            *cursor = e->seq + 1;
            rc = CLARUS_DICT_OK;
        }
    }
    clarus_mutex_unlock(&d->lock);
    return rc;
}

size_t clarus_dictset_count(clarus_dictset *d, int volume)
{
    size_t n;

    if (d == NULL || volume < 0 || volume >= CLARUS_DICT_VOLUMES)
        return 0;
    clarus_mutex_lock(&d->lock);
    n = d->vol[volume].count;
    clarus_mutex_unlock(&d->lock);
    return n;
}

int clarus_dictset_apply(clarus_dictset *d, int volume, clarus_dictset_batch *b)
{
    dict_vol *v = &d->vol[volume];
    int rc = CLARUS_DICT_OK;

    clarus_mutex_lock(&d->lock);
    if (b->n != 0 && !vol_reserve(v, b->n)) {
        rc = CLARUS_DICT_NOMEM;
    } else {
        for (clarus_dictset_node *e = b->head, *next; e != NULL; e = next) {
            next = e->next;
            vol_put(v, e);
        }
        clarus_dictset_batch_init(b);                     /* the volume owns them now */
    }
    clarus_mutex_unlock(&d->lock);
    clarus_dictset_batch_free(b);
    return rc;
}
