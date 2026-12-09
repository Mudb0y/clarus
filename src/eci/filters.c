/*
 * eci/filters.c -- ECI text-filter protocol wrapper around ssml/ssml.h.
 *
 * Implements per-instance SSML filter registration, handle management, activation, autoload
 * detection, and filtered-text lookup. All state is per-instance and thread-isolated.
 */
#include <stdlib.h>
#include <string.h>

#include "eci/eci_int.h"

#include "ssml/ssml.h"

/* Registration callback passed to eciRegisterFilter; returns NULL object pointer. */
int ECICALL ssmlFilterGetObject(unsigned int interface_id, void **out)
{
    (void)interface_id;
    if (out != NULL)
        *out = NULL;
    return 0;
}

static eci_filter *known(eci_inst *in, ECIFilterHand h)
{
    if (h == NULL)
        return NULL;
    for (int i = 0; i < ECI_FILTER_IDS; i++)
        if ((ECIFilterHand)in->reg[i].filter == h)
            return in->reg[i].filter;
    return NULL;
}

int eci_do_register_filter(eci_inst *in, unsigned int id, void *entry, void *attribute,
                           int autoload)
{
    typedef int (ECICALL *entry_fn)(unsigned int, void **);
    ECIFilterAttribute *about = attribute;
    entry_fn fn;

    /* `entry` is the address of a variable that holds the reader's entry point. */
    if (id >= ECI_FILTER_IDS || entry == NULL)
        return 6;
    memcpy(&fn, entry, sizeof fn);
    if (fn != ssmlFilterGetObject)
        return 6;               /* null, or not the one reader there is */
    if (in->reg[id].registered)
        return 5;
    in->reg[id].registered = true;
    in->reg[id].autoload = autoload != 0;       /* any non-zero value enables autoload */
    in->reg[id].filter = NULL;
    if (about != NULL) {
        memset(about->eciFilterName, 0, sizeof about->eciFilterName);
        strcpy(about->eciFilterName, "IBM SSML Filter");
        about->language = 0;    /* the reader is tied to no language */
    }
    return 0;
}

int eci_do_unregister_filter(eci_inst *in, unsigned int id, void *attribute)
{
    const ECIFilterAttribute *about = attribute;

    if (id >= ECI_FILTER_IDS || about == NULL)
        return 6;
    if (!in->reg[id].registered || about->language != 0)
        return 5;
    if (in->reg[id].filter != NULL)
        return 6;               /* a handle made from the registration still exists */
    in->reg[id].registered = false;
    in->reg[id].autoload = false;
    return 0;
}

ECIFilterHand eci_do_new_filter(eci_inst *in, int id, int scope)
{
    eci_filter *f;

    /* Only global scope (1) is supported; the SSML reader is language-independent. */
    if (id < 0 || id >= ECI_FILTER_IDS || !in->reg[id].registered || scope != 1)
        return NULL;
    if (in->reg[id].filter != NULL)
        return (ECIFilterHand)in->reg[id].filter;       /* the same handle again */
    f = calloc(1, sizeof *f);
    if (f == NULL)
        return NULL;
    f->id = id;
    in->reg[id].filter = f;
    return (ECIFilterHand)f;
}

int eci_do_delete_filter(eci_inst *in, ECIFilterHand filter)
{
    eci_filter *f = known(in, filter);

    if (f != NULL) {
        in->reg[f->id].filter = NULL;
        clarus_buf_free(&f->out);
        free(f);
    }
    return 0;                   /* always */
}

void eci_filters_free(eci_inst *in)
{
    for (int i = 0; i < ECI_FILTER_IDS; i++)
        if (in->reg[i].filter != NULL)
            (void)eci_do_delete_filter(in, (ECIFilterHand)in->reg[i].filter);
}

int eci_do_activate_filter(eci_inst *in, ECIFilterHand filter, bool on)
{
    eci_filter *f = known(in, filter);

    if (f == NULL)
        return 6;
    f->active = on;
    return 0;
}

int eci_do_set_filter(eci_inst *in, ECIFilterHand filter)
{
    eci_filter *f = known(in, filter);

    if (f != NULL)
        f->active = true;
    return 0;                   /* whatever happened */
}

int eci_do_update_filter(eci_inst *in, ECIFilterHand filter)
{
    (void)in;
    return filter == NULL ? 4 : 0;      /* does nothing to the reader */
}

/* ---- what the reader asks of the instance (ssml/ssml.h, clarus_ssml_env) --------------------------- */

static uint8_t env_features(void *ctx, uint32_t language)
{
    eci_langinfo li;

    (void)ctx;
    return eci_lang_info(language, &li) == 0 ? li.d.inv.facts->ssml_features : 0;
}

/* One step of a language's conversion from the phonetic alphabet: the longest entry of its
   "table/ipa" that s begins with. The table is rows of (the alphabet's characters, the language's
   symbols); both are bytes of the pack and stay valid. */
static size_t env_ipa(void *ctx, uint32_t language, const uint8_t *s, size_t n,
                      const uint8_t **sym, size_t *symlen)
{
    eci_langinfo li;
    const clarus_pk_dirent *ent;
    const clarus_pk_table *t;
    const clarus_pk_cell *cell;
    const uint8_t *base, *pool;
    size_t best = 0;

    (void)ctx;
    if (eci_lang_info(language, &li) != 0)
        return 0;
    ent = clarus_pack_find(&li.d.pack, "table/ipa");
    if (ent == NULL || ent->size < sizeof *t)
        return 0;
    base = clarus_pack_data(&li.d.pack, ent);
    t = (const clarus_pk_table *)(const void *)base;
    if (t->ncol < 2 || t->cells > ent->size || t->pool > ent->size
        || (uint64_t)t->nrow * t->ncol * sizeof *cell > ent->size - t->cells)
        return 0;
    cell = (const clarus_pk_cell *)(const void *)(base + t->cells);
    pool = base + t->pool;
    for (uint32_t r = 0; r < t->nrow; r++) {
        const clarus_pk_cell *key = &cell[(size_t)r * t->ncol], *val = key + 1;

        if (key->len == 0 || key->len <= best || key->len > n
            || (uint64_t)key->off + key->len > ent->size - t->pool
            || (uint64_t)val->off + val->len > ent->size - t->pool)
            continue;
        if (memcmp(pool + key->off, s, key->len) == 0) {
            best = key->len;
            *sym = pool + val->off;
            *symlen = val->len;
        }
    }
    return best;
}

/* Reads one document. 0, with the annotated text (UTF-8) appended to *out, or a negative error. */
static int read_document(eci_inst *in, const uint8_t *doc, size_t n, clarus_buf *out)
{
    enum { MAX_LANGS = 64 };
    uint32_t languages[MAX_LANGS];
    clarus_ssml_env env;
    int count = eci_usable_languages(languages, MAX_LANGS);

    if (count > MAX_LANGS)
        count = MAX_LANGS;
    memset(&env, 0, sizeof env);
    env.base_language = (uint32_t)in->param[eciLanguageDialect];
    env.base_voice = in->preset;                /* the preset the instance is speaking in       */
    env.base_volume = in->voice[0].eng[7];      /* voice 0's volume as it stands, engine units  */
    env.languages = languages;
    env.nlanguages = count;
    env.ctx = in;
    env.features = env_features;
    env.ipa = env_ipa;
    if (clarus_buf_reserve(out, 1) != 0)           /* so that an empty result is still a string    */
        return CLARUS_E_NOMEM;
    return clarus_ssml_convert(&env, doc, n, out);
}

/*
 * eciGetFilteredText: always returns 0. Output stays valid until the next document read through
 * `filter`; invalid documents produce an empty string. With a NULL or unknown handle returns
 * `text` unchanged; leaves `*out` untouched if `text` is NULL.
 */
int eci_do_get_filtered_text(eci_inst *in, ECIFilterHand filter, const void *text, char **out)
{
    eci_filter *f = known(in, filter);

    if (text == NULL || out == NULL)
        return 0;
    if (f == NULL) {
        *out = (char *)(uintptr_t)text;
        return 0;
    }
    clarus_buf_clear(&f->out);
    if (read_document(in, text, strlen(text), &f->out) != 0) {
        clarus_buf_clear(&f->out);
        if (f->out.p == NULL)
            return 0;           /* no memory even for an empty string: the variable is left */
    }
    *out = (char *)f->out.p;
    return 0;
}

int eci_filter_text(eci_inst *in, const uint8_t *s, size_t n, clarus_buf *res, bool *claimed)
{
    bool active = false, autoload = false;

    *claimed = false;
    for (int i = 0; i < ECI_FILTER_IDS; i++) {
        if (in->reg[i].filter != NULL && in->reg[i].filter->active)
            active = true;
        if (in->reg[i].registered && in->reg[i].autoload)
            autoload = true;
    }
    if (!active) {
        /* Automatic detection: claim SSML documents and persistently enable eciInputType = 1. */
        if (!autoload || !clarus_ssml_looks_like_document(s, n))
            return 0;
        *claimed = true;
    }
    if (read_document(in, s, n, res) != 0)
        return CLARUS_E_NOMEM;
    return 1;
}
