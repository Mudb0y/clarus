/*
 * lang/eses/src/lang_eses.c -- Castilian Spanish (language word 0x00020000). Registers the
 * language module using the shared Spanish text analysis in lang/es/src. Spanish has no
 * bracketed say-as readers, so `say_as` is NULL.
 */
#include "es.h"
#include "lang/lang.h"
#include "text/front.h"

extern const unsigned char clarus_pack_eses[];    /* generated from lang/eses/data by the build */
extern const size_t clarus_pack_eses_size;

static const clarus_front_ops hooks_eses = {
    es_sentence_end,
    es_expand,
    NULL,       /* main_fallback */
    es_phrase,
    es_pronounce,
    es_sandhi,
    es_char_name,
    NULL,       /* say_as: unused for Spanish */
    es_ready
};

const clarus_lang clarus_lang_eses = {
    CLARUS_LANG_ABI,
    0x00020000u,
    "eses",
    clarus_pack_eses,
    &clarus_pack_eses_size,
    &clarus_front_lang_ops,
    &hooks_eses
};
