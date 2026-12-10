/* lang/en/src/homograph.c -- grammatical context disambiguation for English noun/verb homographs.
   Contract: phrase.h. Inspects the preceding word (and following word / closed-class cues) based
   on English syntax (quirk-1985 chs. 3, 5, 9) and returns noun, verb, or past-participle
   selection without hardcoding word-specific choices. */
#include <string.h>

#include "phrase.h"

static bool is(const uint8_t *s, size_t n, const char *w)
{
    return strlen(w) == n && memcmp(s, w, n) == 0;
}

static bool ends_with(const uint8_t *s, size_t n, const char *suf)
{
    size_t k = strlen(suf);

    return n >= k && memcmp(s + n - k, suf, k) == 0;
}

static bool in_list(const uint8_t *s, size_t n, const char *const *list)
{
    for (size_t i = 0; list[i] != NULL; i++)
        if (is(s, n, list[i]))
            return true;
    return false;
}

static bool is_finite_verb(bool k, uint8_t c)
{
    return k && (c == EN_C_BE_SG || c == EN_C_BE || c == EN_C_MODAL || c == EN_C_HAVE || c == EN_C_DO);
}

static bool is_obj_det(bool k, uint8_t c)
{
    return k && (c == EN_C_PRO_OBJ || c == EN_C_REFL || c == EN_C_PRO_IT || c == EN_C_HER ||
                 c == EN_C_ART || c == EN_C_POSS || c == EN_C_DEM);
}

static bool is_plural_noun(const uint8_t *s, size_t n)
{
    static const char *const irreg[] = { "people", "children", "men", "women", "police", NULL };
    static const char *const excl[] = { "news", "always", "perhaps", "yes", NULL };
    static const char *const bad_suf[] = { "ss", "us", "is", "as", "os", NULL };

    if (in_list(s, n, irreg))
        return true;
    if (n < 2 || s[n - 1] != 's' || in_list(s, n, excl))
        return false;
    for (size_t i = 0; bad_suf[i] != NULL; i++)
        if (ends_with(s, n, bad_suf[i]))
            return false;
    return true;
}

static en_hg homograph_contraction(const uint8_t *prev, size_t np)
{
    static const char *const be_have_nt[] = {
        "isn't", "aren't", "wasn't", "weren't", "haven't", "hasn't", "hadn't", NULL
    };
    static const char *const s_contr[] = {
        "he's", "she's", "it's", "who's", "what's", "that's", "there's",
        "where's", "when's", "how's", NULL
    };

    if (is(prev, np, "let's"))
        return EN_HG_VERB;
    if (ends_with(prev, np, "n't"))
        return in_list(prev, np, be_have_nt) ? EN_HG_PAST : EN_HG_VERB;
    if (ends_with(prev, np, "'ll") || ends_with(prev, np, "'d"))
        return EN_HG_VERB;
    if (ends_with(prev, np, "'ve") || ends_with(prev, np, "'m") || ends_with(prev, np, "'re") ||
        in_list(prev, np, s_contr))
        return EN_HG_PAST;
    return EN_HG_NOUN;
}

static en_hg homograph_content(const uint8_t *prev, size_t np, const uint8_t *next, size_t nn,
                               bool nk, uint8_t nc)
{
    static const char *const preverb[] = {
        "always", "never", "often", "seldom", "usually", "rarely", "sometimes", "frequently",
        "already", "please", NULL
    };

    if (memchr(prev, '\'', np) != NULL)
        return homograph_contraction(prev, np);
    if (is_finite_verb(nk, nc) || is(next, nn, "of"))
        return EN_HG_NOUN;
    if (is_plural_noun(prev, np) || in_list(prev, np, preverb))
        return EN_HG_VERB;
    if (nn == 0)
        return EN_HG_NOUN;
    if (nk && (nc == EN_C_PRO_OBJ || nc == EN_C_PRO_IT || nc == EN_C_REFL || nc == EN_C_PARTICLE))
        return EN_HG_VERB;
    return EN_HG_NOUN;
}

static en_hg homograph_func(const uint8_t *prev, size_t np, uint8_t pc, const uint8_t *next,
                            size_t nn, bool nk, uint8_t nc)
{
    static const char *const plural_quant[] = {
        "all", "both", "many", "few", "several", "most", "some", "none", NULL
    };
    static const char *const past_light[] = {
        "get", "gets", "getting", "got", "gotten",
        "feel", "feels", "felt", "feeling",
        "seem", "seems", "seemed", "seeming",
        "look", "looks", "looked", "looking",
        "appear", "appears", "appeared", "appearing",
        "become", "becomes", "became", "becoming",
        "remain", "remains", "remained", "remaining",
        "stay", "stays", "stayed", "staying", NULL
    };

    if (pc == EN_C_HAVE || pc == EN_C_BE_SG || pc == EN_C_BE)
        return EN_HG_PAST;
    if (is(prev, np, "to") || is(prev, np, "who") || pc == EN_C_MODAL || pc == EN_C_DO ||
        pc == EN_C_PRO_SUBJ)
        return EN_HG_VERB;
    if (pc == EN_C_PRO_IT)
        return EN_HG_PAST;
    if (pc == EN_C_QUANT) {
        if (nn == 0 || is_finite_verb(nk, nc) || is(next, nn, "of") || !in_list(prev, np, plural_quant))
            return EN_HG_NOUN;
        return EN_HG_VERB;
    }
    if (pc == EN_C_NOT) {
        if (nn != 0 && (is_obj_det(nk, nc) ||
                        (nk && (nc == EN_C_PARTICLE || nc == EN_C_PREP || nc == EN_C_PREP_LONG) &&
                         !is(next, nn, "of"))))
            return EN_HG_VERB;
        return EN_HG_NOUN;
    }
    if (pc == EN_C_LIGHT)
        return in_list(prev, np, past_light) ? EN_HG_PAST : EN_HG_NOUN;
    if (pc == EN_C_ART || pc == EN_C_POSS || pc == EN_C_HER || pc == EN_C_PREP ||
        pc == EN_C_PREP_LONG || pc == EN_C_DEM || is(prev, np, "whose"))
        return EN_HG_NOUN;
    if (nk && (nc == EN_C_PRO_OBJ || nc == EN_C_PRO_IT || nc == EN_C_HER ||
               nc == EN_C_REFL || nc == EN_C_PARTICLE) &&
        (pc == EN_C_COORD || pc == EN_C_THAT))
        return EN_HG_VERB;
    if (nn == 0 || is_finite_verb(nk, nc) || is(next, nn, "of"))
        return EN_HG_NOUN;
    return EN_HG_NONE;
}

en_hg en_homograph(const clarus_langdata *d, const uint8_t *prev, size_t np, const uint8_t *next,
                   size_t nn, bool first)
{
    uint8_t pc = EN_C_CONTENT, nc = EN_C_CONTENT;
    uint16_t pa = 0, na = 0;
    bool pk = np != 0 && en_func_lookup_pack(d, prev, np, &pc, &pa, NULL);
    bool nk = nn != 0 && en_func_lookup_pack(d, next, nn, &nc, &na, NULL);

    if (np != 0) {
        if (pk && pc != EN_C_CONTENT)
            return homograph_func(prev, np, pc, next, nn, nk, nc);
        return homograph_content(prev, np, next, nn, nk, nc);
    }
    if (first && nk) {
        if (nc == EN_C_PRO_IT || nc == EN_C_PRO_OBJ || nc == EN_C_HER || nc == EN_C_REFL ||
            nc == EN_C_ART || nc == EN_C_POSS || nc == EN_C_DEM || nc == EN_C_PARTICLE)
            return EN_HG_VERB;          /* an imperative before its object or particle */
        if (is_finite_verb(nk, nc) || is(next, nn, "of"))
            return EN_HG_NOUN;          /* a subject before its verb or "of" complement */
    }
    return EN_HG_NONE;
}
