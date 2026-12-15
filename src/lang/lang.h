/*
 * lang/lang.h -- what a language is to the engine.
 *
 * A language is one directory, lang/<tag>/, behind this one interface:
 *
 *   code   its text analysis (lang/<tag>/src): sentence ends, normalisation, words, pronunciation,
 *          syllables, stress, phrasing, accent, phrase-level sound changes. Hand-written from the
 *          language's text specification and from open data. It implements clarus_lang_ops: items in
 *          (utt/ctl.h), one clarus_stretch out (utt/utt.h) per stretch of speech.
 *   data   everything else (lang/<tag>/data), compiled into the language's pack: facts, alphabet,
 *          inventory, voices, and the fitted models from which the shared stages (model/) produce
 *          segments, durations, pitch targets and parameter targets.
 *
 * A language never produces a duration, a pitch or a parameter value, and cannot reach the frame
 * generator, the synthesiser or the session. It does not see the voice either: a voice setting in
 * the text is a control item it attaches to the next word and passes on, and where the effect of
 * one depends on the voice in force (a head-size setting makes a pause only if it changes the head
 * size) the language records what would happen and the engine driver, which holds the voice,
 * settles it (utt/ctl.h CLARUS_C_HEAD). If a language turns out to need a say in the
 * acoustics that data cannot express, the place for it is a new feature computed from the stretch
 * (model/feat.h), not a hook into the stages.
 *
 * Adding a language therefore means: write lang/<tag>/src and the authored part of
 * lang/<tag>/data, run the fitting pipeline for the measured part, and give the directory a
 * module.zon, whose presence is what puts the language in the build. No file outside lang/<tag>
 * changes.
 *
 * Layer 3.
 */
#ifndef CLARUS_LANG_H
#define CLARUS_LANG_H

#include "base/arena.h"
#include "base/base.h"
#include "lang/langdata.h"
#include "utt/ctl.h"
#include "utt/utt.h"

#define CLARUS_LANG_ABI 1u

typedef struct clarus_lang clarus_lang;
typedef struct clarus_lang_state clarus_lang_state;   /* per engine, per language in use; the language's own */

/* What the engine offers a language while it works. */
typedef struct clarus_lang_env {
    void *ctx;
    /* The caller's dictionary set in force for this language: looks key[0..n) up in `volume`
       (0 main, 1 root, 2 abbreviation), exactly and case-sensitively. On a hit appends the
       translation to *out and returns 1; 0 on a miss or when no set is in force; negative error.
       Both the key and the translation are bytes of the language's own alphabet: a set holds the
       caller's encoding (text/dict.h), and the engine, which implements this function, converts
       on the way in and out (text/input.h, clarus_recode_out and clarus_recode_in). The set looked in
       is the one in force at the moment of the call (clarus_core_set_dict). The carried
       dictionary is the language's own data and is not reached through this. */
    int  (*dict)(void *ctx, int volume, const uint8_t *key, size_t n, clarus_buf *out);
    /* True once a cancel has been requested. To be polled at least once per word; a language that
       sees true returns CLARUS_E_CANCELLED promptly. */
    bool (*cancelled)(void *ctx);
} clarus_lang_env;

/* Reading settings at unit start (updated mid-unit by control items). Defaults come from
   CLARUS_DEF_* in utt/ctl.h. */
typedef struct clarus_text_state {
    uint8_t text_mode;          /* 0 normal, 1 spell, 2 spell with punctuation, 3 radio alphabet    */
    uint8_t number_mode;        /* 1: four-digit numbers as years                                   */
    uint8_t abbreviations;      /* 1: the abbreviation dictionary is on                             */
    uint8_t phrase_prediction;
    uint8_t builtin_dict;       /* 1: the carried dictionary and its fallbacks are consulted        */
    uint8_t pause_mode;         /* 0, 1, 2 (closing pause control)                                  */
    uint8_t romaniser;
    uint8_t clarity;            /* 0 normal, 1 crisp consonants, 2 full clarity (parameter 35)      */
} clarus_text_state;

typedef struct clarus_unit_in {
    const clarus_item *item;       /* everything not yet consumed, in order                            */
    size_t          nitem;
    const uint8_t  *text;       /* the buffer the text items' (off, len) point into                 */
    size_t          first_byte; /* bytes of item[0] already consumed by earlier units               */
    bool            complete;   /* the caller has committed: take everything that is left           */
    clarus_text_state  ts;
    uint32_t        utt;        /* numbers to stamp the stretch with                                */
    uint32_t        index;
} clarus_unit_in;

typedef struct clarus_unit_out {
    clarus_stretch   *stretch;     /* NULL when the unit holds nothing to say (control items only);
                                   its control items are then in pending_ctl                        */
    const clarus_ctl *pending_ctl; /* control items the unit consumed that belong to no stretch         */
    size_t         npending;
    size_t         items;       /* how much input the unit consumed: whole items ...                */
    size_t         bytes;       /* ... and bytes of the item after them                             */
    clarus_text_state ts;          /* the reading settings after it                                    */
} clarus_unit_out;

typedef struct clarus_lang_ops {
    /* A new engine begins to use the language. *out receives the language's own state (which may
       be NULL if it needs none). 0 or an error. */
    int  (*open)(const clarus_lang *lang, const clarus_langdata *data, const clarus_lang_env *env,
                 clarus_lang_state **out);
    void (*close)(clarus_lang_state *st);

    /* After a cancel, a reset or a change of language: forget anything remembered from earlier
       input. After this the language behaves as on a new instance. */
    void (*forget)(clarus_lang_state *st);

    /*
     * Stages S1 to S5. Produce at most one unit from the front of the input: the text that will
     * be spoken as one stretch, analysed completely -- read to its end, normalised, words built
     * and looked up in the dictionaries, phrased once, every word converted to phonemes in
     * syllables with stress, phrase-level sound changes applied, accent levels and phrase tones
     * assigned, pauses and control items kept in stream order between the words they fall between
     * (utt/ctl.h describes mark placement).
     *
     * A unit ends, and so does the stretch, at the first of: a confirmed sentence end (decided by
     * language rules); a control item that closes the stretch (clarus_ctl_closes: consumed and
     * saved as stretch->closing for the next unit); the forced close of an over-long unit
     * (counted by normalised/expanded output length rather than raw caller bytes: text/front.h);
     * or, when in->complete is true, the end of the input.
     *
     * Language overrides to unit splitting: an CLARUS_C_CHUNK_END item is normally only a word
     * boundary (Japanese ends the stretch when value == 0); and normally only clarus_ctl_closes
     * items end a stretch (Japanese additionally closes on any voice setting with CLARUS_RT_TEXT).
     *
     * Control items standing after a confirmed sentence end and before the next text (especially
     * marks) belong to the closing unit's tail_ctl0 so marks immediately after a completed
     * sentence fire before subsequent text is committed (e.g. `Hello there.`, mark 1, `Second
     * sentence here` delivers the first sentence and mark without requiring a commit).
     *
     * Returns
     *   1  *out is filled. out->stretch, allocated in `a`, passes clarus_stretch_check at
     *      CLARUS_CHK_TEXT; or it is NULL for a unit of control items only.
     *   0  the end of the next unit is not yet confirmed and in->complete is false: nothing was
     *      consumed. (A sentence at the very end of the available text is not taken until more
     *      text or the commit confirms its end.)
     *   <0 an error. out->items and out->bytes still say how much to skip, so that one bad unit
     *      never stalls the stream: the engine abandons that unit and skips ahead.
     *
     * Must terminate on every byte string: every loop is bounded by input length or an explicit
     * step budget (exceeding a budget returns CLARUS_E_LIMIT). Lookahead is limited to at most two
     * following words when deciding a word's phonemes so results remain identical to incremental
     * input.
     */
    int  (*next_unit)(clarus_lang_state *st, const clarus_unit_in *in, clarus_arena *a, clarus_unit_out *out);

    /* S12: appends the phoneme report of a stretch to *out in the language's internal alphabet;
       the engine converts it to the caller's encoding on output (clarus_recode_out), as it does
       mark names. NULL selects the shared writer (clarus_report_write, text/pron.h). */
    int  (*report)(clarus_lang_state *st, const clarus_stretch *s, clarus_buf *out);
} clarus_lang_ops;

struct clarus_lang {
    uint32_t            abi;        /* CLARUS_LANG_ABI                                                */
    uint32_t            id;         /* the published language word, code-set byte zero             */
    const char         *tag;        /* "enus": directory name and CLI language tag                 */
    const uint8_t      *pack;       /* the embedded compiled data ...                              */
    const size_t       *pack_size;  /* ... and its size (a pointer, so that this struct can be a
                                       constant initialiser beside generated data)                 */
    const clarus_lang_ops *ops;
    const void         *hooks;      /* the ops' own: for a language built on the shared front end
                                       (text/front.h), its const clarus_front_ops                     */
};

/*
 * Language registry ordered by the build's -Dlangs option (lang_order in build.zig by default);
 * defines the order returned by eciGetAvailableLanguages and makes index 0 the default build
 * language. Generated at build time by build.zig (lang_registry.c); const data, thread-safe.
 */
int             clarus_lang_count(void);
const clarus_lang *clarus_lang_at(int i);             /* NULL if i is out of range                       */
const clarus_lang *clarus_lang_find(uint32_t id);     /* by language word with the code-set byte cleared */

#endif /* CLARUS_LANG_H */
