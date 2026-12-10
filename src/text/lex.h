/*
 * text/lex.h -- run-time for a compiled pronouncing lexicon and compiled letter-to-sound rules.
 *
 * Machinery of the project's own design, with no language content: a language's word list and its
 * letter-to-sound rules are data in lang/<tag>/data (from open data and hand-written rules, with
 * the provenance header saying which), compiled by clarus-datac into the pack sections "lexicon" and
 * "lts". A language's code calls these from its word-level analysis (S4).
 *
 * Data provenance policy: lexicon entries come from open data or published sources, never from
 * synthesizer output. The tooling enforces this via four checks: datasets derived from open data
 * are deterministically rebuilt from pinned sources (`make rederive-check`); authored entries
 * carry a `cite:` attribution; `tools/dev/check-lexline.sh` validates authored lexicon lines;
 * and evaluation measures how much agreement authored entries add over rules alone.
 *
 * Every function here is a pure function of the language's data and its arguments: no state, no
 * allocation but what it appends to the caller's buffer, safe from any number of threads at once.
 * A section that is damaged is answered with CLARUS_E_DATA; no byte string, as a word or as a
 * section, makes these functions fault or run on (text/lexdata.h has the layouts).
 *
 * Layer 4 (also owns the binary layouts of the "lexicon" and "lts" sections and their datac
 * compilers).
 */
#ifndef CLARUS_LEX_H
#define CLARUS_LEX_H

#include "base/arena.h"
#include "base/base.h"
#include "lang/langdata.h"

/* ---- the lexicon -------------------------------------------------------------------------------- */

/*
 * Looks word[0..n) up (bytes of the language's alphabet, exactly as given: the caller folds case).
 * A word may have several entries (homographs, variants); `which` selects one, counting from 0.
 * Entries stand in the order the data files gave them, the files in the order the build names
 * them. On a hit appends the pronunciation, in the notation of text/pron.h without the enclosing
 * backquote-bracket, to *out, and the entry's tag (a small number the language defines: part of
 * speech, dialect variant; 0 where the data file gave none) to *tag if not NULL.
 * Returns the number of entries the word has (0: not in the lexicon, or the language has no
 * lexicon; nothing appended), or CLARUS_E_ARG (which is negative, or not below the number of entries
 * of a word that is there), CLARUS_E_DATA, CLARUS_E_NOMEM. Nothing is appended on an error.
 */
int clarus_lex_lookup(const clarus_langdata *L, const uint8_t *word, size_t n, int which,
                   clarus_buf *out, int *tag);

/* True if the lexicon holds the word at all (for compound division and letter-or-word decisions). */
bool clarus_lex_has(const clarus_langdata *L, const uint8_t *word, size_t n);

/* The number of distinct words in the language's lexicon: 0 if its pack has none, CLARUS_E_DATA if
   the section is not a lexicon this library reads. What a language's `open` asks, once. */
int clarus_lex_words(const clarus_langdata *L);

/* ---- letter-to-sound ---------------------------------------------------------------------------- */

/*
 * Letter-to-sound: converts letters[0..n) (small letters of the language's alphabet) to phonemes
 * by the language's compiled rules and appends them to *out as phoneme symbols with no syllable
 * boundaries and no stress (those are the language's next steps). `ruleset` selects one of the
 * rule sets the language compiled (0 is the default; others might serve names or a dialect).
 *
 * What a rule set does. A rule is  LEFT [MATCH] RIGHT -> OUTPUT:  MATCH is one or more bytes,
 * OUTPUT any bytes, and each context a sequence of items, an item being one byte, or one member
 * of a class of bytes (the edge of the word is a symbol too and may be a member), taken once,
 * at most once, or any number of times. The word is read from its first byte. At each place the
 * rules whose MATCH begins with the byte there are tried in the order the data files gave them,
 * and the first one applies whose MATCH stands at that place, whose LEFT context can be read
 * leftwards from just before the match, and whose RIGHT context rightwards from just after it.
 * A context reads the word as it was given, never what earlier rules wrote, and need not reach
 * the word's edge unless it says so; beyond the edge there is nothing, and nothing matches it.
 * The rule's OUTPUT is appended and reading goes on after the match. A byte for which no rule
 * applies is passed over with nothing written (clarus_lts_info.unread counts them). The rules know
 * nothing of letters and phonemes: a rule set may as well rewrite phonemes, and a language
 * chains two sets by calling twice.
 *
 * The interpreter is bounded: it performs at most `budget` rule steps (0 selects a default
 * proportional to n) and returns CLARUS_E_LIMIT beyond that, so it terminates on every input. A
 * step is a place visited, a rule tried, or a symbol read by a context; each costs a bounded
 * amount of work, so a run costs time proportional to its budget at most. The default budget is
 * n times a figure the rule set carries, never more than CLARUS_LTS_BUDGET_CEIL, and is enough for
 * every word of at most 64 letters whatever the rules and the letters are; a longer word can be
 * refused under it, if its rules' contexts range far, and the language then does what it does
 * with a word it cannot read.
 * 0, CLARUS_E_LIMIT, CLARUS_E_DATA (no such rule set, or a damaged one), CLARUS_E_ARG, CLARUS_E_NOMEM.
 * On any error *out is what it was.
 */
int clarus_lts_run(const clarus_langdata *L, int ruleset, const uint8_t *letters, size_t n,
                uint32_t budget, clarus_buf *out);

#define CLARUS_LTS_BUDGET_CEIL 100000000u

/* What a run cost and what it left unread. */
typedef struct clarus_lts_info {
    uint32_t steps;         /* steps taken: never more than the budget in force                  */
    uint32_t applied;       /* rules applied                                                     */
    uint32_t unread;        /* bytes of the word no rule applied to                              */
} clarus_lts_info;

/* clarus_lts_run, and tells *info (if not NULL), also when it fails. */
int clarus_lts_run_info(const clarus_langdata *L, int ruleset, const uint8_t *letters, size_t n,
                     uint32_t budget, clarus_buf *out, clarus_lts_info *info);

/* clarus_lts_run, and where each place's output stands: at[0..n] (n + 1 entries) are offsets into
   *out, what the rule that read letters[i] wrote being out->p[at[i] .. at[i + 1]) where letters[i]
   began a match. A byte inside a longer match, or one no rule read, wrote nothing and has the
   offset of what follows it; at[n] is the end. On an error *out is what it was and at[] is not
   meaningful. */
int clarus_lts_run_at(const clarus_langdata *L, int ruleset, const uint8_t *letters, size_t n,
                   uint32_t budget, clarus_buf *out, size_t *at);

/* The number of rule sets the language compiled: 0 if its pack has no rules, CLARUS_E_DATA if the
   section is not one this library reads. */
int clarus_lts_rulesets(const clarus_langdata *L);

/* The number of the rule set the data files call `name`, for clarus_lts_run; CLARUS_E_DATA if there is
   none of that name. */
int clarus_lts_ruleset(const clarus_langdata *L, const char *name);

/* True if the language's "lts" section carries a statistical G2P + word-level stress model (V3)
   rather than legacy single-letter rewrite rules. */
bool clarus_lts_is_g2p(const clarus_langdata *L);

#endif /* CLARUS_LEX_H */
