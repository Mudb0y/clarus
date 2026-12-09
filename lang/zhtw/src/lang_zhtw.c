/*
 * lang/zhtw/src/lang_zhtw.c -- Taiwanese Mandarin (language word 0x00060001).
 */
#include "zh.h"

extern const unsigned char clarus_pack_zhtw[];     /* generated from lang/zhtw/data by the build */
extern const size_t clarus_pack_zhtw_size;

const clarus_lang clarus_lang_zhtw = {
    CLARUS_LANG_ABI,
    0x00060001u,
    "zhtw",
    clarus_pack_zhtw,
    &clarus_pack_zhtw_size,
    &clarus_zh_lang_ops,
    NULL
};
