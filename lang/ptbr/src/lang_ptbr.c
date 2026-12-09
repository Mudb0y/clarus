/*
 * lang/ptbr/src/lang_ptbr.c -- Brazilian Portuguese (language word 0x00070000).
 *
 * Registers the Brazilian Portuguese module and its front-end hooks (pt.h). An engine can be
 * instantiated once `pt_ready` returns 0 and stage models are present in the pack (engine/engine.h).
 */
#include "pt.h"
#include "lang/lang.h"
#include "text/front.h"

extern const unsigned char clarus_pack_ptbr[];    /* generated from lang/ptbr/data by the build */
extern const size_t clarus_pack_ptbr_size;

static const clarus_front_ops hooks_ptbr = {
    pt_sentence_end,
    pt_expand,
    NULL,       /* main_fallback */
    pt_phrase,
    pt_pronounce,
    pt_sandhi,
    pt_char_name,
    NULL,       /* say_as */
    pt_ready
};

const clarus_lang clarus_lang_ptbr = {
    CLARUS_LANG_ABI,
    0x00070000u,
    "ptbr",
    clarus_pack_ptbr,
    &clarus_pack_ptbr_size,
    &clarus_front_lang_ops,
    &hooks_ptbr
};
