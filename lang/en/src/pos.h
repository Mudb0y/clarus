/*
 * lang/en/src/pos.h -- English phrase-level POS tagger and unified homograph disambiguator.
 *
 * Pure C11, deterministic integer Viterbi decoding over the pack's closed-class table
 * (`table/func`) and Open English WordNet verb table (`table/verbs`), combined with English
 * morphological, orthographic, and clause-level syntactic cues (quirk-1985 chs. 2-18;
 * roach-2009 ch. 12). Degrades gracefully when `table/verbs` (or `d`) is absent so British
 * English and minimal packs never fail.
 */
#ifndef CLARUS_LANG_EN_POS_H
#define CLARUS_LANG_EN_POS_H

#include "en.h"
#include "phrase.h"
#include "word.h"

/* Coarse English syntactic POS tags (quirk-1985 chs. 2-16). */
typedef enum en_pos_tag {
    EN_POS_NOUN_SG = 0,     /* singular or mass noun                                         */
    EN_POS_NOUN_PL,         /* plural noun                                                   */
    EN_POS_PROPER_SG,       /* singular proper noun or spelled-out letter/initialism         */
    EN_POS_VERB_BASE,       /* base, non-3sg present, imperative, or bare-infinitive verb    */
    EN_POS_VERB_3SG,        /* 3rd-person singular present verb (-s/-es)                     */
    EN_POS_VERB_PAST,       /* simple past finite verb                                       */
    EN_POS_VERB_PART,       /* past participle (after have/be/passive)                       */
    EN_POS_VERB_ING,        /* present participle or gerund (-ing)                           */
    EN_POS_ADJ,             /* attributive or predicative adjective                          */
    EN_POS_ADV,             /* adverb (degree, manner, frequency, temporal, discourse)       */
    EN_POS_DET,             /* central or singular determiner (a, the, my, this, each, ...)  */
    EN_POS_QUANT_PL,        /* plural determiner or quantifier (these, those, many, all...)  */
    EN_POS_PREP,            /* preposition (excluding infinitival "to")                      */
    EN_POS_TO,              /* "to" (infinitive marker or preposition)                       */
    EN_POS_PART,            /* adverbial particle (up, down, out, away, aside, ...)          */
    EN_POS_PRON_SUBJ_SG,    /* 3sg subject pronoun (he, she, it, someone, that-subj, ...)    */
    EN_POS_PRON_SUBJ_PL,    /* non-3sg subject pronoun (I, we, you, they)                    */
    EN_POS_PRON_OBJ,        /* object or reflexive pronoun (me, him, them, us, myself, ...)  */
    EN_POS_AUX_BE,          /* forms of be and be-negatives (is, was, are, were, isn't...)   */
    EN_POS_AUX_HAVE,        /* forms of have and have-negatives (have, has, had, 've...)     */
    EN_POS_AUX_DO,          /* forms of do and do-negatives (do, does, did, don't, didn't)   */
    EN_POS_MODAL,           /* modal auxiliaries (will, can, cannot, must, won't, 'll...)    */
    EN_POS_CONJ_COORD,      /* coordinating conjunction (and, or, but, nor)                  */
    EN_POS_REL_SUB,         /* relative, wh-, or subordinating word (that, who, which, if)   */
    EN_POS_NUM,             /* cardinal or ordinal numeral (one, two, first, second, ...)    */
    EN_POS_NEG,             /* negator "not"                                                 */
    EN_POS_N
} en_pos_tag;

/* Input token descriptor for standalone phrase/sentence POS tagging. */
typedef struct en_pos_word {
    const uint8_t *s;       /* lowercase normalized letters (a-z and ')                      */
    uint32_t       n;       /* byte length of s                                              */
    uint8_t        cap;     /* non-zero if written with an initial capital letter            */
    uint8_t        letter;  /* non-zero if CLARUS_W_LETTER (spelled-out letter/initialism)   */
    uint8_t        pbreak;  /* non-zero if a phrase break (comma/semicolon) precedes word    */
    uint8_t        qmark;   /* non-zero if the enclosing phrase/sentence ends with '?'       */
} en_pos_word;

/* Human-readable name for a POS tag (for diagnostics and unit tests). */
const char *en_pos_tag_name(en_pos_tag tag);

/* True if `tag` is any verbal tag (base, 3sg, past, participle, or -ing). */
static inline bool en_pos_is_verb(uint8_t tag)
{
    return tag == EN_POS_VERB_BASE || tag == EN_POS_VERB_3SG || tag == EN_POS_VERB_PAST ||
           tag == EN_POS_VERB_PART || tag == EN_POS_VERB_ING;
}

/* True if `tag` is a finite or base main-verb tag (excluding -ing). */
static inline bool en_pos_is_main_verb(uint8_t tag)
{
    return tag == EN_POS_VERB_BASE || tag == EN_POS_VERB_3SG || tag == EN_POS_VERB_PAST ||
           tag == EN_POS_VERB_PART;
}

/* True if `tag` is a nominal tag (singular noun, plural noun, or singular proper noun). */
static inline bool en_pos_is_noun(uint8_t tag)
{
    return tag == EN_POS_NOUN_SG || tag == EN_POS_NOUN_PL || tag == EN_POS_PROPER_SG;
}

/* Tag `nw` words in `words[0..nw)` into `tags[0..nw)` using `d` (`table/func` and optional
   `table/verbs`; `d` may be NULL for pure orthographic/closed-class fallback).
   Bounded O(nw * EN_POS_N^2), pure integer arithmetic; its tables are on the scratch stack.
   Returns 0, CLARUS_E_ARG or CLARUS_E_NOMEM. */
int en_pos_tag_words(const clarus_langdata *d, const en_pos_word *words, uint32_t nw,
                     uint8_t *tags);

/* Tag phrase `phrase_idx` of stretch `u`, writing `u->phrase[phrase_idx].nword` tags (clamped
   to `cap`) into `tags`. Returns 0, CLARUS_E_ARG or CLARUS_E_NOMEM. */
int en_pos_tag_phrase(const clarus_front *fe, const clarus_stretch *u, uint32_t phrase_idx,
                      uint8_t *tags, uint32_t cap);

/* Unified homograph disambiguator (lang/en/src/homograph.c), replacing word.c's ad-hoc
   homograph() heuristics. Given `(fe, u, word)`, lowercase key `k[0..m)`, and initial-cap flag
   `cap`, selects the context-appropriate pronunciation into `*w` (applying `-s` inflection
   when resolved from a base form). Returns 1 if disambiguated, 0 to fall through to default. */
int en_homograph_resolve(const clarus_front *fe, const clarus_stretch *u, uint32_t word,
                         const uint8_t *k, size_t m, bool cap, en_wp *w);

/* Standalone homograph resolver over a pre-tokenized word array (for unit tests and tools).
   Selects the context-appropriate pronunciation for `words[target]` into `*w`.
   Returns 1 if disambiguated into `*w`, 0 to fall through to default lookup. */
int en_homograph_resolve_words(const clarus_langdata *d, const en_pos_word *words, uint32_t nw,
                               uint32_t target, en_wp *w);

#endif /* CLARUS_LANG_EN_POS_H */
