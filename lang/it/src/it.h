/*
 * lang/it/src/it.h -- internal interface for the Italian text-analysis modules (itit).
 *
 * Organized across:
 *   reader.c   sentence boundaries, token segmentation, elision, and symbol names
 *   word.c     grapheme-to-phoneme conversion, syllabification, and lexical stress
 *   phrase.c   word accent levels, intonational phrases, and weak-word reduction
 *   num.c      cardinals, grouping marks, decimal comma, ordinals, times, dates, and currency
 *   abbrev.c   Roman numerals, email addresses, and CLDR day abbreviations
 *   spell.c    phonotactic acronym pronounceability and letter-by-letter spelling
 *   conv_tab.c / conv_tree.c  suffix stress/voicing tables and stressed mid-vowel decision trees
 */
#ifndef CLARUS_LANG_IT_H
#define CLARUS_LANG_IT_H

#include "base/arena.h"
#include "base/base.h"
#include "text/front.h"
#include "text/pron.h"

/* Readiness: each part says whether it is written and has the data it reads: 0 or CLARUS_E_DATA. */
int it_reader_ready(const clarus_langdata *d);
int it_words_ready(const clarus_langdata *d);
int it_num_ready(const clarus_langdata *d);
int it_pros_ready(const clarus_langdata *d);

/* num.c: offered a token, reads it as a number (1), or passes (0). */
int it_try_number(clarus_front *fe, const clarus_tok *tok, bool look);

/* reader.c: the spoken name of a mark or symbol from lang/itit/data/text-sym.tsv (the CLDR's name), appended
   to *out: 1, or 0 if the table has no name for it, or an error. */
int it_sym_name(const clarus_langdata *d, uint8_t ch, clarus_buf *out);

/* abbrev.c: offered a token's core, reads it as a Roman numeral or an address (1), or passes (0). */
int it_try_abbrev(clarus_front *fe, const clarus_tok *tok);

/* spell.c: letters said by name, and which tokens of letters are spelled. */
int  it_letters_ready(const clarus_langdata *d);
int  it_letter_name(const clarus_langdata *d, uint8_t c, clarus_buf *out);       /* 1 and the name appended, 0 for no name  */
int  it_spell(clarus_front *fe, const uint8_t *s, size_t n);
bool it_pronounceable(const uint8_t *s, size_t n);
bool it_spelled_token(const clarus_langdata *d, const uint8_t *plain, size_t n, bool upper);

/* word.c: a letter of Windows-1252 as its plain small letter (a to z), 0 if it is none; and the word's text. */
uint8_t it_base_letter(uint8_t c);

/* num.c: the words of a whole number (as the reader says it: text, one space between the words). */
int it_number_text(const clarus_langdata *d, uint64_t v, clarus_buf *out);
int it_ordinal_text(const clarus_langdata *d, uint64_t v, bool feminine, clarus_buf *out);

/* The `ready` hook: CLARUS_E_DATA if the pack is not a pack of a language of family 5, else the first
   part that is not ready. */
int it_ready(const clarus_langdata *d);

/* The hooks of clarus_front_ops, one function each. */
int it_sentence_end(clarus_front *fe, const clarus_tok *tok, const clarus_tok *next);
int it_expand(clarus_front *fe, const clarus_tok *tok);
int it_pronounce(clarus_front *fe, clarus_stretch *u, uint32_t word, const uint8_t *letters, size_t n,
                 const clarus_pron *given);
int it_phrase(clarus_front *fe, clarus_stretch *u);
int it_sandhi(clarus_front *fe, clarus_stretch *u);
int it_char_name(clarus_front *fe, uint8_t ch, int mode, clarus_buf *out);

/* Ordered suffix-matching rule tables (conv_tab.c), terminated by a NULL pattern. */
typedef struct it_rule {
    const char *pat;                    /* a suffix of the key                                            */
    uint8_t     label;                  /* what the rule decides                                          */
} it_rule;
extern const it_rule it_tab_stress[];   /* key: the letters of the word; label: the stressed syllable counted from the end */
/* Binary orthographic decision trees (conv_tree.c) for stressed e/o height; leaf has yes < 0 and label in s[0]. */
typedef struct it_node {
    char    kind;
    uint8_t n;                          /* the length of s                                                */
    char    s[5];
    int16_t yes, no;
} it_node;
extern const it_node it_tree_e[];       /* label 'E' or 'e' */
extern const it_node it_tree_o[];       /* label 'c' or 'o' */
extern const it_rule it_tab_z[];        /* key: the letters from a z to the end of the word, a rule's pattern a prefix of it; label 'T' or 'D' */

/* ---- word.c: the reading of one word ------------------------------------------------------------ */

/* Pronounces letters[0..n) (lowercase Windows-1252 and apostrophes) in report format (e.g. ".1ka.0za");
   returns CLARUS_E_DATA if no vowel exists. `off` is a bitmask disabling optional rule groups. */
int it_word_pron(const uint8_t *letters, size_t n, unsigned off, clarus_buf *out);
#define IT_W_FUNC (1u << 16)            /* in `off`: the word is a word of a closed class (it_function_word) */

/* Is letters[0..n) (small letters) a word of the closed-class table (lang/itit/data/text-func.tsv)? The part
   after the last apostrophe is looked up. phrase.c. */
bool it_function_word(const clarus_langdata *d, const uint8_t *letters, size_t n);

/* Optional bitmask disabling phrase-level word-reduction rules in it_phrase (zero in normal builds). */
extern unsigned it_phrase_off;
#define IT_P_POSS_REDUCED (1u << 8)     /* a possessive in the middle of a phrase is reduced                  */
#define IT_P_DEM_REDUCED  (1u << 9)     /* a demonstrative in the middle of a phrase is reduced               */
#define IT_P_INTERR_REDUCED (1u << 10)  /* an interrogative in the middle of a phrase is reduced               */
#define IT_P_AUX_REDUCED  (1u << 11)    /* a form of an auxiliary in the middle of a phrase is reduced          */

/* Extended pronunciation entry point also returning normalized letters and syllable-stress metadata. */
typedef struct it_word_info {
    int     nl, cs, nsyl, stressed, pre_syl, written_accent;
    uint8_t L[96];
    uint8_t lpos[64];
} it_word_info;
int it_word_pron_ex(const uint8_t *letters, size_t n, unsigned off, clarus_buf *out, it_word_info *info);

#endif /* CLARUS_LANG_IT_H */
