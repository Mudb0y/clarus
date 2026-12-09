/*
 * lang/jajp/src/lang_jajp.c -- Japanese (language word 0x00080000). Registers the language module
 * using the Japanese text converter in lang/ja/src, which decodes Shift_JIS/EUC-JP/ISO-2022-JP
 * directly, segments text via lattice search, builds accent phrases and stretches, and formats
 * report output (ja_report).
 */
#include "ja.h"

extern const unsigned char clarus_pack_jajp[];     /* generated from lang/jajp/data by the build */
extern const size_t clarus_pack_jajp_size;

static const clarus_lang_ops ops_jajp = {
    ja_open,
    ja_close,
    ja_forget,
    ja_next_unit,
    ja_report           /* the shared writer, with the plan's accents on a last syllable left off */
};

const clarus_lang clarus_lang_jajp = {
    CLARUS_LANG_ABI,
    0x00080000u,
    "jajp",
    clarus_pack_jajp,
    &clarus_pack_jajp_size,
    &ops_jajp,
    NULL
};
