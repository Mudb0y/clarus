/* Shared English morphology records, compiled from lang/en/data/affixes.rules. */
#ifndef CLARUS_TEXT_AFFIX_H
#define CLARUS_TEXT_AFFIX_H

#include <stdint.h>

enum {
    EN_END_KEEP,     /* leave stem stress alone */
    EN_END_DEMOTE,   /* suffix carries primary stress */
    EN_END_PRE,      /* move primary stress to the final stem syllable */
    EN_END_HEAVY     /* as above, only if closed by at least two consonants */
};
enum { EN_PRE_PLAIN, EN_PRE_COMB, EN_PRE_COUNTER };
enum {
    EN_END_LITERAL, EN_END_PLURAL, EN_END_POSSESSIVE, EN_END_PAST, EN_END_TRAILING,
    EN_END_WOULD, EN_END_HAVE, EN_END_AM, EN_END_WILL
};

typedef struct en_affix {
    uint16_t offset;   /* spelling in en_affix_data, followed by NUL-terminated sounds */
    uint8_t length;    /* spelling bytes, also the relative offset of the US sound */
    uint8_t gb;        /* relative offset of GB override, zero to share US */
    uint8_t min_stem;  /* letters required in the rest of the word */
    uint8_t mode;      /* stress operation for this suffix or prefix */
    uint8_t kind;      /* literal sound or inflection action */
    uint8_t part;      /* start a separate syllabic part */
} en_affix;

extern const char en_affix_data[];
extern const en_affix en_endings[], en_prefixes[];
extern const uint16_t en_ending_count, en_clitic_count, en_prefix_count;

#endif
