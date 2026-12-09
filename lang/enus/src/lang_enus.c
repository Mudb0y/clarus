/*
 * lang/enus -- US English (language word 0x00010000).
 *
 * Registers the US English module with the shared English front-end hooks (lang/en/src/en.h)
 * and compiled pack data from lang/enus/data.
 */
#include "en.h"
#include "lang/lang.h"
#include "text/front.h"

extern const unsigned char clarus_pack_enus[];     /* generated from lang/enus/data by the build */
extern const size_t clarus_pack_enus_size;

static const clarus_front_ops hooks_enus = {
    en_sentence_end,
    en_expand,
    en_main_fallback,
    en_phrase,
    en_pronounce,
    en_sandhi,
    en_char_name,
    en_say_as,
    en_ready
};

const clarus_lang clarus_lang_enus = {
    CLARUS_LANG_ABI,
    0x00010000u,
    "enus",
    clarus_pack_enus,
    &clarus_pack_enus_size,
    &clarus_front_lang_ops,
    &hooks_enus
};
