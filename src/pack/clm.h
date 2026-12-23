/*
 * pack/clm.h -- the model container and its evaluator.
 *
 * The compiler binds editable rules to layouts and writes model/<name> sections.
 * Host tools can also import historical files. See docs/FORMATS.md.
 *
 *   uses    the features the model reads, by set and by NAME. The compiler binds each name to
 *           its position in the engine's list of that set (model/feat_schema.h) and refuses a
 *           name the list lacks; nothing else in a model refers to a feature by number
 *   vocab   the value domain of a categorical feature (sounds, positions, accent values ...)
 *   set     a named subset of a vocabulary for membership tests
 *   rows    ordered, prefix-sharing conditions with integer or record answers
 *   record  a pooled row of 16-bit values (identical rows are stored once)
 *   shape   an ordered list of time forms: where the points of a record go in time
 *   form    an integer closed form with fixed primitives and fitted coefficients
 *   table   a small dense table of integers, with one or two keys
 *   check   self-test feature vectors with expected answers verified by `zig build test`
 *
 * Model *shapes* that are closed forms are a fixed list of primitives in C; their coefficients are
 * data. Evaluation is integer-only, allocates nothing, and is a pure function of the blob and the
 * feature vector, so one model is shared by every instance.
 *
 * A compiled model is one block of little-endian tables with no pointer in it
 * (pack/clm_int.h; docs/FORMATS.md has it in full). clarus_clm_open reads all of it once and
 * refuses a block that is not what the compiler writes; after that no feature vector can make
 * the evaluator read outside the block or fail to finish. Ordered rows advance only forward.
 *
 * Layer 1.
 */
#ifndef CLARUS_CLM_H
#define CLARUS_CLM_H

#include "base/base.h"

#define CLARUS_CLM_FORMAT_V1 1u     /* legacy fixed 12-byte nodes (host tools)                     */
#define CLARUS_CLM_FORMAT_V2 2u     /* legacy tree bytecode (host tools)                           */
#define CLARUS_CLM_FORMAT    3u     /* default: format 2 and the YES table                          */
#define CLARUS_CLM_FORMAT_INDEXED 4u /* fused rules with bytecode checkpoints                       */
#define CLARUS_CLM_FORMAT_ROWS 5u    /* ordered guard and answer lists with a sparse block index     */
#define CLARUS_CLM_FORMAT_SHORT 6u   /* ordered rows with one-byte references to common guards      */
#define CLARUS_CLM_FORMAT_MASKS 7u   /* short guards with two-word membership masks                 */
#define CLARUS_CLM_FORMAT_PAGES 8u   /* direct masks and page-relative block offsets                 */
#define CLARUS_CLM_FORMAT_ANSWERS 9u /* shared answers for neighboring ordered rows                 */
#define CLARUS_CLM_FORMAT_DENSE  10u /* common features and a larger comparison dictionary         */
#define CLARUS_CLM_FORMAT_SLIM   11u /* six-byte sets with local codes for high categories          */
#define CLARUS_CLM_FORMAT_OFF16  12u /* slim sets and 16-bit offsets within the record pool        */
#define CLARUS_CLM_FORMAT_CHECKS 13u /* shared feature lists and inputs in embedded checks          */
#define CLARUS_CLM_FORMAT_PAGE_CHECKS 14u /* shared checks with literal answers                    */
#define CLARUS_CLM_FORMAT_SOUNDS 15u      /* variable-width category masks                           */
#define CLARUS_CLM_BIT_ROWS 0x400u      /* separate guard and answer bits in dense indexed rows     */
#define CLARUS_CLM_VALUES 0x800u        /* local answer deltas with optional sparse exceptions      */
#define CLARUS_CLM_PREFIX 0x1000u       /* variable-length prefixes for packed guards               */
#define CLARUS_CLM_TIME16 0x200u         /* two-byte time forms and shape ends in formats 13 to 15  */
#define CLARUS_CLM_GUARD_INDEX 0x100u    /* index by guard position in formats 13 to 15             */

/* Limits of the container. clarus-datac refuses a model beyond them and clarus_clm_open a blob. */
enum {
    CLARUS_CLM_SETS      = 16,     /* a feature set's number is below this                          */
    CLARUS_CLM_POS_MAX   = 256,    /* a feature's position in its set is below this                 */
    CLARUS_CLM_SHAPE_MAX = 8,      /* time forms in a shape: points one track may write for one
                                   segment. 27 tracks of 8 are the 216 of CLARUS_TARGETS_MAX
                                   (model/targets.h), which is how "at most CLARUS_TARGETS_MAX
                                   points a segment" is held at build time                       */
    CLARUS_CLM_STEPS_MAX = 8,      /* steps in a form                                               */
    CLARUS_CLM_ARGS_MAX  = 8       /* inputs of a form                                              */
};

/* A view of one compiled model. Plain value; holds no resources. */
typedef struct clarus_clm {
    const uint8_t *blob;
    size_t         len;
    uint32_t       bound;       /* the hash the compiler recorded over the features the model
                                   reads: (set, position, name, kind, vocabulary) of each       */
} clarus_clm;

/* One feature as the model container needs to know it. kind and domain are the numbers of
   model/feat_schema.h (CLARUS_FK_*, clarus_feat_domain); this layer only compares and hashes them. */
typedef struct clarus_clm_feat {
    const char *name;
    uint8_t     kind;
    uint8_t     domain;
} clarus_clm_feat;

/* The feature lists of whoever opens a model: fills *out for feature `index` of feature set
   `set` and returns true, or returns false if there is none. The engine and the tools pass
   clarus_feat_schema_at (model/feat_schema.h); this layer does not know the lists. */
typedef bool (*clarus_clm_schema)(void *ctx, int set, int index, clarus_clm_feat *out);

/* The hash of one feature at one position, chained from `seed`: what the compiler and
   clarus_clm_open both compute, in the order the model lists its features. */
uint32_t clarus_clm_feat_hash(uint32_t seed, int set, int index, const clarus_clm_feat *f);

/*
 * Opens a view on a compiled model. A compiled model lists the positions it reads in each feature
 * set and holds the hash of what stood at those positions when it was compiled. With `schema`
 * given, the hash is recomputed from the opener's own lists and a model that reads a position
 * holding another feature (another name, kind or vocabulary), or none, is refused: a pack and a
 * library built from different feature lists cannot be mixed where it matters, and a feature
 * added to a list since the pack was compiled is no obstacle. schema may be NULL in a tool that
 * only lists a pack: the features are then checked against nothing, and whoever evaluates such a
 * model hands it vectors of CLARUS_CLM_POS_MAX values, since no list says how long a vector is.
 *
 * Whatever schema is, the whole blob is checked: its tables lie inside it, every index in it
 * points at something that exists, each program has a bounded length. A blob that fails is refused
 * here and the view is left empty. blob must be 4-byte aligned and must stay valid and unchanged
 * while the view is used.
 * 0, CLARUS_E_ARG (null, misaligned) or CLARUS_E_DATA.
 */
int clarus_clm_open(clarus_clm *m, const void *blob, size_t len, clarus_clm_schema schema, void *ctx);

/* The i-th feature the model reads, in the order its text form lists them: 1 with *set, *index
   (the position the compiler bound it to) and *out (the name points into the blob), or 0 when
   i is not below the number of features read. For tools and for the test that holds every
   embedded model to the lists of its library. */
int clarus_clm_uses(const clarus_clm *m, int i, int *set, int *index, clarus_clm_feat *out);

/* How many outputs the model has, and the name of output `out` (NULL if there is none). */
int clarus_clm_outputs(const clarus_clm *m);
const char *clarus_clm_output_name(const clarus_clm *m, int out);

/* The id of the output with this name ("F1", "lead", "pause.silent" ...), resolved once per
   language; or CLARUS_E_ARG if the model has none. */
int clarus_clm_find(const clarus_clm *m, const char *name);

/*
 * Returns the selected record (width values, valid as long as the blob), or NULL for
 * an output of a different kind. If requested, *entry receives the diagnostic number
 * of the input context. Multiple entries may have the same record.
 * feat is the feature vector of the model's feature set (model/feat.h).
 */
const int16_t *clarus_clm_record(const clarus_clm *m, int out, const int32_t *feat, int *width, uint32_t *entry);

#if defined(CLARUS_RULE_VM) || defined(CLARUS_HOST_TOOL)
/* A validated first-match program over up to 32 signed attributes. The
   first byte selects the attribute layout. Answers are signed integers
   or a pair of span and percentage bytes. A miss defers to the model. */
#define CLARUS_MATCH_DEFER (-32767)
#define CLARUS_MATCH_FIELDS 32
typedef struct clarus_match {
    const uint8_t *code;
    uint32_t size;
} clarus_match;

bool clarus_clm_program(const clarus_clm *m, int out, bool timed, clarus_match *program);
/* Pass a program from clarus_clm_program and at least code[0] attributes.
   The optional offset identifies the successful instruction, or the end. */
int32_t clarus_match_run(const clarus_match *program, const int16_t *attrs, uint32_t *offset);
#endif

/* Evaluates one integer from a rule or keyed table. The optional entry receives
   the diagnostic number or table cell (row * columns + column). Returns CLARUS_E_ARG for
   other output types and CLARUS_E_DATA if a table lacks the requested row or column. */
int clarus_clm_int(const clarus_clm *m, int out, const int32_t *feat, int32_t *value, uint32_t *entry);

/* True for validated integer programs which cannot fail on any input.
   Only these may be skipped when another rule supplies the answer. */
bool clarus_clm_total_int(const clarus_clm *m, int out);

/*
 * Time forms. A point's time is
 *     anchors[a] + trunc(num * (anchors[b] - anchors[a]) / den) + offset
 * with num = 0 in almost every case. num is 0..den and den is 1..CLARUS_CLM_DEN_MAX (supporting
 * halves, fifths, percentages at den = 100, thirds, eighths, etc.). The product is formed first
 * in 64 bits and division truncates toward zero; anchors[b] may precede anchors[a] to round in
 * the opposite direction.
 *
 * Anchors are named moments around a segment or syllable, populated by clarus_feat_anchors
 * (model/feat.h) and indexed by clarus_anchor. Any anchor not yet settled by the pipeline schedule
 * is CLARUS_ANCHOR_UNSET; evaluating a form that reads one fails cleanly.
 *
 * Schedule availability: when a segment's points are emitted, all pieces of its own syllable and
 * the transition piece of the first following segment (including pauses) are settled. Thus
 * lookahead anchors (transition ends 1..3 segments ahead, or later segment ends) are valid only
 * when within the writer's syllable or targeting the next segment's transition. One exception:
 * the transition end of a word-initial segment with a folded /h/ stays CLARUS_ANCHOR_UNSET until
 * the word is marked CLARUS_SEG_LEAD_FINAL. clarus-datac rejects forms naming undefined anchors.
 */
typedef enum clarus_anchor {
    CLARUS_AN_S = 0,       /* this segment's start                                      */
    CLARUS_AN_A,           /* the end of its transition piece                           */
    CLARUS_AN_F,           /* where its transition piece is divided: the end of the
                           first of a lead's two pieces (utt.h clarus_seg.fold); S when
                           the lead is one piece. Here so that a shape can name it if
                           the census of two-piece leads finds points there          */
    CLARUS_AN_R,           /* the start of its release piece (its end, if it has none)  */
    CLARUS_AN_B,           /* its end                                                   */
    CLARUS_AN_M,           /* its midpoint: S + trunc((B - S) / 2)                      */
    CLARUS_AN_PA,          /* the previous segment's end of transition                  */
    CLARUS_AN_NA,          /* the next segment's end of transition                      */
    CLARUS_AN_NF,          /* where the next segment's transition piece is divided      */
    CLARUS_AN_NB,          /* the next segment's end                                    */
    CLARUS_AN_N2A,         /* the end of transition of the segment two on               */
    CLARUS_AN_N2B,         /* the end of the segment two on                             */
    CLARUS_AN_N3A,         /* the end of transition of the segment three on             */
    CLARUS_AN_YNA,         /* the end of transition of the first segment after this
                           segment's syllable                                        */
    CLARUS_AN_YS,          /* the start of this segment's syllable                      */
    CLARUS_AN_YB,          /* the end of this segment's syllable                        */
    CLARUS_AN_NUS,         /* the start of the syllable's nucleus segment               */
    CLARUS_AN_NUA,         /* the end of the nucleus's transition piece                 */
    CLARUS_AN_NUB,         /* the end of the nucleus segment                            */
    CLARUS_AN_WS,          /* the start of the word                                     */
    CLARUS_AN_WB,          /* the end of the word                                       */
    CLARUS_AN_HS,          /* the start of the phrase                                   */
    CLARUS_AN_N = 24       /* room for anchors measurement shows to be needed           */
} clarus_anchor;

#define CLARUS_ANCHOR_UNSET INT32_MIN

/* The name a model file uses for an anchor ("S", "A", "NUB" ...), or NULL for a number that is
   not one; and the anchor of that name, or -1. clarus-datac reads shapes with the second. */
const char *clarus_clm_anchor_name(int anchor);
int clarus_clm_anchor_find(const char *name);

enum { CLARUS_CLM_DEN_MAX = 100 };

typedef struct clarus_clm_tform {
    uint8_t a, b;       /* clarus_anchor                */
    uint8_t num;        /* 0..den                    */
    uint8_t den;        /* 1..CLARUS_CLM_DEN_MAX        */
    int32_t offset;     /* ms                        */
} clarus_clm_tform;

/* Write up to CLARUS_CLM_SHAPE_MAX time forms of the requested shape
   into caller storage. Return the number of forms or CLARUS_E_ARG. */
int clarus_clm_shape(const clarus_clm *m, int shape, clarus_clm_tform forms[CLARUS_CLM_SHAPE_MAX]);

/* The time a form gives. With num 0 anchor b is not read and may be unset. 0 and *t; CLARUS_E_STATE
   if the form reads an unset anchor; CLARUS_E_ARG for a form that names no anchor of the list, a
   den outside 1..CLARUS_CLM_DEN_MAX or a num above den; CLARUS_E_LIMIT if the time does not fit in
   32 bits. */
int clarus_clm_time(const clarus_clm_tform *f, const int32_t anchors[CLARUS_AN_N], clarus_ms *t);

/*
 * Integer closed forms: "form" outputs, used where a quantity is a function of a few integers
 * (a voice setting's effect on a target, speed scaling of a piece). args are the form's inputs in
 * the order its definition names them. The primitives (scale-and-truncate, add, clamp, select by
 * threshold, table lookup, and compositions of them, at most CLARUS_CLM_STEPS_MAX steps) are
 * listed in docs/FORMATS.md. One more, dscale, serves later-lineage languages where intermediate
 * values use scaled decimal precision (10^-K) before rounding halves away from zero to a whole
 * number.
 *
 * A form works on one running value, which starts as args[0] (0 for a form of no input). Every
 * step is computed in 64 bits and its result must fit in 32: a form never wraps.
 * 0 and *value; CLARUS_E_ARG if the output is not a form or nargs is not the number of inputs the
 * form was defined with; CLARUS_E_DATA if a step divides by nought, clamps to an empty range, looks
 * up a key its table lacks, or leaves 32 bits.
 */
int clarus_clm_form(const clarus_clm *m, int out, const int32_t *args, int nargs, int32_t *value);

/* Optional read-only row-major view of a two-input form that just
   indexes a dense table with its arguments in order. Returns NULL
   for any other program or key ranges. Valid for the model lifetime. */
const int32_t *clarus_clm_form_grid(const clarus_clm *m, int out, int32_t row0, uint32_t rows,
                                    int32_t col0, uint32_t cols);

/* Runs every "check" vector the model carries through the functions above and compares with the
   answers stored beside them. Returns the number of vectors that disagree (0 is a pass), or a
   negative error. *total, if not NULL, receives how many there were. */
int clarus_clm_selfcheck(const clarus_clm *m, uint32_t *total);

/* Number of leaves of the output (cells, for a table; 0 for anything else), for coverage
   reports: the entry numbers clarus_clm_record and clarus_clm_int report are below it. */
uint32_t clarus_clm_entries(const clarus_clm *m, int out);

#endif /* CLARUS_CLM_H */
