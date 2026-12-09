/*
 * tests/unit/t_lang_registry.c -- the registry of the build's languages (lang/lang.h).
 *
 * The table itself is generated from the LANGS make variable; this holds what is true of it
 * whatever the languages are: every entry is whole, ids and tags are each their own, an entry is
 * found by its language word with any code-set byte, and nothing is found outside the table.
 */
#include "test.h"

#include "lang/lang.h"
#include "pack/pack.h"

int main(void)
{
    int n = clarus_lang_count();
    CHECK(n >= 1);                      /* the build refuses to have no language */
    CHECK(clarus_lang_at(-1) == NULL);
    CHECK(clarus_lang_at(n) == NULL);
    CHECK(clarus_lang_at(n + 1000) == NULL);

    for (int i = 0; i < n; i++) {
        const clarus_lang *lg = clarus_lang_at(i);
        CHECK(lg != NULL);
        if (lg == NULL)
            continue;
        CHECK_EQ(lg->abi, CLARUS_LANG_ABI);
        CHECK(lg->tag != NULL && lg->tag[0] != 0);
        CHECK_EQ(lg->id & 0x0000FF00u, 0);          /* the code-set byte is no part of an identity */
        CHECK(lg->id != 0);
        CHECK(lg->ops != NULL);
        CHECK(lg->pack != NULL);
        CHECK(lg->pack_size != NULL);
        if (lg->pack != NULL && lg->pack_size != NULL) {
            /* a pack, if only the empty one: its header, with its magic */
            CHECK(*lg->pack_size >= sizeof(clarus_pk_header));
            CHECK(memcmp(lg->pack, CLARUS_PACK_MAGIC, 4) == 0);
        }
        /* found by its language word, whatever the code-set byte */
        CHECK(clarus_lang_find(lg->id) == lg);
        CHECK(clarus_lang_find(lg->id | 0x00000100u) == lg);
        CHECK(clarus_lang_find(lg->id | 0x0000FF00u) == lg);
        for (int j = 0; j < i; j++) {
            const clarus_lang *other = clarus_lang_at(j);
            if (other == NULL || other->tag == NULL || lg->tag == NULL)
                continue;
            CHECK(other->id != lg->id);
            CHECK(strcmp(other->tag, lg->tag) != 0);
        }
    }

    /* what the table lacks */
    CHECK(clarus_lang_find(0) == NULL);
    CHECK(clarus_lang_find(0x7F7F0000u) == NULL);
    CHECK(clarus_lang_find(0x0000FF00u) == NULL);
    {
        /* another dialect of a language of the table is another language */
        const clarus_lang *first = clarus_lang_at(0);
        if (first != NULL) {
            uint32_t other = first->id ^ 0x00000080u;
            bool known = false;
            for (int i = 0; i < n; i++)
                known = known || (clarus_lang_at(i) != NULL && clarus_lang_at(i)->id == other);
            if (!known)
                CHECK(clarus_lang_find(other) == NULL);
        }
    }
    return clarus_test_end();
}
