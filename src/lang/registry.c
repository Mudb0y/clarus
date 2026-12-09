/* lang/registry.c -- the languages of this build. Contract: lang/lang.h.
   The table itself is generated from the LANGS make variable (build/<config>/gen/lang_registry.c). */
#include "lang/lang.h"

extern const clarus_lang *const clarus_lang_registry[];
extern const int clarus_lang_registry_count;

int clarus_lang_count(void)
{
    return clarus_lang_registry_count;
}

const clarus_lang *clarus_lang_at(int i)
{
    if (i < 0 || i >= clarus_lang_registry_count)
        return NULL;
    return clarus_lang_registry[i];
}

const clarus_lang *clarus_lang_find(uint32_t id)
{
    id &= 0xFFFF00FFu;      /* the code-set byte is not part of a language's identity */
    for (int i = 0; i < clarus_lang_registry_count; i++)
        if (clarus_lang_registry[i]->id == id)
            return clarus_lang_registry[i];
    return NULL;
}
