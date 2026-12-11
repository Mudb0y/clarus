/*
 * text/annot.h -- backquote annotation lexer yielding clarus_ctl items.
 *
 * Annotations start with a backquote (`): well-formed sequences produce an clarus_ctl, while
 * malformed sequences leave the backquote as ordinary spoken text without error.
 *
 * Three callers: input filtering (text/input.h) lexes caller text when annotations are enabled;
 * the front end lexes dictionary expansions (where annotations always apply); and the ECI layer
 * scans caller text via clarus_annot_observe to keep parameter/voice getters in sync.
 *
 * Also computes canonical source lengths and full-resend setting sequences (clarus_annot_setting_len,
 * clarus_annot_resend) shared by ECI, tools, and character-count tracking (text/front.h).
 *
 * Layer 4. Pure functions.
 */
#ifndef CLARUS_ANNOT_H
#define CLARUS_ANNOT_H

#include "base/arena.h"
#include "base/base.h"
#include "lang/langdata.h"
#include "utt/ctl.h"

typedef struct clarus_annot_env {
    const clarus_langdata *lang;       /* active language data used to validate `[...] pronunciations */
    bool real_world_units;          /* CLARUS_TX_REAL (parameter 8 on): plain numeric speed, pitch, or
                                       volume annotations use CLARUS_F_REAL                           */
} clarus_annot_env;

/*
 * p points at a backquote; end is one past the last byte of the text. at_word_start indicates
 * start of text or preceded by whitespace.
 *
 * Returns bytes consumed (>= 2) and populates *out with src_len = consumed bytes, route =
 * CLARUS_RT_TEXT, and payload copied into `a` (pronunciations keep raw bracket contents validated via
 * clarus_pron_parse). Returns 0 if not a valid annotation (uppercase forms, invalid pronunciation,
 * `v10, `4yes, etc.), or CLARUS_E_NOMEM / CLARUS_E_LIMIT.
 *
 * Details:
 *  - doubled backquotes `` yield one CLARUS_C_NOP;
 *  - numeric arguments stop at first non-digit; values above range clamp to upper bound (except
 *    gender, which requires 0 or 1);
 *  - emphasis digits 5..9, `v9, and legacy internal `e/`f/`g forms yield silent CLARUS_C_NOP; `lF.D
 *    yields CLARUS_C_LANGUAGE if present in the build registry (lang/lang.h clarus_lang_find), with
 *    engine readiness checked downstream by the engine and ECI getter mirror (clarus_engine_probe);
 *  - lookahead guards (e.g. emphasis, accent-shape, pronunciation terminators) inspect trailing
 *    bytes without consuming them.
 */
int clarus_annot_lex(const clarus_annot_env *env, const uint8_t *p, const uint8_t *end,
                  bool at_word_start, clarus_ctl *out, clarus_arena *a);

/*
 * Scan n bytes identically to input filtering, invoking `seen` for each valid annotation. Used by
 * ECI with annotations enabled to mirror absolute voice values, text/number/abbreviation modes,
 * phrase prediction, and language changes into getters. Payloads are ephemeral; stops right after
 * any CLARUS_C_LANGUAGE item (returning bytes scanned up to and including it), else returns n.
 */
size_t clarus_annot_observe(const clarus_annot_env *env, const uint8_t *text, size_t n,
                         void (*seen)(void *ctx, const clarus_ctl *item), void *ctx);

/* Canonical character length of the annotation equivalent to an CLARUS_RT_INTERFACE setting or mark
   (excluding trailing space), used for clarus_ctl.src_len (e.g. volume is 5 chars at two digits and
   6 at three); 0 for items without a textual annotation equivalent. */
uint32_t clarus_annot_setting_len(int kind, int form, int32_t value);

/* Full setting snapshot emitted on resend events (new instance, reset, copy onto voice 0, stop,
   language change). */
typedef struct clarus_resend {
    int32_t preset;         /* the preset voice 0 was last copied from, 1..8                       */
    int32_t voice[8];       /* voice 0 in engine units, in the published order                     */
    int32_t rate_hz;        /* the output rate                                                     */
    uint8_t wideband;
    uint8_t text_mode, number_mode, abbreviations, phrase_prediction, builtin_dict, pause_mode;
    uint8_t want_phonemes, romaniser, clarity;
} clarus_resend;

/*
 * Writes the whole sequence into out[0..cap), each item complete (kind, form CLARUS_F_ABS, value,
 * src_len, route CLARUS_RT_INTERFACE), and returns how many there are, or CLARUS_E_LIMIT.
 *
 * The order is fixed here and nowhere else: the reading settings, the rate and wideband; then
 * the preset; then the eight numbers of voice 0 in the published order, gender first and VOLUME
 * LAST. The tail of it is observable and is why it is so: each closing setting begins a new unit
 * and the count of characters starts again there, so the first word of a new instance's first
 * text stands six characters on, the volume annotation's five and its space (seven at a volume
 * of three digits), in the ten languages that are sent their settings unasked. The order of what
 * comes before the volume cannot be seen in that count and is this engine's own.
 *
 * For a later-lineage language (CLARUS_LF_LATER_LINEAGE) nothing is sent unasked: the function
 * returns 0 items, and the ECI layer sends such a language only what the caller changes.
 */
int clarus_annot_resend(const clarus_langdata *L, const clarus_resend *st, clarus_ctl *out, int cap);

#endif /* CLARUS_ANNOT_H */
