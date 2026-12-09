/*
 * lang/engb -- British English (language word 0x00010001).
 *
 * Shares core text analysis with US English (lang/en/src/en.h), adding British pack data
 * (lang/engb/data), across-word linking /r/ (`engb_sandhi`), and dialect flags (`EN_CV_GB_OFF`).
 */
#include "en.h"
#include "engb.h"
#include "lang/lang.h"
#include "text/front.h"

extern const unsigned char clarus_pack_engb[];     /* generated from lang/engb/data by the build */
extern const size_t clarus_pack_engb_size;

static const clarus_front_ops hooks_engb = {
    en_sentence_end,
    en_expand,
    en_main_fallback,
    en_phrase,
    en_pronounce,
    engb_sandhi,
    en_char_name,
    en_say_as,
    en_ready
};

const clarus_lang clarus_lang_engb = {
    CLARUS_LANG_ABI,
    0x00010001u,
    "engb",
    clarus_pack_engb,
    &clarus_pack_engb_size,
    &clarus_front_lang_ops,
    &hooks_engb
};
