/*
 * lang/dede/src/lang_dede.c -- German (language word 0x00040000). Registers the language module
 * using the shared German text analysis in lang/de/src: sentence splitting and token expansion
 * (de_sentence_end, de_expand), prosody planning (de_phrase), pronunciation (de_pronounce),
 * word-boundary sandhi (a no-op in German), spelling character names, and bracketed say-as
 * readers. Abbreviations and unknown tokens are handled in de_expand, so main_fallback is NULL.
 * de_ready verifies that the German data pack provides all required tables.
 */
#include "de.h"
#include "lang/lang.h"
#include "text/front.h"

extern const unsigned char clarus_pack_dede[];    /* generated from lang/dede/data by the build */
extern const size_t clarus_pack_dede_size;

static const clarus_front_ops hooks_dede = {
    de_sentence_end,    /* sentence_end */
    de_expand,          /* expand */
    NULL,       /* main_fallback: none; the abbreviation dictionary and the unknown tokens are read in expand */
    de_phrase,  /* phrase */
    de_pronounce,   /* pronounce */
    de_sandhi,  /* sandhi */
    de_char_name,   /* char_name */
    de_say_as,  /* say_as */
    de_ready
};

const clarus_lang clarus_lang_dede = {
    CLARUS_LANG_ABI,
    0x00040000u,
    "dede",
    clarus_pack_dede,
    &clarus_pack_dede_size,
    &clarus_front_lang_ops,
    &hooks_dede
};
