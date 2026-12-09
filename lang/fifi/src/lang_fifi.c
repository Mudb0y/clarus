/*
 * lang/fifi/src/lang_fifi.c -- Finnish (language word 0x00090000). Registers the language module
 * using the text analysis in lang/fi/src. Finnish has no bracketed say-as readers.
 */
#include "fi.h"
#include "lang/lang.h"
#include "text/front.h"

extern const unsigned char clarus_pack_fifi[];    /* generated from lang/fifi/data by the build */
extern const size_t clarus_pack_fifi_size;

static const clarus_front_ops hooks_fifi = {
    fi_sentence_end,
    fi_expand,
    NULL,       /* main_fallback */
    fi_phrase,
    fi_pronounce,
    fi_sandhi,
    fi_char_name,
    NULL,       /* say_as */
    fi_ready
};

const clarus_lang clarus_lang_fifi = {
    CLARUS_LANG_ABI,
    0x00090000u,
    "fifi",
    clarus_pack_fifi,
    &clarus_pack_fifi_size,
    &clarus_front_lang_ops,
    &hooks_fifi
};
