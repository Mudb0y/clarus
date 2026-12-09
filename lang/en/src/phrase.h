/*
 * lang/en/src/phrase.h -- internal declarations shared across English prosody and word modules.
 *
 * Complements en.h with pack lookups, code-table cache, and homograph context selection.
 */
#ifndef CLARUS_LANG_EN_PHRASE_H
#define CLARUS_LANG_EN_PHRASE_H

#include "accent.h"
#include "en.h"

/* The function-word table of the language's pack ("table/func", lang/enus/data/text-func.tsv) as
   accent.h's lookup: ctx is the clarus_langdata. The vowel is that of the word's full reading in the
   lexicon (en_full_reading). */
bool en_func_lookup_pack(const void *ctx, const uint8_t *s, size_t n, uint8_t *cls, uint16_t *attr,
                         uint8_t *vowel);

/* The class of a word the rules have settled (utt/utt.h CLARUS_WC_*), by the verb table of the
   language's pack ("table/verbs"); CLARUS_WC_NONE for every word of a pack that has none. en_phrase
   gives it to every word of the stretch (clarus_word.wclass). */
uint8_t en_word_class(const clarus_langdata *d, const en_pw *w);

/* Recompute settled word classifications/attributes for `en_sandhi` (arena-allocated, length u->nword). */
en_pw *en_pros_words(clarus_front *fe, clarus_stretch *u, int *rc);

/* Numeric IDs loaded from codes.tsv for symbolic prosodic categories; returns 0 or CLARUS_E_DATA. */
typedef struct en_codes {
    int32_t acc[EN_ACC_N], wtype[EN_WT_N], step[2], wemph[EN_WE_N], wbrk[EN_WB_N];
    int32_t ptype[EN_PT_N], pnuc[EN_PN_N], tone[2], bnd[2], pbrk[EN_PB_N];
} en_codes;
int en_pros_codes(const clarus_langdata *d, en_codes *c);

/* Retrieve the source letters and initial capitalization flag of `word` via `clarus_front_word_text`. */
int en_word_text(clarus_front *fe, const clarus_stretch *u, uint32_t word, const uint8_t **letters,
                 size_t *n, bool *cap);

/* ---- homograph context selector (called from word.c) ------------------------------------------ */

typedef enum en_hg {
    EN_HG_NONE = 0,     /* the context says nothing: the word's first reading                    */
    EN_HG_NOUN,         /* the noun or adjective reading                                         */
    EN_HG_VERB,         /* the verb reading (for `read`, the present)                            */
    EN_HG_PAST          /* `read` as a past form                                                 */
} en_hg;

/* Context-based noun/verb/participle disambiguation for voice-alternating homographs: article,
   possessive, adjective, or preposition selects noun; `to`, modal, subject pronoun, or sentence-initial
   before object pronoun/article selects verb; `have`/`has`/`had`/`was` selects past participle. */
en_hg en_homograph(const clarus_langdata *d, const uint8_t *prev, size_t np, const uint8_t *next,
                   size_t nn, bool first);

#endif /* CLARUS_LANG_EN_PHRASE_H */
