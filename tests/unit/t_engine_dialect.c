/*
 * t_engine_dialect.c -- the dialect byte of a language word identifies the dialect:
 * British English is 0x00010001 and US English 0x00010000, and an instance asked for one is
 * never made from the other's data. Unregistered language IDs are refused regardless of dialect,
 * and the code-set byte (0x0000FF00) is not part of the identity. Needs no model or language data.
 */
#include <string.h>

#include "test.h"

#include "engine/engine.h"
#include "lang/lang.h"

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
    for (int i = 0; i < clarus_lang_count(); i++) {
        uint32_t id = clarus_lang_at(i)->id;
        /* the language's own word and the same with a code-set byte are one language */
        CHECK_EQ(clarus_engine_probe(id | 0x0100u), clarus_engine_probe(id));
        CHECK_EQ(clarus_engine_probe(id | 0xFF00u), clarus_engine_probe(id));
        /* every other dialect byte of the family is a language of its own: refused unless the
           build holds it, and then answered by that language (not by this one) */
        for (unsigned d = 0; d < 8; d++) {
            uint32_t other = (id & ~0xFFu) | d;
            if (other == id || registered(other))
                continue;
            CHECK_EQ(clarus_engine_probe(other), CLARUS_E_ARG);
            clarus_engine_cfg cfg;
            memset(&cfg, 0, sizeof cfg);
            cfg.language = other;
            clarus_engine *e = NULL;
            CHECK_EQ(clarus_engine_create(&cfg, &e), CLARUS_E_ARG);
            CHECK(e == NULL);
        }
        /* a dictionary set is kept for the dialect it was given for */
        clarus_engine_cfg cfg;
        memset(&cfg, 0, sizeof cfg);
        cfg.language = id;
        clarus_engine *e = NULL;
        if (clarus_engine_create(&cfg, &e) == 0) {
            CHECK_EQ(clarus_engine_language(e) & 0xFFu, id & 0xFFu);
            for (unsigned d = 0; d < 8; d++) {
                uint32_t other = (id & ~0xFFu) | d;
                if (other != id && !registered(other))
                    CHECK_EQ(clarus_engine_set_dict(e, other, NULL), CLARUS_E_ARG);
            }
            clarus_engine_destroy(e);
        }
    }
    return clarus_test_end();
}
