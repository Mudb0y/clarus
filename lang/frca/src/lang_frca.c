/*
 * lang/frca/src/lang_frca.c -- Canadian French (language word 0x00030001). Registers the
 * language module using the shared French text analysis in lang/fr/src (fr.h). `fr_ready`
 * verifies that the data pack provides all required tables and prosody codes.
 */
#include "fr.h"
#include "lang/lang.h"
#include "text/front.h"

extern const unsigned char clarus_pack_frca[];    /* generated from lang/frca/data by the build */
extern const size_t clarus_pack_frca_size;

static const clarus_front_ops hooks_frca = {
    fl_sentence_end,
    fl_expand,
    NULL,       /* main_fallback */
    fl_phrase,
    fl_pronounce,
    fl_sandhi,
    fl_char_name,
    NULL,       /* say_as: unused for Canadian French */
    fr_ready
};

const clarus_lang clarus_lang_frca = {
    CLARUS_LANG_ABI,
    0x00030001u,
    "frca",
    clarus_pack_frca,
    &clarus_pack_frca_size,
    &fl_lang_ops,
    &hooks_frca
};
