/*
 * lang/itit/src/lang_itit.c -- Italian (language word 0x00050000). Registers the language module
 * using the text analysis in lang/it/src (it.h). Italian has no bracketed say-as readers, so
 * `say_as` is NULL. `it_ready` verifies that the data pack provides all required tables and codes.
 */
#include "it.h"
#include "lang/lang.h"
#include "text/front.h"

extern const unsigned char clarus_pack_itit[];    /* generated from lang/itit/data by the build */
extern const size_t clarus_pack_itit_size;

static const clarus_front_ops hooks_itit = {
    it_sentence_end,
    it_expand,
    NULL,       /* main_fallback */
    it_phrase,
    it_pronounce,
    it_sandhi,
    it_char_name,
    NULL,       /* say_as: unused for Italian */
    it_ready
};

const clarus_lang clarus_lang_itit = {
    CLARUS_LANG_ABI,
    0x00050000u,
    "itit",
    clarus_pack_itit,
    &clarus_pack_itit_size,
    &clarus_front_lang_ops,
    &hooks_itit
};
