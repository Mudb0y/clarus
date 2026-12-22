/*
 * model/pitch.h -- stage E: intonation as sparse pitch targets.
 *
 * Once a syllable's durations are known, pitch targets are placed for it: a value in tenths of a
 * hertz at a time on the stretch's clock. Targets are sparse, a handful per phrase; they become
 * the points of the F0 track and the frame generator interpolates between them. A target's time
 * need not be a piece boundary, and targets are written as syllables are reached, so the F0 track
 * can lag behind the others and affect frame-generator horizon mark placement.
 *
 * Model structure: an event model evaluating per-syllable and per-pause state trees for target
 * presence/count, time forms over syllable anchors (model/feat.h clarus_feat_anchors), and target
 * heights (or height laws in model/pitch_law.c). Voice settings enter via `CLARUS_VW_PITCH` and
 * `CLARUS_VW_RANGE`, which move the F0 track without changing segment durations.
 *
 * Stateful generation: target decisions depend on prior F0 targets written in the stretch
 * (`clarus_pitch_state`), updated as syllables are generated (or fed via `clarus_pitch_observe` during
 * forced observation).
 *
 * Target computation: target height `h` is a percentage of the pitch window `W` measured upward
 * from a syllable-declining floor `B_n`. The frame parameters (reference pitch, window, floor,
 * minimum pitch, and declination rate) use exact arithmetic (`clarus_pitch_frame_make` /
 * `clarus_pitch_value`), while the compiled `model/pitch` CLM section provides event counts, target
 * heights, and time forms independent of voice pitch/fluctuation settings.
 *
 * Voice interface: stage E reads only `v_pitch` (reference pitch R in tenths of a hertz; from
 * model/vstate.h and model/voice.h) and `v_range` (fluctuation f in 0..100). Later-lineage
 * languages store `v_pitch` scaled by CLARUS_VW_FRAC and use `clarus_pitch_frame_later`.
 *
 * Event classes (used by `clarus_pitch_observe` and model indexing): each item has a role --
 * NUCLEAR (primary-stressed syllable in a word at/above `CLARUS_CODE_ACCENT_MIN`/`nuclear-min`),
 * NUCLAST (nuclear and final syllable of the phrase), FIRSTLAST / FIRST / LAST by phrase
 * position, OTHER, or PAUSE. A target's class is `role * CLARUS_PITCH_RANKS + rank`.
 *
 * Layer 4.
 */
#ifndef CLARUS_PITCH_H
#define CLARUS_PITCH_H

#include "base/base.h"
#include "lang/langdata.h"
#include "model/feat.h"
#include "utt/utt.h"

/* ---- the pitch frame ------------------------------------------------------------------------ */

/* Declination tables generated at build time: L(16 i) = round(2048 ln(16 i)) with L(0) = 0, and
   E(m) = round(16384 e^(-m / 2048)). Read by model/pitch.c only. */
extern const int32_t clarus_pitch_log16[264];
extern const int32_t clarus_pitch_exp[128];
/* The reference pitch of pitch baseline b = 0..100, tenths of a hertz, generated at build time:
   [0][b] the earlier lineage's round(351.1128 + 48.8990 2^(0.063064 b)), [1][b] the later
   lineage's floor(351.1024 + 48.8976 2^(0.0631 b)). Read by model/voice.c. */
extern const int32_t clarus_pitch_ref[2][101];

typedef struct clarus_pitch_frame {
    int32_t R;          /* reference pitch, tenths of a hertz (v_pitch)                           */
    int32_t W;          /* window: (f R) / 100                                                    */
    int32_t B0;         /* floor on syllable 0: R - (9 W) / 10                                    */
    int32_t fmin;       /* lower limit: R / 2                                                     */
    int32_t x;          /* declination step per syllable, 1/2048 neper; 0 when f or S is 0       */
    /* Later-lineage frame fields (later = 1). R, W, B0 above hold truncated integers;
       computations use the exact four-decimal values below (model/pitch.c). */
    int32_t later;      /* 1: the later lineage's four-decimal arithmetic                         */
    int32_t f;          /* the fluctuation                                                        */
    int32_t S;          /* the phrase's syllables                                                 */
    int32_t D;          /* the drop the floor makes across the phrase, tenths of a hertz          */
    /* R, W, B0 and the declination rho, each to four decimal places as a count of
       ten-thousandths: exact, as the lineage rounds them. */
    int64_t Rq, Wq, B0q, rhoq;
    /* Pause-group pitch frame (group = 1; clarus_pitch_frame_group): x is floor step and xw is
       window step, per syllable of the pause group, in 1/2048 neper. */
    int32_t group;
    int32_t xw;
    /* 1: evaluate floor as q4(B0 * e^(-rho * n)) (`clarus_pitch_model_product`), else
       B0 / q4(e^(rho * n)). */
    int32_t product;
    /* 1: wrap signed 32-bit 0.0001-scaled intermediates on f * R and h * Wx (frame.wrap32). */
    int32_t wrap32;
    /* 1: Mandarin tonal pitch frame (frame.tonal); 0 otherwise. */
    int32_t tonal;
    /* Working gender and speed percentage (CLARUS_VW_GENDER, CLARUS_VW_SPEED) for tonal frames. */
    int32_t gender;
    int32_t v_speed;            /* duration percentage P (100 at s=50, 67 at s=70, 37 at s=100) */
    int32_t p_nuclear;          /* phrase nuclear code (0 declarative/comma, nonzero question/excl) */
} clarus_pitch_frame;

/* The frame for reference pitch R >= 0, fluctuation f in 0..100 and a phrase of S >= 0 syllables
   (S = 0: no declination). 0 or CLARUS_E_ARG. */
int clarus_pitch_frame_make(int32_t R, int32_t f, int32_t S, clarus_pitch_frame *fr);

/*
 * Later-lineage frame (`CLARUS_LF_LATER_LINEAGE`): R4 is reference pitch scaled by CLARUS_VW_FRAC
 * (`work[CLARUS_VW_PITCH]`). `drop <= 0` gives 3 tenths of a hertz per syllable (e.g. Brazilian
 * Portuguese); positive `drop` sets a fixed drop per phrase (e.g. 25 in Finnish), supplied by model
 * output `frame.drop`. Intermediate B0/E ratio, log, and rho round half-up to 4 decimal places;
 * e^(-rho * n) is unrounded. Does not replicate 32-bit overflow unless `wrap32` is non-zero.
 */
int clarus_pitch_frame_later(int32_t R4, int32_t f, int32_t S, int32_t drop, clarus_pitch_frame *fr);
int clarus_pitch_frame_later_wrap(int32_t R4, int32_t f, int32_t S, int32_t drop, int32_t wrap32,
                               clarus_pitch_frame *fr);

/*
 * Pause-group pitch frame (`frame.group`: clarus_pitch_model_group, e.g. Japanese): like
 * clarus_pitch_frame_make, except declination resets at pauses rather than phrases (S is the pause
 * group syllable count, n counts from group start), the floor aims min(250, fmin) lower (clamped
 * to 20 when non-positive), the window drops 250 when W > 250 (clamped to 20), and both drops
 * continue exponentially beyond the short table. Returns 0 or CLARUS_E_ARG.
 * max(fmin, B_n + trunc(h W_n / 100)), and R itself at f = 0. Which language has it is the pitch
 * model's (output `frame.group`: clarus_pitch_model_group). 0 or CLARUS_E_ARG.
 */
int clarus_pitch_frame_group(int32_t R, int32_t f, int32_t S, clarus_pitch_frame *fr);

/* The floor B_n on syllable n >= 0 of the phrase, and the value of a target of height h made on
   that syllable: max(fmin, B_n + trunc(W h / 100)). */
int32_t clarus_pitch_floor(const clarus_pitch_frame *fr, int32_t n);
int32_t clarus_pitch_value(const clarus_pitch_frame *fr, int32_t n, int32_t h);

/* The height that gives value v on syllable n: 0 and *h when exactly one value-equal height
   range exists and is not clamped (the least such h), 1 and *h when v is the lower limit (*h is
   then the greatest height that reaches it: an upper bound), CLARUS_E_DATA when no whole height
   gives v or W is 0 (a monotone says nothing of heights). For diagnostic tools. */
int clarus_pitch_height(const clarus_pitch_frame *fr, int32_t n, int32_t v, int32_t *h);

/* ---- classes --------------------------------------------------------------------------------- */

enum {
    CLARUS_PR_OTHER = 0, CLARUS_PR_FIRST, CLARUS_PR_NUCLEAR, CLARUS_PR_LAST, CLARUS_PR_NUCLAST, CLARUS_PR_FIRSTLAST,
    CLARUS_PR_PAUSE, CLARUS_PR_N
};
#define CLARUS_PITCH_RANKS   4
#define CLARUS_PITCH_CLASSES (CLARUS_PR_N * CLARUS_PITCH_RANKS)
#define CLARUS_PITCH_MAX     8         /* targets one item may write                                  */

/* The model's name for a role ("o", "f", "n", "l", "nl", "fl", "p"), or NULL. */
const char *clarus_pitch_role_name(int role);

/* The role of syllable `syl` (pause false) or of pause segment `seg` (pause true): CLARUS_PR_*, or
   a negative error (CLARUS_E_ARG; CLARUS_E_DATA if the language has no nuclear level). */
int clarus_pitch_role(const clarus_langdata *L, const clarus_stretch *s, uint32_t item, bool pause);

/* clarus_point.rule as this stage writes it: the class in the high half, the entry of the height
   tree that gave the value in the low half (0xFFFF in a forced run, where no model ran). */
#define CLARUS_PITCH_RULE(cls, entry) (((uint32_t)(cls) << 16) | ((uint32_t)(entry) & 0xFFFFu))
#define CLARUS_PITCH_RULE_CLASS(rule) ((int)((rule) >> 16))

/*
 * What the stage reads for an item, for the tools: the syllable whose feature vector it is (for
 * a pause, the last syllable before it, or the first after it when none precedes), the segment
 * whose anchors its time forms read (a syllable's first nucleus segment, else its first
 * segment; a pause itself), the syllable's index n in its phrase and the frame of its voice.
 * 0, CLARUS_E_ARG, CLARUS_E_DATA, or CLARUS_E_STATE for a pause with no syllable in the stretch.
 */
typedef struct clarus_pitch_item {
    int      role;
    uint32_t syl;
    uint32_t anchor_seg;
    int32_t  n;
    int32_t  S;
    clarus_pitch_frame frame;
} clarus_pitch_item;

struct clarus_pitch_state;
int clarus_pitch_item_of(const clarus_langdata *L, const clarus_stretch *s, uint32_t item, bool pause,
                      const struct clarus_pitch_state *st, clarus_pitch_item *out);

/* The drop of a later-lineage frame that the language's pitch model gives (its output
   `frame.drop`), or 0 when it gives none (the frame's 3 per syllable). */
int32_t clarus_pitch_model_drop(const clarus_langdata *L);

/* 1 when pitch model uses a flat non-declining floor (x = 0, `frame.flat`, e.g. Canadian French);
   0 otherwise. */
int clarus_pitch_model_flat(const clarus_langdata *L);

/* 1 when later-lineage floor uses q4(B0 * e^(-rho * n)) (`frame.product`) rather than
   B0 / q4(e^(rho * n)). */
int clarus_pitch_model_product(const clarus_langdata *L);

/* 1 when pitch model enables signed 32-bit 0.0001-scaled overflow wrap on f * R and h * Wx
   (`frame.wrap32`). */
int clarus_pitch_model_wrap32(const clarus_langdata *L);

/* 1 when the language's pitch model uses tonal frame (`frame.tonal`, e.g. Mandarin). */
int clarus_pitch_model_tonal(const clarus_langdata *L);

/* 1 when pitch model uses pause-group declination (`frame.group`, clarus_pitch_frame_group): the
   declination unit is the pause group (syllables between pauses) rather than the phrase. */
int clarus_pitch_model_group(const clarus_langdata *L);

/* 1 when `clarus_pitch_made_on` classifies syllable ownership by target time t rather than span start
   u (`made_on.time`). */
int clarus_pitch_model_by_time(const clarus_langdata *L);

/* 1 when an item's target heights are evaluated right-to-left (`h.next`), exposing the chosen
   next target height via feature `h_next` (times remain ordered by rank). */
int clarus_pitch_model_h_next(const clarus_langdata *L);

/*
 * Determines which syllable owns the declination index `n` (from item syllable `syl`): 1 for
 * preceding syllable, 0 for `syl` itself. Targets past the lead of a syllable-initial vowel are
 * assigned to their own syllable; otherwise, decided by moment u (span start or target time): 1 when u is before the
 * syllable's first segment, or
 * inside that segment's lead when it is a consonant, or inside the first piece of a divided lead
 * of a vowel; 0 from the end of that lead on; CLARUS_PITCH_DN_FITTED inside the one-piece lead of a
 * syllable-initial vowel, where the answer found the choice mixed and the class's d tree makes
 * it. A target placed in a later syllable (the low that ends a fall in the next word) is made on
 * the item's own. Measured on NAT dev: the answer's rule read off the target's time gets the
 * targets 2 to 8 ms past a lead wrong, which are 20 % of a whole segment whose span starts in the
 * lead; read off the span's start it gets them right (the model fitting prefers forms that
 * give a point its time in agreement with its span count n). CLARUS_E_ARG.
 */
#define CLARUS_PITCH_DN_FITTED (-1)

/*
 * The segment whose anchors a time form reads. A time form names two anchors of one segment's
 * list (pack/clm.h clarus_anchor), and the list is that segment's and its neighbours'; which segment
 * is the form record's value (the one value of its one-form shape): CLARUS_PITCH_BASE_NUCLEUS, the
 * item's anchor segment (clarus_pitch_item.anchor_seg); CLARUS_PITCH_BASE_FIRST, the first segment of
 * the item's syllable (the pause itself, for a pause); CLARUS_PITCH_BASE_BEFORE, the segment before
 * that. The two later ones reach spans of multi-segment onsets and pre-syllable segments
 * outside the nucleus list (for low targets and lead-ins in the consonant before the accented
 * vowel). Returns 0 and *seg; CLARUS_E_STATE when no such segment exists.
 */
enum { CLARUS_PITCH_BASE_NUCLEUS = 0, CLARUS_PITCH_BASE_FIRST, CLARUS_PITCH_BASE_BEFORE, CLARUS_PITCH_BASES };
int clarus_pitch_base_seg(const clarus_langdata *L, const clarus_stretch *s, uint32_t item, bool pause,
                       int base, uint32_t *seg);
int clarus_pitch_made_on(const clarus_langdata *L, const clarus_stretch *s, uint32_t syl, clarus_ms u,
                      clarus_ms t);

/* Running state within one stretch: prior-target state read by subsequent target decisions. */
typedef struct clarus_pitch_state {
    clarus_ms   last_t;            /* time of the last target written; -1 if none                    */
    int32_t  last_v;            /* its value, tenths of a hertz                                   */
    int16_t  last_class;        /* the model's own event class of it                              */
    uint16_t accents_in_phrase; /* accents written so far in the current phrase                   */
    uint16_t phrase;            /* the phrase the last syllable belonged to                       */
    uint16_t next_syl;          /* syllables are taken strictly in order                          */
    /* Height of the last target and of the last pre-nuclear high ("o" or "f" role target rank 1),
       tagged with its item's phrase (CLARUS_PITCH_H_NONE when absent or non-invertible), since
       successive phrase accents step down relative to prior accent heights. */
    int16_t  last_h;
    uint16_t last_h_phrase;
    int16_t  last_high;
    uint16_t last_high_phrase;
    /* Optional override for later-lineage frame drop (0, as clarus_pitch_begin sets, uses model).
       Engine leaves at 0. */
    int32_t  drop;
    /* Optional override for standard-frame declination (clarus_pitch_model_flat): 0 uses model,
       1 forces declining floor, 2 forces flat floor. */
    int32_t  flat;
    /* Optional override for pause-group framing (clarus_pitch_model_group): 0 uses model, 1 off,
       2 on. */
    int32_t  group;
    int32_t  spare[3];
} clarus_pitch_state;
#define CLARUS_PITCH_H_NONE INT16_MIN

void clarus_pitch_begin(clarus_pitch_state *st);

/*
 * SHARED ACCENT LAW (model/pitch_law.c), used across Romance (Spanish, Italian), Germanic
 * (English, German), and French intonation models where target heights depend structurally on
 * phrase accent position; per-language numeric heights and timing rules reside in `model/pitch`.
 *
 *   - PHRASE ACCENT STRUCTURE:
 *     A phrase's MAIN ACCENT is its last word at or above the nuclear level.
 *     Its ACCENTS are the words before that at or above the accented level, counted from 0 (k).
 *     An accent's place in the SERIES is k up to 4; above 4 it alternates 3 and 4.
 *     WORDS TO COME after an accent counts words at level >= 0 following it in the phrase,
 *     including the main accent (clamped to 2).
 *     A CLASH is an accent whose stressed syllable directly follows a primary-stressed syllable.
 *     Inter-accent distance BETWEEN is encoded via weighted intervening syllables (W, V).
 *     Candidate target kinds:
 *       CLARUS_LAW_I0, CLARUS_LAW_I1  two openings on phrase syllable 0 when first word is unaccented;
 *                               CLARUS_LAW_I1C mirrors I1 subject to Romance onset suppression;
 *       CLARUS_LAW_EARLY           early low on phrase syllable 0 when word 0 is accented at syl >= 2;
 *       CLARUS_LAW_LC              copy of accent low on preceding pre-stressed syllable in word;
 *       CLARUS_LAW_L               accent low on its stressed syllable (optional when stressed vowel
 *                               immediately follows an accented word);
 *       CLARUS_LAW_HSAME           accent high on its stressed syllable;
 *       CLARUS_LAW_HNEXT           accent high on syllable +1 (+2 if >= 2 syllables follow stress, or
 *                               stressed syllable if word-final);
 *       CLARUS_LAW_PL              post-high low on syllable +1 within the word;
 *       CLARUS_LAW_PLX, CLARUS_LAW_PLX2  optional post-high low on syllable +1 or +2 before next accent;
 *       CLARUS_LAW_PLS, CLARUS_LAW_PLW   optional post-high low on stressed syllable (or syllable +1 when
 *                               word-final);
 *       CLARUS_LAW_FB              fall-back low on next word's first syllable (if word has post-stress
 *                               syllables and next word is not initially accented), or on final
 *                               closed stressed syllable if next word starts with a consonant;
 *       CLARUS_LAW_END             nuclear-to-phrase-end targets from main stress through phrase end.
 *                               Count comes from count trees; the law supplies slot attributes.
 *     A syllable may produce multiple targets across different kinds in order, filtered to
 *     `law.kinds` and optionally attributed to their own syllable (`law.own`). Count decision and
 *     per-attribute height/time lookup tables reside in the language's `model/pitch` CLM section
 *     (`law.count`, `law-TABLE`, `time-KIND`, falling back to trees via `law_kind` and
 *     `item_count`). Pauses and irregular phrases outside the law fall back to trees.
 */
enum {
    CLARUS_LAW_I0 = 0, CLARUS_LAW_I1, CLARUS_LAW_I1C, CLARUS_LAW_EARLY, CLARUS_LAW_LC, CLARUS_LAW_L, CLARUS_LAW_HSAME,
    CLARUS_LAW_HNEXT, CLARUS_LAW_FB, CLARUS_LAW_PL, CLARUS_LAW_PLX, CLARUS_LAW_PLX2, CLARUS_LAW_PLS, CLARUS_LAW_PLW,
    CLARUS_LAW_END, CLARUS_LAW_I0W, CLARUS_LAW_KINDS
};
#define CLARUS_LAW_ATTRS 32
#define CLARUS_LAW_LINK 16                 /* where the link attributes begin (below)             */
#define CLARUS_LAW_ATTRS_V1 8              /* the first layout of the tables (below) */
#define CLARUS_LAW_TATTRS 32               /* timing attributes (TIMES, below)        */
#define CLARUS_LAW_END_COUNT 1             /* an end target's attributes: the item's count, its rank */
#define CLARUS_LAW_END_RANK  2
#define CLARUS_LAW_ANY   INT16_MIN         /* a height table's attribute that matches anything      */
#define CLARUS_LAW_TREES (INT16_MIN + 1)   /* a height table's height: the trees decide there        */
#define CLARUS_PITCH_LAW_SILENT (-100)     /* clarus_pitch_law_targets: the law says nothing here     */
#define CLARUS_PITCH_ENTRY_LAW  0xFFFEu    /* clarus_point.rule's low half for a height the law gave */

/* The feature law_kind of a target: 0 where the law gave it no kind, else 1 + its kind, or for an
   end target 32 + its slot. */
#define CLARUS_LAW_FEAT(t) ((t)->kind == CLARUS_LAW_END ? 32 + (t)->attr[0] : 1 + (t)->kind)

/*
 * Accent-law attribute schema (unused entries remain 0):
 *   Openings (I0): [phrase is stretch-initial; phrase type; main accent is sole accent;
 *     syllables before first accented word (to 2); onset class of first accented word (0 vowel,
 *     1 glide, 2 lateral, 3 voiced palatal fricative/affricate, 4 voiceless consonant, 5 other);
 *     accented word initially stressed; stretch's first word stressed after first syllable].
 *   Second opening (I1, I1C): same fields with start length and onset class ordered ahead of
 *     phrase type and sole-accent flag.
 *   Early low (EARLY): [phrase is stretch-initial; first word is main accent; phrase type].
 *   Prenuclear low / copy / fall-back (L, LC, FB): [series position; words still to come; clash;
 *     inter-accent between class (0..3, 4 if first); previous accent >= accented level; first
 *     accent low on phrase-initial segment (US rule and German rule); stretch-initial phrase;
 *     phrase type; word accent level; break mark; verb placement class (0 non-verb, 1 stretch-
 *     initial, 2 later phrase-initial, 3 after function word, 4 after other); before main].
 *   Prenuclear high (HSAME, HNEXT): same values ordered as (series, level, to-come, stretch-
 *     initial, verb, before-main, phrase type, break mark, clash, between, prev-accented,
 *     US/German first-segment flags).
 *   Post-high low (PL, PLX, PLX2, PLS, PLW): ordered as (series, stretch-initial, clash, to-come,
 *     break mark, phrase type, level, between, prev-accented, verb, before-main, US/German
 *     first-segment flags).
 *   End target (END): [slot (0 main stress, 4 main stress & phrase-final, 1 syl+1, 2 later,
 *     3 phrase-final); item count; rank; phrase p_nuclear, p_type, p_phrase, p_boundary;
 *     syllables after main stress (to 3); pre-stress syllables in main word (to 2); pre-vowel
 *     sounds in main stressed syllable (to 2); pre-main accent status (2 accent, 1 unaccented word,
 *     0 none); word follows main; next phrase p_nuclear (-1 if none); initial main-word
 *     stressed-vowel onset tag (1 + onset, else 0); between-accents class].
 */
typedef struct clarus_pitch_law_target {
    int     kind;
    bool    optional;           /* it may be missing: the count says (clarus_pitch_law_align)   */
    int16_t attr[CLARUS_LAW_ATTRS];
    int16_t v1[CLARUS_LAW_ATTRS_V1];       /* the attributes in the first layout (below)        */
    int32_t at_syl;             /* the syllable its time is reckoned from (S below)          */
    int     at_word;            /* that syllable's word, counted in its phrase               */
    int16_t tattr[CLARUS_LAW_TATTRS];      /* the attributes its time is looked up by (below)   */
} clarus_pitch_law_target;

#ifdef CLARUS_TRACE_HEIGHTS
/* Only the stage driver builds this hook. The ranked result carries vec[0..n).
   A successful accent override follows with its own inputs in accent instead. */
void clarus_trace_height(const clarus_stretch *s, uint32_t seg, int rank, int32_t h,
                         const int32_t *vec, int n, const clarus_pitch_law_target *accent);
#endif

/*
 * TARGET TIMING: target timestamps use integer fractions A + floor((B - A) * share / 100) over
 * settled segment spans [A, B) at active speech speed. Relative to target syllable S and its word,
 * eight anchor syllables (S, S-1, S+1, S+2, phrase first, phrase last, S-word last, next-word
 * first) provide ten base spans each at index (10 * a + k):
 *     k = 0  base vowel span (from vowel onset/lead-split/mid-lead/span start after pause through
 *            post-vocalic transition, spanning same-syllable glides or to vowel end before pause)
 *         1  first segment interior         2  first segment total
 *         3  first segment lead (or first split piece)
 *         4  syllable-final consonant interior
 *         5  pre-vocalic sound interior     6  vowel total segment
 *         7  lead (or split piece) of segment after syllable
 *         8  pre-vocalic sound total        9  first segment whole lead
 * Two historical slots at index 80..81 are retired (reserved to preserve downstream enum offsets).
 * Subsequent spans cover German and English syllable nuclei (`CLARUS_LAW_SPAN_NUC_DE + a`,
 * `CLARUS_LAW_SPAN_NUC_EN + a`), low-carrying consonant spans under German and US rules
 * (`CLARUS_LAW_SPAN_LOWS_DE`), the first obstruent after S's vowel, a parameterised pre-vocalic sound
 * menu (`CLARUS_LAW_SPAN_MENU + m`, m = 10 * window + r across syllable/word/phrase scopes and
 * liquid/glide/nasal skip rules), configurable vowel-span variants (`CLARUS_LAW_SPAN_VS + 3 * a + v`:
 * v = 0 plain vowel, v = 1 span nasal after nasalised vowel, v = 2 span both), and the phrase's
 * final segment interior (`CLARUS_LAW_SPAN_LASTSEG`). Vowel leads <= 1 ms are skipped only immediately
 * after a pause or stretch start.
 *
 * Time tables (`time-KIND`) hold rows of `[attributes..., span, share]` searched sequentially;
 * `span == CLARUS_LAW_TREES` falls back to regression trees. Timing attributes `tattr` encode
 * slot/rank/count, phrase codes, coda/closure, syllable/sound counts, onset class, and optional
 * language-family attributes (indices 16..23 for Germanic/general coda & low-sound classes,
 * 24..28 for US English post-high spacing, and 29..31 for French liaison/boundary closure).
 */
#define CLARUS_LAW_SPANS_PER 10
#define CLARUS_LAW_SPAN_RETIRED (8 * CLARUS_LAW_SPANS_PER)        /* retired two-slot gap             */
#define CLARUS_LAW_SPAN_NUC_DE (8 * CLARUS_LAW_SPANS_PER + 2)     /* + anchor: German-style nucleus   */
#define CLARUS_LAW_SPAN_NUC_EN (CLARUS_LAW_SPAN_NUC_DE + 8)       /* + anchor: English-style nucleus  */
#define CLARUS_LAW_SPAN_LOWS_DE (CLARUS_LAW_SPAN_NUC_EN + 8)      /* German then US low-sound spans   */
#define CLARUS_LAW_SPAN_OBS_AFTER (CLARUS_LAW_SPAN_LOWS_DE + 4)   /* own span of first obstruent in S */
#define CLARUS_LAW_SPAN_MENU (CLARUS_LAW_SPAN_OBS_AFTER + 1)      /* + m: menu sound m                */
#define CLARUS_LAW_MENU_N 40
#define CLARUS_LAW_SPAN_VS (CLARUS_LAW_SPAN_MENU + CLARUS_LAW_MENU_N) /* + 3 anchor + v: vowel span modes */
#define CLARUS_LAW_SPAN_LASTSEG (CLARUS_LAW_SPAN_VS + 3 * 8)      /* own span of phrase final segment */
#define CLARUS_LAW_SPANS (CLARUS_LAW_SPAN_LASTSEG + 1)

/* The spans of target t (above): sp[k] = {A, B}, or {-1, -1} where there is no such span. 0,
   CLARUS_E_ARG, CLARUS_E_DATA (a phrase the law cannot read). */
int clarus_pitch_law_spans(const clarus_langdata *L, const clarus_stretch *s, const clarus_pitch_law_target *t,
                        int32_t sp[CLARUS_LAW_SPANS][2]);

/* The time of target t by the language's time table for its kind (above): 0 and *ms, or
   CLARUS_E_DATA (no table, no row, the trees decide, no such span). */
int clarus_pitch_law_time(const clarus_langdata *L, const clarus_stretch *s, const clarus_pitch_law_target *t, clarus_ms *ms);

/* Height table attribute layout encoded at the start of a model table: 16 attributes normally,
   or CLARUS_LAW_ATTRS_V1 (8-attribute compact layout). Returns 0 when absent. */
int clarus_pitch_law_layout(const clarus_langdata *L);

const char *clarus_pitch_law_kind_name(int kind);
const char *clarus_pitch_law_table(int kind);

/* Every target of every kind the law can place for syllable `syl`, in the order they are
   written, kinds the language does not have included. Returns the count, which may exceed cap
   (only cap are stored); CLARUS_PITCH_LAW_SILENT; or CLARUS_E_ARG. An end syllable has one target of
   kind CLARUS_LAW_END, which clarus_pitch_law_align makes into as many as the item writes. */
int clarus_pitch_law_targets(const clarus_langdata *L, const clarus_stretch *s, uint32_t syl,
                          clarus_pitch_law_target *out, int cap);

/* The targets of `all` (n of them, from clarus_pitch_law_targets) of the kinds in `kinds`, for an
   item that writes `count` targets (-1: not known): the targets that may be missing are kept when
   count is the number of all of them, dropped when it is the number of the others; an end
   target is made into `count` of them with their count and rank. Returns how many it put in out,
   or CLARUS_PITCH_LAW_SILENT when the count fits neither, n is negative, cap is too small, or the
   syllable is an end syllable and `kinds` has no end. The output may be the same buffer as
   the input. On failure it is left unchanged, so the caller may retry with a known count. */
int clarus_pitch_law_align(const clarus_pitch_law_target *all, int n, uint32_t kinds, int count,
                        clarus_pitch_law_target *out, int cap);

/* The height of target t from the language's table for its kind, read by the attributes of
   the table's layout: 0 and *h, or
   CLARUS_E_DATA when the model has no such table, no row matches, or the row says the trees decide
   (CLARUS_LAW_TREES: fallback to decision trees). */
int clarus_pitch_law_height(const clarus_langdata *L, const clarus_pitch_law_target *t, int32_t *h);

/* Language law flags: `law.kinds` bitmask (0 disables law), `law.count`, and `law.own` (bit
   1 << kind for target kinds always attributed to their emitting syllable rather than queried via
   `clarus_pitch_made_on`, e.g. Italian accent lows on vowel-initial stressed syllables). */
uint32_t clarus_pitch_model_law_kinds(const clarus_langdata *L);
int clarus_pitch_model_law_count(const clarus_langdata *L);

/* law.leave: 1 when syllables without law targets fall back to general trees, 0 if silent
   (CLARUS_E_NOSYS if the model was built without fallback trees). */
int clarus_pitch_model_law_leave(const clarus_langdata *L);
uint32_t clarus_pitch_model_law_own(const clarus_langdata *L);

/* Can this stage run for the language? 0; CLARUS_E_NOSYS while unimplemented; CLARUS_E_DATA if the
   language's pack has no pitch model. Asked once, when an engine is made. */
int clarus_pitch_ready(const clarus_langdata *L);

/*
 * Computes pitch targets settled by syllable `syl`, in ascending order on the F0 track (`track =
 * CLARUS_T_F0`, `kind = CLARUS_PT_POINT`, `t`, `v`, and `rule` filled). Syllable segments must already
 * be timed. Uses the syllable word's voice and printed accent level (carry adjusts segment timing
 * rather than scaling target heights).
 *
 * Returns how many were written to out (0 is common: many syllables settle none), or
 * CLARUS_E_STATE (out of order, or segments not timed), CLARUS_E_LIMIT (cap too small), CLARUS_E_DATA.
 * watch may be NULL (model/feat.h): it is handed each feature vector, and the syllable's anchors.
 */
int clarus_pitch_syllable(const clarus_langdata *L, const clarus_stretch *s, uint32_t syl,
                       clarus_pitch_state *st, clarus_point *out, int cap, const clarus_feat_watch *watch);

/* The targets settled when a pause segment `seg` is reached (the targets of a phrase tone and a
   boundary tone belong to the end of a phrase). Same contract. The driver appends them before
   the pause's own points (engine/engine.h): the order of appending is observable. */
int clarus_pitch_pause(const clarus_langdata *L, const clarus_stretch *s, uint32_t seg,
                    clarus_pitch_state *st, clarus_point *out, int cap, const clarus_feat_watch *watch);

/*
 * Teacher-forced observation: feeds existing F0 targets `pts[0..n)` for `item` (with `pause` true
 * for a pause segment) in order:
 *   1. extracts the corresponding feature vectors from the current state and passes them to watch;
 *   2. assigns each target's event class (from role and rank) into `rule` for stream diagnostics;
 *   3. advances `st` identically to free generation.
 * Evaluates no model and requires none. Returns 0, CLARUS_E_STATE, or CLARUS_E_DATA.
 */
int clarus_pitch_observe(const clarus_langdata *L, const clarus_stretch *s, uint32_t item, bool pause,
                      clarus_pitch_state *st, clarus_point *pts, int n, const clarus_feat_watch *watch);

#endif /* CLARUS_PITCH_H */
