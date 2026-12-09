/*
 * lang/frfr/src/lang_frfr.c -- French (language word 0x00030000). Registers the language module
 * using the shared French text analysis in lang/fr/src (fr.h). `fr_ready` verifies that the data
 * pack provides all required tables and prosody codes.
 */
#include "fr.h"
#include "lang/lang.h"
#include "text/front.h"

extern const unsigned char clarus_pack_frfr[];    /* generated from lang/frfr/data by the build */
extern const size_t clarus_pack_frfr_size;

static const clarus_front_ops hooks_frfr = {
    fl_sentence_end,
    fl_expand,
    NULL,       /* main_fallback */
    fl_phrase,
    fl_pronounce,
    fl_sandhi,
    fl_char_name,
    fl_say_as,
    fr_ready
};

const clarus_lang clarus_lang_frfr = {
    CLARUS_LANG_ABI,
    0x00030000u,
    "frfr",
    clarus_pack_frfr,
    &clarus_pack_frfr_size,
    &fl_lang_ops,
    &hooks_frfr
};
