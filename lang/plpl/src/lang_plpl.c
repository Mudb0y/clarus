/*
 * lang/plpl/src/lang_plpl.c -- Polish (language word 0x00110000). Hook table for the shared front
 * end (text/front.h); text analysis lives in lang/pl/src (pl.h). An engine is made for the
 * language only when `ready` answers 0 and its stage models are present (engine/engine.h).
 */
#include "pl.h"
#include "lang/lang.h"
#include "text/front.h"

extern const unsigned char clarus_pack_plpl[];     /* generated from lang/plpl/data by the build */
extern const size_t clarus_pack_plpl_size;

static const clarus_front_ops hooks_plpl = {
    pl_sentence_end,
    pl_expand,
    NULL,           /* main_fallback */
    pl_phrase,
    pl_pronounce,
    pl_sandhi,
    pl_char_name,
    NULL,           /* say_as */
    pl_ready
};

const clarus_lang clarus_lang_plpl = {
    CLARUS_LANG_ABI,
    0x00110000u,
    "plpl",
    clarus_pack_plpl,
    &clarus_pack_plpl_size,
    &clarus_front_lang_ops,
    &hooks_plpl
};
