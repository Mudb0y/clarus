/*
 * model/feat.h -- the feature extractor: the only place a model input is computed.
 *
 * Single-source feature extraction: every model stage calls these functions identically on live
 * stretches and on traced stretches (engine/engine.h, engine/trace.h clarus_tap.features,
 * tools/dev/clarus-feat.c), so feature definitions and causality horizon semantics remain identical
 * across training, inspection, and inference.
 *
 * Every feature is computed strictly from observable [o] and duration/timing [d] fields of the
 * stretch (utt/utt.h), the active voice working numbers, and already-settled upstream pieces or
 * prior targets. Pause identity features use `pause`, `pause_ms`, and preceding phrase type rather
 * than internal clarus_break_kind codes.
 *
 * Feature schemas live in model/feat_schema.h by name; models bind features by name, so schema
 * lists can expand without invalidating existing models.
 *
 * Features are grouped into causal/locality tiers (1..4):
 *   tier 1  local: sound, +-1 neighbours, classes, stress, onset, origin, juncture
 *   tier 2  wider: +-2 and +3 neighbours, position in syllable/word, syllable shape, intra-unit flags
 *   tier 3  prosodic: word and phrase fields, word carry (below), phrase-edge flags, counts to
 *           phrase end, following pause (`pause` kind and `pause_ms`), voice working numbers, and
 *           (stage F) rate class and formant count (a voice with rate_hz == 0 defaults to 11,025 Hz)
 *   tier 4  state: settled timing pieces in stage D order (syllable leads + lookahead lead before
 *           consonant spans, then vowel nucleus) or stage F order (all syllable pieces + following
 *           lead), plus prior stage E targets in the stretch (observable via clarus_pitch_observe).
 *
 * THE HORIZON. A feature whose input has not yet been produced by the engine schedule yields the
 * "not yet" sentinel of its domain, determined strictly from stretch progress counters and settled
 * flags rather than array contents (words at or beyond s->words_realised, or pieces lacking
 * CLARUS_SEG_DUR_SET / CLARUS_SEG_LEAD_SET).
 *
 * Layer 4 (paired with model/feat_schema.[ch] and exercised by tools/dev/clarus-feat.c).
 */
#ifndef CLARUS_FEAT_H
#define CLARUS_FEAT_H

#include "base/base.h"
#include "lang/langdata.h"
#include "model/feat_schema.h"
#include "utt/utt.h"

enum { CLARUS_JU_NONE = 0, CLARUS_JU_SYLLABLE, CLARUS_JU_WORD, CLARUS_JU_PHRASE, CLARUS_JU_PAUSE, CLARUS_JU_EDGE };

/* Read-only input for constant settings and legacy accent tables. */
extern const int32_t clarus_feat_zero[CLARUS_FEAT_MAX];

/* US reporting clauses carry the tag contour but have no nuclear accent. */
static inline bool clarus_us_tag(const clarus_langdata *L, int32_t nuclear)
{
    int32_t tag;
    return L->inv.facts && L->inv.facts->id == 0x00010000u && !L->acoustic_donor &&
           clarus_langdata_code(L, "p_nuclear", "tag", &tag) == CLARUS_E_OK && nuclear == tag;
}

/* The value a categorical feature takes beyond either end of the stretch, and, on a pause or
   anywhere else the question has no answer, where the word or phrase asked about is not there.
   For a phoneme it is CLARUS_NONE, "none". */
#define CLARUS_FEAT_EDGE 0xFFFF

/* THE HORIZON's "not yet": what a categorical feature takes where its input is a segment, piece
   or word the driver's schedule has not produced yet (no sound, class or phoneme has this
   number), and what an integer feature takes where the number is not settled. No integer feature
   that can be settled is negative, so one value serves them all. A model's `vocab` names the
   first as a `special` symbol. */
#define CLARUS_FEAT_NOTYET     0xFFFD
#define CLARUS_FEAT_NOTYET_INT (-1)

/* The least value of each integer feature when it says "none": a count of nothing is 0, and a
   length that does not exist is NOTYET_INT. The text of mark of a pause is the byte value of its
   first and second character, 0 where there is none. */

/*
 * Phrase-stress carry: cross-word/cross-phrase prosodic state affecting duration calculation across
 * utterances until reset (see engine/engine.h for reset conditions).
 *
 * Four values represent where the preceding syllable stood relative to its phrase's nuclear
 * syllable -- before it, on it, one syllable after, or two or more syllables after. The nuclear
 * syllable is the first primary-stressed syllable of the last word in the phrase whose accent level
 * meets or exceeds the language's nuclear threshold (`CLARUS_CODE_NUCLEAR_MIN`, from
 * lang/<tag>/data/codes-core.tsv / "codes" section); phrases without one yield "before". Packs
 * missing that code row fail with CLARUS_E_DATA.
 *
 * clarus_feat_carry populates s->word[w].carry for every word before stage D runs, in both free and
 * forced runs (tracking the position left by the syllable preceding the word; for the first word,
 * the first word, `in`; for another, that of the last syllable of the word before it within its
 * phrase) and s->carry_in, sets s->carry_out to what the stretch's last syllable leaves, and
 * returns that value. A stretch with no word returns `in`: an utterance that speaks no word
 * leaves the state as it was. The caller keeps the value between stretches: it is the engine
 * driver, in its instance state, whether the stretches come from a language or from a file.
 */
typedef enum clarus_carry {
    CLARUS_CARRY_BEFORE = 0,   /* also: nothing has been spoken yet, and after anything that clears */
    CLARUS_CARRY_ON,
    CLARUS_CARRY_AFTER1,
    CLARUS_CARRY_AFTER2
} clarus_carry;

int clarus_feat_carry(const clarus_langdata *L, clarus_stretch *s, int in);

struct clarus_dur_state;       /* model/dur.h   */
struct clarus_pitch_state;     /* model/pitch.h */

/* 0 once the extractor is written, CLARUS_E_NOSYS while this module is a stub: the engine's
   readiness rule (engine/engine.h) asks every module on the path. */
int clarus_feat_ready(void);

/*
 * Who is watching. Every stage entry takes one of these, NULL in the library: the stage hands it
 * each feature vector at the moment it has computed it and before it uses it. The engine driver
 * passes its tap (engine/trace.h, clarus_tap.features) through. `set` is an clarus_featset, or
 * CLARUS_FEAT_ANCHORS for the anchors of a segment (below); `item` the phone, segment or syllable.
 */
typedef struct clarus_feat_watch {
    void *ctx;
    void (*vector)(void *ctx, const clarus_stretch *s, int set, uint32_t item, const int32_t *vec, int n);
} clarus_feat_watch;

#define CLARUS_FEAT_ANCHORS CLARUS_FS_N   /* clarus_feat_watch.vector: vec is anchors[CLARUS_AN_N] */

/*
 * The extractors. Each fills out[0..count) for one item of one stretch, count being the set's
 * feature count. They read the stretch as it stands, by the rule of THE HORIZON above, and never
 * write it.
 */
void clarus_feat_realise(const clarus_langdata *L, const clarus_stretch *s, uint32_t phone, int32_t *out);
void clarus_feat_local  (const clarus_langdata *L, const clarus_stretch *s, uint32_t seg, int32_t *out);
void clarus_feat_dur    (const clarus_langdata *L, const clarus_stretch *s, uint32_t seg,
                      const struct clarus_dur_state *st, int32_t *out);
void clarus_feat_pause  (const clarus_langdata *L, const clarus_stretch *s, uint32_t seg,
                      const struct clarus_dur_state *st, int32_t *out);
void clarus_feat_pitch  (const clarus_langdata *L, const clarus_stretch *s, uint32_t syl,
                      const struct clarus_pitch_state *st, int32_t *out);

/*
 * The anchors of segment `seg` (pack/clm.h, clarus_anchor): the named moments a time form may read,
 * as the schedule has settled them when the segment's points are written. One function, for
 * stage F, for stage E and, through the watch, for the tool that searches time forms on the
 * reference's plans: three definitions of "the end of the nucleus's transition piece" would be
 * three chances to differ. An anchor the schedule has not settled is CLARUS_ANCHOR_UNSET: a piece
 * beyond the segment's syllable and the lead after it; the end of a lead that is not final
 * (utt.h CLARUS_SEG_LEAD_FINAL); anything in a word not yet realised.
 */
void clarus_feat_anchors(const clarus_langdata *L, const clarus_stretch *s, uint32_t seg,
                      int32_t anchors[CLARUS_AN_N]);

#endif /* CLARUS_FEAT_H */
