/*
 * lang/kokr/src/lang_kokr.c -- Korean (language word 0x000A0000).
 */
#include "ko.h"

extern const unsigned char clarus_pack_kokr[];     /* generated from lang/kokr/data by the build */
extern const size_t clarus_pack_kokr_size;

const clarus_lang clarus_lang_kokr = {
    CLARUS_LANG_ABI,
    0x000A0000u,
    "kokr",
    clarus_pack_kokr,
    &clarus_pack_kokr_size,
    &clarus_ko_lang_ops,
    NULL
};
