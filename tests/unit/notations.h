/*
 * tests/unit/notations.h -- pronunciation notation flags and language words for every supported
 * language, mirroring language.tsv metadata so unit tests can verify pack consistency.
 *
 * Used by tests/unit/t_pron_*.
 */
#ifndef CLARUS_PRON_NOTATIONS_H
#define CLARUS_PRON_NOTATIONS_H

#include <string.h>

#include "pack/schema.h"
#include "text/pron.h"

typedef struct clarus_notation {
    const char *tag;            /* language directory name under lang/ */
    uint32_t    id;             /* the published language word                   */
    uint32_t    flags;          /* CLARUS_LF_*: the notation's, and the lineage     */
    uint8_t     period_ms;
    uint8_t     encoding;
} clarus_notation;

static const clarus_notation clarus_notations[] = {
    { "enus", 0x00010000u, CLARUS_LF_STRESS_2 | CLARUS_LF_QUOTED_FIRST, 5, CLARUS_ENC_CP1252 },
    { "engb", 0x00010001u, CLARUS_LF_STRESS_2 | CLARUS_LF_QUOTED_FIRST, 5, CLARUS_ENC_CP1252 },
    { "dede", 0x00040000u, CLARUS_LF_STRESS_2 | CLARUS_LF_STRICT_SYLS, 5, CLARUS_ENC_CP1252 },
    { "eses", 0x00020000u, 0u, 5, CLARUS_ENC_CP1252 },
    { "esus", 0x00020001u, 0u, 5, CLARUS_ENC_CP1252 },
    { "frfr", 0x00030000u, CLARUS_LF_STRESS_2 | CLARUS_LF_STRESS_AT_VOWEL, 5, CLARUS_ENC_CP1252 },
    { "frca", 0x00030001u, CLARUS_LF_STRESS_2 | CLARUS_LF_STRESS_AT_VOWEL, 5, CLARUS_ENC_CP1252 },
    { "itit", 0x00050000u, 0u, 5, CLARUS_ENC_CP1252 },
    { "plpl", 0x00110000u, 0u, 5, CLARUS_ENC_UTF8_MAPPED },
    { "jajp", 0x00080000u, CLARUS_LF_PITCH_ACCENT | CLARUS_LF_ROMANISER, 5, CLARUS_ENC_CONVERTER },
    { "fifi", 0x00090000u, CLARUS_LF_STRESS_2 | CLARUS_LF_STRICT_SYLS | CLARUS_LF_NEEDS_BOUNDS |
                           CLARUS_LF_SPACE_GROUPS | CLARUS_LF_LATER_LINEAGE, 1, CLARUS_ENC_CP1252 },
    { "ptbr", 0x00070000u, CLARUS_LF_STRESS_2 | CLARUS_LF_NEEDS_PRIMARY | CLARUS_LF_SPACE_GROUPS |
                           CLARUS_LF_LATER_LINEAGE, 1, CLARUS_ENC_CP1252 },
    { "kokr", 0x000a0000u, CLARUS_LF_LATER_LINEAGE | CLARUS_LF_SPACE_GROUPS | CLARUS_LF_ROMANISER |
                           CLARUS_LF_NO_DIGITS, 1, CLARUS_ENC_CONVERTER },
    { "zhcn", 0x00060000u, CLARUS_LF_LATER_LINEAGE | CLARUS_LF_SPACE_GROUPS | CLARUS_LF_ROMANISER |
                           CLARUS_LF_TONE_STRESS, 1, CLARUS_ENC_CONVERTER },
    { "zhtw", 0x00060001u, CLARUS_LF_LATER_LINEAGE | CLARUS_LF_SPACE_GROUPS | CLARUS_LF_ROMANISER |
                           CLARUS_LF_TONE_STRESS, 1, CLARUS_ENC_CONVERTER }
};

static inline const clarus_notation *clarus_notation_find(const char *tag)
{
    for (size_t i = 0; i < CLARUS_COUNT(clarus_notations); i++)
        if (strcmp(clarus_notations[i].tag, tag) == 0) return &clarus_notations[i];
    return NULL;
}

/* The pack's facts of a language, as far as the notation needs them. */
static inline void clarus_notation_facts(const clarus_notation *n, clarus_pk_lang *facts)
{
    memset(facts, 0, sizeof *facts);
    facts->id = n->id;
    strncpy(facts->tag, n->tag, sizeof facts->tag - 1);
    facts->period_ms = n->period_ms;
    facts->encoding = n->encoding;
    facts->flags = n->flags;
}

#endif /* CLARUS_PRON_NOTATIONS_H */
