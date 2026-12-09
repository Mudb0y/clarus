/* lang/en/src/homograph.c -- grammatical context disambiguation for English noun/verb homographs.
   Contract: phrase.h. Inspects the preceding word (or following word at sentence start) based on
   English syntax (quirk-1985 chs. 3, 5, 9) and returns noun, verb, or past-participle selection
   without hardcoding word-specific choices. */
#include <string.h>

#include "phrase.h"

static bool is(const uint8_t *s, size_t n, const char *w)
{
    return strlen(w) == n && memcmp(s, w, n) == 0;
}

en_hg en_homograph(const clarus_langdata *d, const uint8_t *prev, size_t np, const uint8_t *next,
                   size_t nn, bool first)
{
    uint8_t pc = EN_C_CONTENT, nc = EN_C_CONTENT;
    uint16_t pa = 0, na = 0;
    bool pk = np != 0 && en_func_lookup_pack(d, prev, np, &pc, &pa, NULL);
    bool nk = nn != 0 && en_func_lookup_pack(d, next, nn, &nc, &na, NULL);

    if (np != 0) {
        /* the perfect (have) and the passive (be) take the past participle (quirk-1985 ch. 3) */
        if (pk && (pc == EN_C_HAVE || pc == EN_C_BE_SG || pc == EN_C_BE))
            return EN_HG_PAST;
        if (is(prev, np, "to") /* the infinitive marker */ || (pk && (pc == EN_C_MODAL || pc == EN_C_PRO_SUBJ)))
            return EN_HG_VERB;
        if (pk && (pc == EN_C_ART || pc == EN_C_POSS || pc == EN_C_PREP || pc == EN_C_PREP_LONG ||
                   pc == EN_C_DEM || pc == EN_C_QUANT))
            return EN_HG_NOUN;
        if (!pk)                    /* a content word before: an adjective, as far as text shows */
            return EN_HG_NOUN;
        return EN_HG_NONE;
    }
    if (first && nk && (nc == EN_C_PRO_IT || nc == EN_C_PRO_OBJ || nc == EN_C_HER || nc == EN_C_ART ||
                        nc == EN_C_POSS || nc == EN_C_DEM))
        return EN_HG_VERB;          /* an imperative before its object */
    if (first && nk && (nc == EN_C_BE_SG || nc == EN_C_BE))
        return EN_HG_NOUN;          /* a subject before its verb */
    return EN_HG_NONE;
}
