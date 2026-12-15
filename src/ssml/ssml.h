/*
 * ssml/ssml.h -- stateless SSML-to-annotation text converter.
 *
 * Converts an SSML document into plain text interspersed with engine inline annotations so
 * downstream stages need no XML/SSML awareness. Maintains no inter-document state and no mutable
 * globals, making concurrent calls across threads safe.
 *
 * Invoked by the ECI filter layer on the caller thread (eciGetFilteredText, and eciAddText when
 * a filter is active or autoload detects XML/SSML). Language capabilities and per-language IPA
 * mapping tables (lang/<tag>/data/ssml-ipa.tsv -> "table/ipa") are provided by clarus_ssml_env.
 *
 * Layer 4. Pure function.
 */
#ifndef CLARUS_SSML_H
#define CLARUS_SSML_H

#include "base/arena.h"
#include "base/base.h"

/* Instance context supplied by caller to the SSML converter. */
typedef struct clarus_ssml_env {
    uint32_t        base_language;      /* the instance's language word                           */
    int             base_voice;         /* the preset the instance's voice was last copied from   */
    int             base_volume;        /* voice 0's volume, engine units                         */
    const uint32_t *languages;          /* the languages the build has, for xml:lang ...          */
    int             nlanguages;
    void           *ctx;                /* handed back to the two functions below                 */
    /* per-language SSML feature bitmask (clarus_pk_lang.ssml_features) */
    uint8_t       (*features)(void *ctx, uint32_t language);
    /*
     * Longest-prefix match in a language's UTF-8 IPA-to-phoneme lookup table ("table/ipa").
     * Returns matched byte length of s[0..n) and points *sym and *symlen at target notation
     * (*symlen may be 0 to drop a symbol), or 0 if no entry matches. NULL or missing
     * CLARUS_SSML_PHONEME disables IPA conversion for that language.
     */
    size_t        (*ipa)(void *ctx, uint32_t language, const uint8_t *s, size_t n,
                         const uint8_t **sym, size_t *symlen);
    /* false: a speak element must say version="1.0" and xml:lang, as the ECI reader requires.
       true (the library API): either may be missing, and the version may be 1.0 or 1.1; a speak
       element without xml:lang is in the base language. */
    bool            lenient;
} clarus_ssml_env;

/* Bits of clarus_pk_lang.ssml_features. */
enum {
    CLARUS_SSML_SAYAS    = 1u << 0,    /* bracketed say-as readers exist in the language             */
    CLARUS_SSML_PHONEME  = 1u << 1,    /* language pack contains "table/ipa"                         */
    CLARUS_SSML_EMPHASIS = 1u << 2,
    CLARUS_SSML_PITCH    = 1u << 3,    /* prosody pitch/range and language-switch re-application     */
    CLARUS_SSML_RATE     = 1u << 4     /* prosody rate and language-switch re-application            */
};

/*
 * Reads one document, doc[0..n) in UTF-8, and appends the annotated text, in UTF-8, to *out.
 * A document the reader cannot honour yields the empty string (out->len is left as it was) and
 * the function still returns 0: that is its way of refusing. The caller's document is never
 * written to. Nesting is bounded; a document nested deeper than the bound is one the reader
 * cannot honour. Returns 0 or CLARUS_E_NOMEM.
 */
int clarus_ssml_convert(const clarus_ssml_env *env, const uint8_t *doc, size_t n, clarus_buf *out);

/* Autoload detection heuristic for eciAddText: true if input contains "<?xml" or "<speak". */
bool clarus_ssml_looks_like_document(const uint8_t *s, size_t n);

#endif /* CLARUS_SSML_H */
