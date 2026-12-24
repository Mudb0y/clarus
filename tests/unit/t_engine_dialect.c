/*
 * t_engine_dialect.c -- the dialect byte of a language word identifies the dialect:
 * British English is 0x00010001 and US English 0x00010000, and an instance asked for one is
 * never made from the other's data. Unregistered language IDs are refused regardless of dialect,
 * and the code-set byte (0x0000FF00) is not part of the identity.
 */
#include <string.h>

#include "test.h"

#include "engine/engine.h"
#include "lang/catalog.h"
#include "lang/lang.h"
#include "lang/langdata.h"

static bool registered(uint32_t id)
{
    for (int i = 0; i < clarus_lang_count(); i++)
        if (clarus_lang_at(i)->id == id)
            return true;
    return false;
}

int main(void)
{
    CHECK(clarus_lang_count() > 0);
    clarus_langdata metadata = {0};
    const clarus_lang missing = {0};
    CHECK_EQ(clarus_core_embedded(NULL, &metadata), CLARUS_E_ARG);
    CHECK_EQ(clarus_core_embedded(&missing, &metadata), CLARUS_E_ARG);
    for (int i = 0; i < clarus_lang_count(); i++) {
        const clarus_lang *lang = clarus_lang_at(i);
        uint32_t id = lang->id;
        /* ECI reads the metadata before asking the stages. */
        int opened = clarus_core_embedded(lang, &metadata);
        /* The API keeps the view checked by the probe. Check the directory too:
           two dialects may borrow the same pool but have different sections. */
        clarus_langdata data;
        int rc = clarus_core_probe_data(id | 0x0100u, &data);
        CHECK_EQ(rc, clarus_core_probe(id));
        /* The host catalog and this target must agree on every dialect,
           including the published settings of all eight voices. */
        bool listed = rc == 0 && data.inv.facts && data.presets;
        CHECK_EQ(clarus_catalog[i][0] != 0, listed);
        for (unsigned j = 0; j < CLARUS_CATALOG_VOICES; j++) {
            unsigned key = clarus_catalog[i][j];
            CHECK_EQ(key != 0, listed);
            if (listed && key)
                CHECK(!memcmp(clarus_catalog_voices[key - 1].v, data.presets->reported[j].v,
                              sizeof data.presets->reported[j].v));
        }
        if (rc == 0 && lang->pack != NULL) {
            clarus_pack pack = {0};
            CHECK_EQ(opened, 0);
            CHECK_EQ(clarus_pack_open(&pack, lang->pack, *lang->pack_size), 0);
            CHECK(data.pack.base == pack.base && metadata.pack.base == pack.base);
            CHECK(data.pack.dir == pack.dir && metadata.pack.dir == pack.dir);
            CHECK_EQ(data.pack.nsection, pack.nsection);
            CHECK(data.inv.facts == metadata.inv.facts);
            CHECK(data.presets == metadata.presets);
        }
        /* the language's own word and the same with a code-set byte are one language */
        CHECK_EQ(clarus_core_probe(id | 0x0100u), clarus_core_probe(id));
        CHECK_EQ(clarus_core_probe(id | 0xFF00u), clarus_core_probe(id));
        /* every other dialect byte of the family is a language of its own: refused unless the
           build holds it, and then answered by that language (not by this one) */
        for (unsigned d = 0; d < 8; d++) {
            uint32_t other = (id & ~0xFFu) | d;
            if (other == id || registered(other))
                continue;
            CHECK_EQ(clarus_core_probe(other), CLARUS_E_ARG);
            CHECK_EQ(clarus_core_probe_data(other, &data), CLARUS_E_ARG);
            clarus_core_cfg cfg;
            memset(&cfg, 0, sizeof cfg);
            cfg.language = other;
            clarus_core *e = NULL;
            CHECK_EQ(clarus_core_create(&cfg, &e), CLARUS_E_ARG);
            CHECK(e == NULL);
        }
        /* a dictionary set is kept for the dialect it was given for */
        clarus_core_cfg cfg;
        memset(&cfg, 0, sizeof cfg);
        cfg.language = id;
        clarus_core *e = NULL;
        if (clarus_core_create(&cfg, &e) == 0) {
            CHECK_EQ(clarus_core_language(e) & 0xFFu, id & 0xFFu);
            for (unsigned d = 0; d < 8; d++) {
                uint32_t other = (id & ~0xFFu) | d;
                if (other != id && !registered(other))
                    CHECK_EQ(clarus_core_set_dict(e, other, NULL), CLARUS_E_ARG);
            }
            clarus_core_destroy(e);
        }
    }
    return clarus_test_end();
}
