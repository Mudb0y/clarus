/*
 * text/lex_int.h -- private to text/lex.c and text/lts.c (and their unit tests): the two
 * sections read as bytes, with no pack and no buffer in between.
 *
 * The functions of text/lex.h find a section in a language's pack and append to an clarus_buf; these
 * do the work and need neither, which is what lets a test hand them any byte string as a section.
 * Layouts: text/lexdata.h.
 */
#ifndef CLARUS_LEX_INT_H
#define CLARUS_LEX_INT_H

#include "base/base.h"
#include "pack/lex_prefix.h"
#include "text/lex.h"
#include "text/lexdata.h"

/* ---- "lexicon" ---------------------------------------------------------------------------------- */

typedef struct clarus_lx_view {
    const uint8_t *p;
    uint32_t       size;        /* bytes of the section that are its own                         */
    uint32_t       version, nblock;
    uint32_t       nword, nentry, max_word;
} clarus_lx_view;

/* Points into the section for literal records, or into the hit's
   own storage for a block of prefix-coded pronunciations. */
typedef struct clarus_lx_hit {
    const uint8_t *pron;
    uint32_t       plen;
    uint32_t       tag;
    uint8_t        expanded[3 * CLARUS_LX_PHONES];
} clarus_lx_hit;

/* Reads the header of sec[0..n): constant time. 0, CLARUS_E_ARG (NULL) or CLARUS_E_DATA. */
int clarus_lx_open(clarus_lx_view *v, const void *sec, size_t n);

/* The word's number of entries, and entry `which` in *hit if hit is not NULL and the word is
   there (which must then be below that number: CLARUS_E_ARG otherwise). 0 if the word is absent.
   CLARUS_E_DATA if a record on the way is damaged. Reads nothing outside the section. */
int clarus_lx_find(const clarus_lx_view *v, const uint8_t *word, size_t n, int which, clarus_lx_hit *hit);

/* Word number i in the section's order (0 <= i < nword), for tools and tests: its bytes and its
   number of entries. 0, CLARUS_E_ARG or CLARUS_E_DATA. */
int clarus_lx_word(const clarus_lx_view *v, uint32_t i, const uint8_t **word, uint32_t *n, uint32_t *nvar);

/* Reads the whole section: every record well formed, the words in strictly ascending order, the
   counts of the header true. Time proportional to the section. 0 or CLARUS_E_DATA. */
int clarus_lx_validate(const clarus_lx_view *v);

/* ---- "lts" -------------------------------------------------------------------------------------- */

typedef struct clarus_lt_view {
    const uint8_t *p;
    uint32_t       size;
    uint32_t       version;
    uint32_t       nset, nclass;
    uint32_t       sets, classes;   /* offsets (V1/V2)                                           */
    /* V3 statistical G2P + word-level stress header fields */
    uint8_t        g2p_schema, g2p_nchunks, g2p_d_emb, g2p_h1, g2p_h2, g2p_d_meta, g2p_vocab_ch;
    uint32_t       g2p_budget;
    uint32_t       g2p_off_vocab, g2p_off_scales, g2p_off_biases, g2p_off_weights;
    uint32_t       g2p_n_scales, g2p_n_biases, g2p_n_weights;
} clarus_lt_view;

/* Where a run's output goes, and who is told which rule applied. */
typedef struct clarus_lt_sink {
    /* Takes the output of one rule. 0, or a negative error, which ends the run. */
    int  (*emit)(void *ctx, const uint8_t *bytes, size_t n);
    /* If not NULL: told, before emit, that the rule standing `ordinal`-th (from 0) in the list of
       its first byte read letters[at..at+nmatch). */
    void (*rule)(void *ctx, size_t at, uint32_t nmatch, uint32_t ordinal);
    void *ctx;
} clarus_lt_sink;

/* Reads the header of sec[0..n): constant time. 0, CLARUS_E_ARG or CLARUS_E_DATA. */
int clarus_lt_open(clarus_lt_view *v, const void *sec, size_t n);

/* The default budget of rule set `set` for a word of n letters: n times the set's figure, at
   least 1 and at most CLARUS_LTS_BUDGET_CEIL. 0 if there is no such set. */
uint32_t clarus_lt_budget(const clarus_lt_view *v, uint32_t set, size_t n);

/* The number of the set of that name, or -1. */
int clarus_lt_set(const clarus_lt_view *v, const char *name);

/* The interpreter (text/lex.h, clarus_lts_run, says what it does). budget 0 selects the default.
   *info, if not NULL, is filled whatever the result. 0, CLARUS_E_LIMIT, CLARUS_E_DATA (no such set; a
   damaged rule met on the way), or what sink->emit answered. */
int clarus_lt_exec(const clarus_lt_view *v, uint32_t set, const uint8_t *letters, size_t n,
                uint32_t budget, const clarus_lt_sink *sink, clarus_lts_info *info);

/* Reads the whole section: every list ends, every rule is well formed and stands in the list of
   its match's first byte, every class named exists. 0 or CLARUS_E_DATA. */
int clarus_lt_validate(const clarus_lt_view *v);

/* ---- V3 statistical G2P + word-level stress (src/text/g2p.c) ------------------------------------ */

int      clarus_g2p_open(clarus_lt_view *v, const void *sec, size_t n);
int      clarus_g2p_validate(const clarus_lt_view *v);
uint32_t clarus_g2p_budget(const clarus_lt_view *v, size_t n);
int      clarus_g2p_exec(const clarus_lt_view *v, const uint8_t *letters, size_t n,
                         uint32_t budget, const clarus_lt_sink *sink, clarus_lts_info *info);

#endif /* CLARUS_LEX_INT_H */
