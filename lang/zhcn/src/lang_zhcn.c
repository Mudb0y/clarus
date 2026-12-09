/*
 * lang/zhcn/src/lang_zhcn.c -- Mandarin Chinese (language word 0x00060000).
 */
#include "zh.h"

extern const unsigned char clarus_pack_zhcn[];     /* generated from lang/zhcn/data by the build */
extern const size_t clarus_pack_zhcn_size;

const clarus_lang clarus_lang_zhcn = {
    CLARUS_LANG_ABI,
    0x00060000u,
    "zhcn",
    clarus_pack_zhcn,
    &clarus_pack_zhcn_size,
    &clarus_zh_lang_ops,
    NULL
};
