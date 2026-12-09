/*
 * lang/esus/src/lang_esus.c -- Latin American Spanish (language word 0x00020001). Registers the
 * language module using the shared Spanish text analysis in lang/es/src. Spanish has no
 * bracketed say-as readers, so `say_as` is NULL.
 */
#include "es.h"
#include "lang/lang.h"
#include "text/front.h"

extern const unsigned char clarus_pack_esus[];    /* generated from lang/esus/data by the build */
extern const size_t clarus_pack_esus_size;

static const clarus_front_ops hooks_esus = {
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

const clarus_lang clarus_lang_esus = {
    CLARUS_LANG_ABI,
    0x00020001u,
    "esus",
    clarus_pack_esus,
    &clarus_pack_esus_size,
    &clarus_front_lang_ops,
    &hooks_esus
};
