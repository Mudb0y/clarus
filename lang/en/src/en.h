/*
 * lang/en/src/en.h -- shared English text-analysis interface for lang/enus and lang/engb.
 *
 * Dialect modules pull in this directory by naming it in the .shared list of their module.zon and
 * wire the hooks declared below into clarus_front_ops (text/front.h).
 */
#ifndef CLARUS_LANG_EN_H
#define CLARUS_LANG_EN_H

#include "base/arena.h"
#include "base/base.h"
#include "text/front.h"
#include "text/pron.h"

/* Which English is speaking: asked of the language's data, never of a global. */
typedef enum en_dialect { EN_US = 0, EN_GB = 1 } en_dialect;

static inline en_dialect en_dialect_of(const clarus_front *fe)
{
    const clarus_langdata *d = clarus_front_data(fe);
    return (d != NULL && d->inv.facts != NULL && (d->inv.facts->id & 0xFFu) == 1u) ? EN_GB : EN_US;
}

/* ---- readiness -------------------------------------------------------------------------------- */

/* Per-component readiness checks (0 if ready, CLARUS_E_DATA if required tables are missing). */
int en_reader_ready(const clarus_langdata *d);
int en_num_ready(const clarus_langdata *d);
int en_abbr_ready(const clarus_langdata *d);
int en_words_ready(const clarus_langdata *d);
int en_pros_ready(const clarus_langdata *d);

/* The `ready` hook of both Englishes: returns the first non-zero readiness status. */
static inline int en_ready(const clarus_langdata *d)
{
    int rc;

    if ((rc = en_reader_ready(d)) != 0) return rc;
    if ((rc = en_num_ready(d)) != 0) return rc;
    if ((rc = en_abbr_ready(d)) != 0) return rc;
    if ((rc = en_words_ready(d)) != 0) return rc;
    return en_pros_ready(d);
}

/* ---- the eight hooks of clarus_front_ops, one function each -------------------------------------- */

/* Sentence boundary test after `tok`: CLARUS_SE_NO, CLARUS_SE_YES, or CLARUS_SE_WAIT (reader.c). */
int en_sentence_end(clarus_front *fe, const clarus_tok *tok, const clarus_tok *next);

/* Expand one token into words, breaks, and phrase boundaries (reader.c). */
int en_expand(clarus_front *fe, const clarus_tok *tok);

/* Language-specific fallbacks during main dictionary lookup; 1 if emitted, 0 to pass (abbrev.c). */
int en_main_fallback(clarus_front *fe, const clarus_tok *tok);

/* Assign word accent classes/levels and phrase types/tones/breaks via codes.tsv (phrase.c). */
int en_phrase(clarus_front *fe, clarus_stretch *u);

/* Word grapheme-to-phoneme conversion, syllabification, and stress assignment (word.c). */
int en_pronounce(clarus_front *fe, clarus_stretch *u, uint32_t word,
                 const uint8_t *letters, size_t n, const clarus_pron *given);

/* Across-word phonological sandhi and weak-form reduction (phrase.c). */
int en_sandhi(clarus_front *fe, clarus_stretch *u);

/* Emit the spoken name of character `ch` in text mode 1..3 (abbrev.c). */
int en_char_name(clarus_front *fe, uint8_t ch, int mode, clarus_buf *out);

/* Read bracketed say-as annotations (num.c). */
int en_say_as(clarus_front *fe, int kind, const uint8_t *txt, size_t n);

/* ---- what en_expand offers a token to ---------------------------------------------------------- */

/* Each returns 1 if it handled the token, 0 to pass, or a negative error. */

/* Numbers, dates, times, currency, and measures (num.c). */
int en_try_number(clarus_front *fe, const clarus_tok *tok);

/* Abbreviations, uppercase/letter tokens, symbols, and addresses (abbrev.c). */
int en_try_abbrev(clarus_front *fe, const clarus_tok *tok);

/* Trailing-stop sentence-break behavior for abbreviation expansions: EN_STOP_NONE (not an
   abbreviation), EN_STOP_NAME (preceding a proper name), or EN_STOP_PLAIN (abbrev.c). */
enum { EN_STOP_NONE = 0, EN_STOP_NAME = 1, EN_STOP_PLAIN = 2 };
int en_abbr_stop_class(clarus_front *fe, const clarus_tok *tok);

#endif /* CLARUS_LANG_EN_H */
