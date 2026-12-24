/*
 * pack/clm_int.h -- the layout of a compiled model. Private to src/pack.
 *
 * The loader, family filter, compiler and tests share this layout.
 * Public model access goes through pack/clm.h. See docs/FORMATS.md.
 *
 * A compiled model is a header and its tables, little-endian, 4-byte aligned, addressed by
 * offsets from the start of the blob and never by pointers. Indices between tables are element
 * numbers. A change here changes CLARUS_CLM_FORMAT.
 *
 * Compiled formats (pack/clm.h):
 *   1  a 128-byte header and the fourteen tables CLM_T_USE..CLM_T_STR; nodes are clm_node.
 *   2  the same header and tables; nodes are the bytecode of clm_v2_decode_node, the sets
 *      clm_set_v2, the checks a byte stream. A leaf's number is found by counting the leaves
 *      of every subtree the walk passes over, so it costs the size of the tree.
 *   3  format 2 with a fifteenth table, CLM_T_YES, and so a 136-byte header. CLM_T_YES holds,
 *      for every test node, the leaves of the subtree its test leads to when it holds; with it
 *      a leaf's number costs the depth of the tree.
 *   4  the same tables, with a checkpoint per 64 NODE bytes in place of per-test counts.
 *   5  NODE holds ordered rows with no jump operands. YES indexes groups of instructions.
 *   6  same as 5, with a dictionary of frequent conditions at the end of INT.
 *   7  same as 6, with two direct bit words per SET and an empty BITS table.
 *   8  same as 7, with two words per block and a byte offset per page in YES.
 *   9  same as 8, with local return IDs in NODE and shared answers in BITS.
 *  10  same as 9, with seven local features per comparison and 104 short guards.
 *  11  same as 10, with six-byte sets and a high-category map.
 *  12  same as 11, with 16-bit record offsets.
 *  13  same as 12, with shared check inputs.
 *  14  same as 8, with shared check inputs.
 *  15  same as 13, with one bit per active category in each mask.
 *
 * Layer 1.
 */
#ifndef CLARUS_CLM_INT_H
#define CLARUS_CLM_INT_H

#include "pack/clm.h"

#define CLM_MAGIC "CLMB"

enum {                      /* the tables, in the order of clm_hdr.tab                            */
    CLM_T_USE = 0,          /* clm_use        the features read, in the order the text lists them */
    CLM_T_OUT,              /* clm_out        the outputs, in the order the text defines them     */
    CLM_T_NODE,             /* ordered guards and answers since format 5, earlier trees in pre-order */
    CLM_T_SET,              /* clm_set        the sets a node may test                            */
    CLM_T_BITS,             /* uint32_t       general set payloads or local answer lists       */
    CLM_T_RECOFF,           /* record starts and one end in CLM_T_RECVAL, or none.
                               uint16_t in formats 12, 13, 15, uint32_t otherwise                   */
    CLM_T_RECVAL,           /* int16_t        the values of the pooled records                    */
    CLM_T_SHAPE,            /* clm_shape      shapes: runs of time forms                          */
    CLM_T_TFORM,            /* clarus_clm_tform  time forms                                          */
    CLM_T_STEP,             /* clm_step       the steps of the forms                              */
    CLM_T_TABLE,            /* clm_table      tables                                              */
    CLM_T_INT,              /* int32_t        the sets' loose values; table keys and cells; the
                                              checks and the short guard dictionary               */
    CLM_T_CHECK,            /* clm_check      check vectors                                       */
    CLM_T_STR,              /* char           names, each zero-terminated                         */
    CLM_T_YES,              /* uint32_t       format 3: leaves in each "yes" subtree
                                              format 4: bytecode checkpoints
                                              formats 5-15: ordered row index                    */
    CLM_T_N
};

/* The tables of formats 1 and 2: all but CLM_T_YES. */
enum { CLM_T_N_V2 = CLM_T_YES };

/* CLM_T_YES (format 3). A tree of L leaves has L - 1 tests, for every test has two branches.
   Number a tree's tests 0..L-2 in pre-order; the tests of the "yes" subtree of test k are then
   k+1 .. k+y[k]-1, where y[k] is the leaves of that subtree, and its "no" subtree begins at test
   k + y[k]. So a walk that keeps the number k of the test it stands on, and the number r of the
   first leaf below it (0 at the root), goes to k+1 on yes, and to k + y[k] with r += y[k] on
   no; at the leaf, r is the leaf's number among the tree's leaves (clm_node.no of format 1).
   The trees' runs lie one after another in the order of their outputs in CLM_T_OUT, so the run
   of a tree output begins at the sum of (c - 1) over the tree outputs before it, and the table
   holds exactly the sum over all of them. clarus_clm_open checks every y[k] against the tree. */

typedef struct clm_span {
    uint32_t off;           /* bytes from the start of the blob; a multiple of 4                  */
    uint32_t n;             /* elements                                                           */
} clm_span;

typedef struct clm_hdr {
    char     magic[4];      /* "CLMB"                                                             */
    uint32_t format;        /* CLARUS_CLM_FORMAT                                                     */
    uint32_t size;          /* bytes, header included                                             */
    uint32_t bound;         /* clarus_clm_feat_hash chained over CLM_T_USE from CLARUS_FNV_SEED         */
    clm_span tab[CLM_T_N];  /* formats 1 and 2 end after tab[CLM_T_N_V2 - 1]: their header is
                               128 bytes, and tab[CLM_T_YES] is not theirs (clm_hdr_size)          */
} clm_hdr;                  /* 136 bytes (formats 3 through 15) */

typedef struct clm_use {
    uint8_t  set;           /* feature set (model/feat_schema.h clarus_featset)                      */
    uint8_t  kind;          /* CLARUS_FK_CAT 0, CLARUS_FK_INT 1                                         */
    uint8_t  domain;        /* clarus_feat_domain; 0 for an integer                                  */
    uint8_t  reserved;
    uint32_t pos;           /* the position the compiler bound the name to                        */
    uint32_t name;          /* in CLM_T_STR                                                       */
} clm_use;                  /* 12 bytes */

enum { CLM_O_TREE_INT = 1, CLM_O_TREE_REC, CLM_O_TABLE, CLM_O_FORM, CLM_O_FIXED, CLM_O_GUARD,
       CLM_O_MATCH, CLM_O_SELECT, CLM_O_LENGTH, CLM_O_FLAG, CLM_O_COUNT, CLM_O_PLACE, CLM_O_HEIGHT, CLM_O_BAND,
       CLM_O_DURATION, CLM_O_ROWS_INT, CLM_O_ROWS_REC };

static inline bool clm_rows(unsigned type)
{
    return type == CLM_O_ROWS_INT || type == CLM_O_ROWS_REC;
}

/* A row extends the conditions of the preceding row minus its last
   condition. The final row has no conditions. For these outputs a is
   the start byte, b the first instruction ordinal in NODE, c the row
   count. Each non-final answer drops one guard, so there are 2c-1
   instructions. Each guard or answer uses its format 2 operand with
   no following jump. See docs/FORMATS.md. */
enum { CLM_ROW_STRIDE = 32, CLM_HOT_SETS = 127, CLM_SHORT_BASE = 224, CLM_SHORT_COUNT = 256 - CLM_SHORT_BASE };

/* Format 10 reserves eight tags per operator. The first seven name
   frequent features and the eighth takes a literal feature byte.
   INT ends with these three eight-byte maps and the short guards. */
enum {
    CLM_FEATURE_TAGS = 8, CLM_MAP_BYTES = 3 * CLM_FEATURE_TAGS,
    CLM_DENSE_BASE = 128 + CLM_MAP_BYTES, CLM_DENSE_COUNT = 256 - CLM_DENSE_BASE
};

/* Validate flag combinations once at each input boundary in clm_is_code.
   After that, a layout test only needs to mask the known flags. */
static inline bool clm_bit_rows(uint32_t format)
{
    return (format & CLARUS_CLM_BIT_ROWS) != 0;
}

static inline bool clm_values_format(uint32_t format)
{
    return (format & CLARUS_CLM_VALUES) != 0;
}

static inline bool clm_prefix_format(uint32_t format)
{
    return (format & CLARUS_CLM_PREFIX) != 0;
}

static inline uint32_t clm_layout(uint32_t format)
{
    return format & ~(CLARUS_CLM_GUARD_INDEX | CLARUS_CLM_TIME16 |
                      CLARUS_CLM_BIT_ROWS | CLARUS_CLM_VALUES | CLARUS_CLM_PREFIX);
}

static inline bool clm_time16(uint32_t format)
{
    return (format & CLARUS_CLM_TIME16) != 0;
}

static inline bool clm_guard_index(uint32_t format)
{
    return (format & CLARUS_CLM_GUARD_INDEX) != 0;
}

static inline bool clm_sound_format(uint32_t format)
{
    return clm_layout(format) == CLARUS_CLM_FORMAT_SOUNDS;
}

static inline bool clm_shared_checks(uint32_t format)
{
    uint32_t layout = clm_layout(format);
    return layout >= CLARUS_CLM_FORMAT_CHECKS && layout <= CLARUS_CLM_FORMAT_SOUNDS;
}

static inline bool clm_offset16(uint32_t format)
{
    uint32_t layout = clm_layout(format);
    return layout == CLARUS_CLM_FORMAT_OFF16 || layout == CLARUS_CLM_FORMAT_CHECKS ||
           layout == CLARUS_CLM_FORMAT_SOUNDS;
}

static inline bool clm_slim_format(uint32_t format)
{
    uint32_t layout = clm_layout(format);
    return layout >= CLARUS_CLM_FORMAT_SLIM && layout <= CLARUS_CLM_FORMAT_CHECKS;
}

static inline uint32_t clm_record_offset(const clm_hdr *h, uint32_t i)
{
    const void *p = (const uint8_t *)h + h->tab[CLM_T_RECOFF].off;
    return clm_offset16(h->format) ? ((const uint16_t *)p)[i] : ((const uint32_t *)p)[i];
}

static inline bool clm_dense_format(uint32_t format)
{
    uint32_t layout = clm_layout(format);
    return (layout >= CLARUS_CLM_FORMAT_DENSE && layout <= CLARUS_CLM_FORMAT_CHECKS) ||
           layout == CLARUS_CLM_FORMAT_SOUNDS;
}

static inline unsigned clm_feature_shift(uint32_t format)
{
    return clm_dense_format(format) ? 3u : 5u;
}

static inline unsigned clm_short_base(uint32_t format)
{
    return clm_dense_format(format) ? CLM_DENSE_BASE : CLM_SHORT_BASE;
}

static inline unsigned clm_dictionary_words(uint32_t format)
{
    return clm_dense_format(format) ? CLM_MAP_BYTES / 4u + CLM_DENSE_COUNT : CLM_SHORT_COUNT;
}

static inline bool clm_answer_format(uint32_t format)
{
    uint32_t layout = clm_layout(format);
    return (layout >= CLARUS_CLM_FORMAT_ANSWERS && layout <= CLARUS_CLM_FORMAT_CHECKS) ||
           layout == CLARUS_CLM_FORMAT_SOUNDS;
}

static inline bool clm_paged_format(uint32_t format)
{
    uint32_t layout = clm_layout(format);
    return layout >= CLARUS_CLM_FORMAT_PAGES && layout <= CLARUS_CLM_FORMAT_SOUNDS;
}

static inline bool clm_mask_format(uint32_t format)
{
    uint32_t layout = clm_layout(format);
    return layout >= CLARUS_CLM_FORMAT_MASKS && layout <= CLARUS_CLM_FORMAT_SOUNDS;
}

static inline bool clm_short_format(uint32_t format)
{
    uint32_t layout = clm_layout(format);
    return layout >= CLARUS_CLM_FORMAT_SHORT && layout <= CLARUS_CLM_FORMAT_SOUNDS;
}

static inline bool clm_row_format(uint32_t format)
{
    uint32_t layout = clm_layout(format);
    return layout >= CLARUS_CLM_FORMAT_ROWS && layout <= CLARUS_CLM_FORMAT_SOUNDS;
}

/* The five high bits represent the two negative categories and three
   feature sentinels. An arbitrary signed input must never alias one of
   these bits, even when it happens to have the same low six bits. */
enum { CLM_MASK_LIMIT = 59, CLM_MASK_BITS = 64 };

static inline unsigned clm_mask_bit(int32_t value)
{
    uint32_t v = (uint32_t)value;
    if (v < CLM_MASK_LIMIT)
        return v;
    if (v - 65533u <= 2u)
        return v & 63u;
    if (v + 2u < 2u)
        return v + 2u + CLM_MASK_LIMIT;
    return CLM_MASK_BITS;
}

static inline bool clm_mask_has(const uint32_t *masks, uint32_t set, int32_t value)
{
    unsigned bit = clm_mask_bit(value);
    return bit < CLM_MASK_BITS && ((masks[2u * set + bit / 32u] >> (bit % 32u)) & 1u);
}

/* Format 11 stores 32 direct low bits and up to 16 of the 32 high
   bits. The map just before the feature slots translates the upper
   half of the category space to 32..47, or 255 for an unused value. */
enum { CLM_SLIM_BYTES = 6, CLM_HIGH_BYTES = 32 };

static inline const uint8_t *clm_category_map(const clm_hdr *h, unsigned bytes)
{
    const clm_span *ints = &h->tab[CLM_T_INT];
    uint32_t first = ints->n - clm_dictionary_words(h->format) - bytes / 4u;
    return (const uint8_t *)h + ints->off + first * 4u;
}

/* Format 15 uses the upper six bits of SET.n for the number of bits
   per set. Even the largest bit index then fits in uint32_t. The
   64-byte map immediately before the feature slots translates a
   category to its bit position, or 255 for an unused category. */
enum { CLM_SET_SHIFT = 26, CLM_SET_LIMIT = 1u << CLM_SET_SHIFT };

static inline uint32_t clm_set_count(const clm_hdr *h)
{
    uint32_t n = h->tab[CLM_T_SET].n;
    return clm_sound_format(h->format) ? n & (CLM_SET_LIMIT - 1u) : n;
}

static inline bool clm_set_member(const clm_hdr *h, uint32_t set, int32_t value)
{
    const uint8_t *p = (const uint8_t *)h + h->tab[CLM_T_SET].off;
    unsigned bit = clm_mask_bit(value);
    if (clm_sound_format(h->format)) {
        if (bit >= CLM_MASK_BITS)
            return false;
        bit = clm_category_map(h, CLM_MASK_BITS)[bit];
        if (bit == 255)
            return false;
        bit += set * (h->tab[CLM_T_SET].n >> CLM_SET_SHIFT);
        return (p[bit / 8u] >> (bit & 7u)) & 1u;
    }
    if (!clm_slim_format(h->format))
        return clm_mask_has((const uint32_t *)(const void *)p, set, value);
    if (bit >= 32) {
        if (bit >= CLM_MASK_BITS)
            return false;
        bit = clm_category_map(h, CLM_HIGH_BYTES)[bit - 32u];
        if (bit >= 8u * CLM_SLIM_BYTES)
            return false;
    }
    return (p[set * CLM_SLIM_BYTES + bit / 8u] >> (bit & 7u)) & 1u;
}

typedef struct clm_row_block {
    uint32_t start;             /* byte offset of the first instruction */
    uint32_t open;              /* guards whose conditions carry into the next block */
    uint8_t  depth, minimum;    /* initial prefix length and shortest prefix after a drop */
    uint16_t skip;              /* distance to the next block with a shorter prefix */
} clm_row_block;
_Static_assert(sizeof(clm_row_block) == 12, "row block index");

/* A page spans at most 16 * 32 * 7 bytes even if every feature
   and argument needs its longest encoding. The low 12 bits of
   info locate this block relative to the page. */
typedef struct clm_page_block {
    uint32_t open, info;
} clm_page_block;
enum {
    CLM_PAGE_BLOCKS = 16, CLM_PAGE_OFFSET = 4095, CLM_PAGE_DEPTH = 31,
    CLM_DEPTH_SHIFT = 12, CLM_MIN_SHIFT = 17, CLM_SKIP_SHIFT = 22
};
_Static_assert(sizeof(clm_page_block) == 8, "paged row index");

/* A guard-indexed block has sixteen carry bits and the same info
   word. Only the end of the array is rounded up to a word boundary. */
enum { CLM_GUARD_BYTES = 6, CLM_BIT_BLOCKS = 8 };

static inline uint32_t clm_page_count(uint32_t words, bool guards)
{
    /* A page holds 16 blocks (24 or 32 words) and one base word. */
    return guards ? (words + 24u) / 25u : (words + 32u) / 33u;
}

static inline uint32_t clm_index_words(uint32_t format, uint32_t blocks)
{
    if (clm_bit_rows(format))
        return blocks + (blocks + CLM_BIT_BLOCKS - 1u) / CLM_BIT_BLOCKS;
    if (!clm_paged_format(format))
        return 3u * blocks;
    uint32_t words = clm_guard_index(format) ? (3u * blocks + 1u) / 2u : 2u * blocks;
    return words + (blocks + CLM_PAGE_BLOCKS - 1u) / CLM_PAGE_BLOCKS;
}

static inline uint32_t clm_row_words(uint32_t format, uint32_t instructions)
{
    uint32_t blocks = instructions / CLM_ROW_STRIDE + (instructions % CLM_ROW_STRIDE != 0);
    return clm_index_words(format, blocks);
}

bool clarus_clm_row_index(uint32_t format, const uint8_t *code, uint32_t len, uint8_t *dst, uint32_t words);

/* Every 1024 instructions start a new list of signed 16-bit answers.
   The offset vector and its sentinel count halfwords from the beginning
   of BITS. A two-byte ID can name every instruction in the group. */
enum { CLM_ANSWER_GROUP = 1024, CLM_DIRECT_ANSWERS = 124, CLM_ANSWER_SLOTS = 2048 };
_Static_assert(CLM_DIRECT_ANSWERS + (128 - CLM_DIRECT_ANSWERS) * 256 >= CLM_ANSWER_GROUP,
               "every answer gets a local ID");

typedef struct clm_answers {
    uint8_t *data;
    uint32_t first, used, limit, groups, count;
    uint16_t slots[CLM_ANSWER_SLOTS];
} clm_answers;

static inline uint32_t clm_answer_groups(uint32_t count)
{
    return count / CLM_ANSWER_GROUP + (count % CLM_ANSWER_GROUP != 0);
}

bool clarus_clm_answers_begin(clm_answers *a, uint32_t count, uint8_t *data, uint32_t words);
unsigned clarus_clm_intern(clm_answers *a, uint32_t ordinal, int32_t value, uint8_t *dst, uint32_t space);
bool clarus_clm_answer(const uint8_t *data, uint32_t words, uint32_t ordinal, int32_t *id);

static inline unsigned clm_answer_id(const uint8_t *code)
{
    return code[0] < CLM_DIRECT_ANSWERS ? code[0] :
           CLM_DIRECT_ANSWERS + ((unsigned)code[0] - CLM_DIRECT_ANSWERS) * 256u + code[1];
}
enum { CLM_MAX_COUNT = 8 };

static inline bool clm_tagged_blocks(unsigned type)
{
    return type == CLM_O_PLACE || type == CLM_O_HEIGHT || type == CLM_O_BAND || type == CLM_O_DURATION;
}

/* A duration program can have more than 65535 original diagnostic
   entries. Each entry after the first needs at least one trace byte.
   The length prefix and the final unconditional return cover the first. */
static inline bool clm_entry_count(unsigned type, uint32_t entries, uint32_t bytes)
{
    return entries && (type == CLM_O_DURATION ? entries <= bytes && entries <= INT32_MAX : entries <= UINT16_MAX);
}

static inline bool clm_blocks(unsigned type)
{
    return type == CLM_O_COUNT || clm_tagged_blocks(type);
}

/* The first word counts frequency rules. A nonzero high half gives
   the row count of a three-column table. Otherwise a second word
   supplies the row and column counts. Each cell names one record. */
enum { CLM_BAND_SPANS = 3 };

static inline unsigned clm_band_rules(const uint32_t *table)
{
    return table[0] & UINT16_MAX;
}

static inline unsigned clm_band_levels(const uint32_t *table)
{
    return table[0] >> 16 ? table[0] >> 16 : table[1] & UINT16_MAX;
}

static inline unsigned clm_band_columns(const uint32_t *table)
{
    return table[0] >> 16 ? CLM_BAND_SPANS : table[1] >> 16;
}

static inline unsigned clm_band_base(const uint32_t *table)
{
    return table[0] >> 16 ? 1u : 2u;
}

static inline uint32_t clm_band_words(const uint32_t *table)
{
    return clm_band_base(table) + (uint32_t)clm_band_levels(table) * clm_band_columns(table);
}

static inline uint32_t clm_band_record(const uint32_t *table, unsigned level, unsigned span)
{
    return table[clm_band_base(table) + clm_band_columns(table) * level + span];
}

/* Return true for a result and false for a signed predicate index.
   Counts reserve the first nine opcodes for literals. Ranked points use
   the low bit to separate records, signed heights or durations from tests. */
static inline bool clm_block_result(unsigned type, uint32_t *op)
{
    if (clm_tagged_blocks(type)) {
        bool result = !(*op & 1);
        *op >>= 1;
        return result;
    }
    if (*op <= CLM_MAX_COUNT)
        return true;
    *op -= CLM_MAX_COUNT + 1;
    return false;
}

enum { CLM_U_INT = 0, CLM_U_MS = 1 };       /* clm_out.unit: what the compiler held the values to */
#define CLM_NO_SET 0xFFu

/* Only compatibility tools and targeted tests can open old binary trees.
   Synthesis builds accept ordered rows, rule programs, forms and tables. */
#if defined(CLARUS_HOST_TOOL) || defined(CLARUS_LEGACY_TEST)
#define CLARUS_LEGACY_TREES 1
#endif

/* Nonzero row sources are confined to host tools. Value 1 was used
   for fused binary programs before format 5. */
enum { CLM_SOURCE_EXPECTED = 2, CLM_SOURCE_IMPORTED = 3 };

typedef struct clm_out {
    uint32_t name;          /* in CLM_T_STR                                                       */
    uint8_t  type;          /* CLM_O_*                                                            */
    uint8_t  set;           /* the feature set a tree or a keyed table reads; else CLM_NO_SET     */
    uint8_t  unit;          /* CLM_U_*                                                            */
    uint8_t  source;        /* zero for authored rows, EXPECTED for test answers                   */
    uint32_t a;             /* tree: first node. table: the table. form: first step. fixed: value */
    uint32_t b;             /* tree: node count.   table: 0.           form: step count           */
    uint32_t c;             /* tree: leaf count.   table: 0.           form: input count          */
} clm_out;                  /* 20 bytes */

enum { CLM_N_LEAF = 0, CLM_N_IN, CLM_N_LT, CLM_N_EQ, CLM_N_SHORT = 255 };

/* A guarded result in format 3. a and b locate a run of INT words,
   c counts diagnostic entries. Only the first 'terms' tests affect
   the value. Optional extra tests distinguish equal-valued entries.
   The truth bits index a byte per diagnostic entry combination. */
enum { CLM_G_NE = CLM_N_EQ + 1, CLM_G_HIGH_LT, CLM_G_MAX = 4 };
typedef struct clm_guard {
    uint8_t feat, op;
    uint16_t arg;        /* unsigned for sets and HIGH_LT, otherwise a signed literal */
} clm_guard;
_Static_assert(sizeof(clm_guard) == 4, "one INT word per dictionary guard");

/* The input stays signed even for a cut point above INT16_MAX. */
static inline bool clm_compare(const clm_guard *g, int32_t value)
{
    int32_t arg = (int16_t)g->arg;
    return g->op == CLM_N_LT ? value < arg : g->op == CLM_N_EQ ? value == arg :
           g->op == CLM_G_HIGH_LT ? value < g->arg : value != arg;
}

/* SELECT, LENGTH, FLAG, COUNT and PLACE use the same predicates as GUARD and choose
   the first matching result. A second list is consulted only
   for diagnostic entry numbers, including distinct equal-valued leaves. */
enum { CLM_SELECT_MAX = 16, CLM_STREAM = 128, CLM_TEST_ID = 127 };
typedef struct clm_select {
    uint8_t terms, total, rules, traces;
} clm_select;

/* A zero rule byte introduces a second word. The first two bytes
   of each word give the low and high parts of the two test counts.
   Extended operands carry a 15-bit index and a high negation bit. */
typedef struct clm_select_ext {
    clm_select base;
    uint8_t terms_hi, total_hi;
    uint16_t rules;
} clm_select_ext;

_Static_assert(sizeof(clm_select_ext) == 8, "extended selector layout");
enum { CLM_EXT_SIGN = 32768, CLM_EXT_ID = CLM_EXT_SIGN - 1 };

static inline unsigned clm_header_words(const clm_select *p)
{
    return p->rules ? 1u : 2u;
}

static inline unsigned clm_rule_count(const clm_select *p)
{
    return p->rules ? p->rules : ((const clm_select_ext *)(const void *)p)->rules;
}

static inline unsigned clm_test_count(const clm_select *p)
{
    if (p->rules)
        return p->total;
    return p->total + 256u * ((const clm_select_ext *)(const void *)p)->total_hi;
}

typedef struct clm_case {
    uint16_t mask, bits;
    uint32_t result;
} clm_case;

_Static_assert(sizeof(clm_select) == 4 && sizeof(clm_case) == 8, "selector layout");

static inline unsigned clm_select_words(const clm_select *p)
{
    return 1u + p->total + 2u * (p->rules + p->traces);
}

static inline const clm_guard *clm_select_tests(const clm_select *p)
{
    return (const clm_guard *)(const void *)(p + clm_header_words(p));
}

/* The old mask layout has at most 16 tests. Narrow clause streams
   use bit 7 of terms as a marker. Wide streams store both counts
   verbatim above 128 total tests. At exactly 128 synthesis and total
   tests use (0,128), since (128,128) already means 0 synthesis tests. */
static inline bool clm_wide(const clm_select *p)
{
    return p->rules && (p->total > CLM_STREAM || (p->total == CLM_STREAM && !p->terms));
}

static inline bool clm_streamed(const clm_select *p)
{
    return !p->rules || (p->terms & CLM_STREAM) || clm_wide(p);
}

static inline unsigned clm_terms(const clm_select *p)
{
    if (!p->rules)
        return p->terms + 256u * ((const clm_select_ext *)(const void *)p)->terms_hi;
    if (clm_wide(p))
        return p->total == CLM_STREAM ? CLM_STREAM : p->terms;
    return p->terms & CLM_TEST_ID;
}

/* Each clause lists just the tests it needs. Narrow streams give
   each predicate seven bits and negate it in bit 7. Wide synthesis
   clauses precede their byte IDs with one negation bit per new test.
   Wide diagnostic clauses use only positive predicates. The record
   number follows each synthesis clause. The second list is in entry
   order, so its first matching clause supplies the diagnostic ID.
   The output's c field counts these clauses. The redundant traces
   byte is zero for counts above 255, up to 65535. */
static inline const uint8_t *clm_clauses(const clm_select *p)
{
    return (const uint8_t *)(const void *)(clm_select_tests(p) + clm_test_count(p));
}

/* A literal count is 0..128. Larger bytes copy the low nibble's
   number of tests from the previous clause, followed by 0..7 new
   tests. Compare indices and polarity. */
static inline unsigned clm_clause_prefix(unsigned tag)
{
    return tag > CLM_STREAM ? tag & 15u : 0;
}

static inline unsigned clm_clause_suffix(unsigned tag)
{
    return tag > CLM_STREAM ? (tag >> 4) & 7u : tag;
}

static inline const clm_case *clm_cases(const clm_select *p)
{
    return (const clm_case *)(const void *)(clm_select_tests(p) + clm_test_count(p));
}

/* Both lists end in an unconditional case, checked on load. */
static inline unsigned clm_choose(const clm_case *rows, unsigned bits)
{
    unsigned i = 0;
    while ((bits & rows[i].mask) != rows[i].bits)
        i++;
    return i;
}

typedef struct clm_result {
    uint8_t yes, no, terms, total;
} clm_result;

_Static_assert(sizeof(clm_guard) == 4 && sizeof(clm_result) == 4, "one word per guard");

/* Only for 1 <= total <= CLM_G_MAX. */
static inline unsigned clm_guard_words(unsigned total)
{
    return 1u + total + ((1u << total) + 3u) / 4u;
}

static inline const clm_guard *clm_guards(const clm_result *p)
{
    return (const clm_guard *)(const void *)(p + 1);
}

static inline const uint8_t *clm_guard_entries(const clm_result *p)
{
    return (const uint8_t *)(clm_guards(p) + p->total);
}

/* A tree in pre-order: the node after a test is where the walk goes when the test holds, and
   `no` is where it goes when it does not. Both lie after the test, so a walk only goes forward. */
typedef struct clm_node {
    uint8_t  op;            /* CLM_N_*                                                            */
    uint8_t  reserved;
    uint16_t feat;          /* test: the feature's position in the tree's set                     */
    int32_t  arg;           /* IN: the set.  LT: the threshold.  EQ: the value.
                               LEAF: the integer, or the record                                   */
    uint32_t no;            /* test: the node taken when the test fails, as a node number of the
                               whole table.  LEAF: its number among the tree's leaves             */
} clm_node;                 /* 12 bytes */

/* A set of feature values (format 1): the values 0..nbits-1 by a bit each, any others loose. */
typedef struct clm_set {
    uint32_t nbits;
    uint32_t bits;          /* first word in CLM_T_BITS; (nbits + 31) / 32 words                  */
    uint32_t nloose;
    uint32_t loose;         /* first value in CLM_T_INT                                           */
} clm_set;                  /* 16 bytes */

/* A set of feature values (format 2): (nbits + 31) / 32 bitset words at CLM_T_BITS[bits],
   followed immediately by nloose int32_t loose values stored in CLM_T_BITS. */
typedef struct clm_set_v2 {
    uint16_t nbits;
    uint16_t nloose;
    uint32_t bits;
} clm_set_v2;               /* 8 bytes */

/* Nine bits select the ordered anchors, seven the position. Repeated
   anchors carry a signed millisecond displacement. Distinct anchors
   carry a percentage or an exact small fraction with a -1..1 ms shift. */
enum { CLM_TIME_ANCHORS = 24, CLM_TIME_RATIOS = 9 };
static const uint8_t clm_time_ratio[CLM_TIME_RATIOS][2] = {
    { 1, 2 }, { 1, 3 }, { 2, 3 }, { 1, 4 }, { 3, 4 },
    { 1, 5 }, { 2, 5 }, { 3, 5 }, { 4, 5 }
};

static inline bool clm_decode_time(uint16_t code, clarus_clm_tform *f)
{
    unsigned pair = code >> 7, pos = code & 127u;
    f->a = (uint8_t)(pair / CLM_TIME_ANCHORS);
    f->b = (uint8_t)(pair % CLM_TIME_ANCHORS);
    if (f->a == f->b) {
        f->num = 0;
        f->den = 1;
        f->offset = (int32_t)pos - 64;
    } else if (pos <= 100) {
        if (!pos)
            return false;
        f->num = (uint8_t)pos;
        f->den = 100;
        f->offset = 0;
    } else {
        pos -= 101;
        f->num = clm_time_ratio[pos / 3][0];
        f->den = clm_time_ratio[pos / 3][1];
        f->offset = (int32_t)(pos % 3) - 1;
    }
    return true;
}

/* When every shape is a single point the shape number is its index. */
static inline uint32_t clm_shape_count(const clm_hdr *h)
{
    uint32_t n = h->tab[CLM_T_SHAPE].n;
    return !n && clm_time16(h->format) ? h->tab[CLM_T_TFORM].n : n;
}

typedef struct clm_shape {
    uint32_t first;         /* in CLM_T_TFORM                                                     */
    uint32_t count;         /* at most CLARUS_CLM_SHAPE_MAX                                          */
} clm_shape;                /* 8 bytes */

#define CLM_NO_FEAT 0xFFFFu

/* A table: n1 rows by max(n2, 1) columns of int32, row after row. The keys of each axis are
   in ascending order. */
typedef struct clm_table {
    uint32_t n1, k1;        /* row keys: how many, and the first in CLM_T_INT                     */
    uint32_t n2, k2;        /* column keys; n2 == 0 for a table with one key                      */
    uint32_t val;           /* the first cell in CLM_T_INT                                        */
    uint16_t f1, f2;        /* the features that key it as an output: positions in the output's
                               set, or CLM_NO_FEAT                                                */
} clm_table;                /* 24 bytes */

enum { CLM_F_SCALE = 1, CLM_F_ADD, CLM_F_CLAMP, CLM_F_SELECT, CLM_F_LOOKUP, CLM_F_DSCALE };
enum { CLM_A_NONE = 0, CLM_A_CONST, CLM_A_ARG, CLM_A_ACC, CLM_A_TABLE };

typedef struct clm_opnd {
    uint8_t  kind;          /* CLM_A_*                                                            */
    uint8_t  neg;           /* 1: the operand's value is negated                                  */
    uint16_t reserved;
    int32_t  v;             /* CONST: the value.  ARG: which input.  TABLE: which table           */
} clm_opnd;                 /* 8 bytes */

/* One step of a form, on the running value x:
     SCALE   x = trunc(x * o[0] / o[1])
     ADD     x = x + o[0]
     CLAMP   x = max(o[0], min(o[1], x))
     SELECT  x = o[0] < o[1] ? o[2] : o[3]
     LOOKUP  x = table o[0] at key o[1], or at keys o[1], o[2]
     DSCALE  x = x * o[0] / 10^o[1], rounded to the nearest whole number, halves away from 0;
             o[1] is a written number from 0 to 9 (the later lineage's decimal fractions)        */
typedef struct clm_step {
    uint8_t  op;            /* CLM_F_*                                                            */
    uint8_t  reserved[3];
    clm_opnd o[4];
} clm_step;                 /* 36 bytes */

#define CLM_NO_ENTRY 0xFFFFFFFFu

/* A check vector. For a tree or a table the inputs are n pairs (position, value) in CLM_T_INT
   and every feature not named is 0; for a form they are its n inputs. */
typedef struct clm_check {
    uint32_t out;
    uint32_t first;         /* INT index for format 1, CHECK byte offset when reading bytecode     */
    uint32_t n;
    int32_t  want;          /* the integer, or the record                                         */
    uint32_t entry;         /* the entry the answer must come from, or CLM_NO_ENTRY               */
} clm_check;                /* 20 bytes */

_Static_assert(sizeof(clm_hdr) == 136, "clm_hdr layout");
_Static_assert(sizeof(clm_use) == 12, "clm_use layout");
_Static_assert(sizeof(clm_out) == 20, "clm_out layout");
_Static_assert(sizeof(clm_node) == 12, "clm_node layout");
_Static_assert(sizeof(clm_set) == 16, "clm_set layout");
_Static_assert(sizeof(clm_set_v2) == 8, "clm_set_v2 layout");
_Static_assert(sizeof(clm_shape) == 8, "clm_shape layout");
_Static_assert(sizeof(clm_table) == 24, "clm_table layout");
_Static_assert(sizeof(clm_opnd) == 8, "clm_opnd layout");
_Static_assert(sizeof(clm_step) == 36, "clm_step layout");
_Static_assert(sizeof(clm_check) == 20, "clm_check layout");
_Static_assert(sizeof(clarus_clm_tform) == 8, "clarus_clm_tform layout");

/* The size of one element of each table (format 1). */
static const uint8_t clm_elem[CLM_T_N] = {
    sizeof(clm_use), sizeof(clm_out), sizeof(clm_node), sizeof(clm_set), sizeof(uint32_t),
    sizeof(uint32_t), sizeof(int16_t), sizeof(clm_shape), sizeof(clarus_clm_tform), sizeof(clm_step),
    sizeof(clm_table), sizeof(int32_t), sizeof(clm_check), 1, sizeof(uint32_t)
};

static inline bool clm_has_ranks(uint32_t format)
{
    uint32_t layout = clm_layout(format);
    return layout >= CLARUS_CLM_FORMAT && layout <= CLARUS_CLM_FORMAT_SOUNDS;
}

/* Formats 2 onwards use bytecode, clm_set_v2 and a byte stream of checks. */
static inline bool clm_is_code(uint32_t format)
{
    if (format >= CLARUS_CLM_FORMAT_V2 && format <= CLARUS_CLM_FORMAT_SOUNDS)
        return true;
    if (!clm_shared_checks(format))
        return false;
    if (clm_bit_rows(format))
        return clm_guard_index(format) && clm_dense_format(format);
    return !clm_values_format(format) && !clm_prefix_format(format);
}

/* The bytes of the header of a blob of this format, and the tables it has. */
static inline uint32_t clm_hdr_size(uint32_t format)
{
    return clm_has_ranks(format) ? (uint32_t)sizeof(clm_hdr)
                                 : (uint32_t)(sizeof(clm_hdr) - sizeof(clm_span));
}

static inline int clm_tables(uint32_t format)
{
    return clm_has_ranks(format) ? CLM_T_N : CLM_T_N_V2;
}

/* Fixed element sizes. Use clm_table_bytes for a complete table. */
static inline uint8_t clm_elem_size(uint32_t format, int t)
{
    if (clm_is_code(format)) {
        if (t == CLM_T_NODE || t == CLM_T_CHECK || (t == CLM_T_SET && clm_sound_format(format)))
            return 1;
        if (t == CLM_T_SET)
            return clm_slim_format(format) ? CLM_SLIM_BYTES : (uint8_t)sizeof(clm_set_v2);
        if ((t == CLM_T_SHAPE || t == CLM_T_TFORM) && clm_time16(format))
            return 2;
        if (t == CLM_T_RECOFF && clm_offset16(format))
            return 2;
    }
    return clm_elem[t];
}

static inline uint64_t clm_table_bytes(uint32_t format, int t, uint32_t n)
{
    if (t == CLM_T_SET && clm_sound_format(format)) {
        uint32_t bits = (n & (CLM_SET_LIMIT - 1u)) * (n >> CLM_SET_SHIFT);
        return (bits + 7u) / 8u;
    }
    return (uint64_t)n * clm_elem_size(format, t);
}

/* ---- format 2 bytecode helpers --------------------------------------------------------------- */

static inline uint32_t clm_zz_encode(int32_t v)
{
    return v < 0 ? ((~(uint32_t)v) << 1) | 1u : ((uint32_t)v) << 1;
}

static inline int32_t clm_zz_decode(uint32_t u)
{
    return (int32_t)((u >> 1) ^ (0u - (u & 1u)));
}

/* Reads an unsigned LEB128 32-bit integer from buf[*pos..end). Returns false on truncation or overflow. */
static inline bool clm_read_uleb(const uint8_t *buf, uint32_t end, uint32_t *pos, uint32_t *out)
{
    uint32_t p = *pos, v = 0;

    for (unsigned shift = 0; shift < 35; shift += 7) {
        uint8_t b;

        if (p >= end)
            return false;
        b = buf[p++];
        if (shift == 28 && (b & 0xF0u) != 0)
            return false;
        v |= (uint32_t)(b & 0x7Fu) << shift;
        if ((b & 0x80u) == 0) {
            *pos = p;
            *out = v;
            return true;
        }
    }
    return false;
}

/* The engine validates and replays the same check stream that the host
   dumps. The feature list, when present, stays in the read-only blob. */
typedef struct clm_vectors {
    const uint8_t *data, *keys;
    uint32_t len, at, count, n;
} clm_vectors;

enum { CLM_SAME_KEYS = 1, CLM_PRIOR_VALUES = 2 };

/* Give the common missing-feature sentinel a one-byte code. Swapping
   with the zigzag code for -64 keeps all signed values representable. */
static inline uint32_t clm_check_code(uint32_t v)
{
    return v == 131070 ? 127 : v == 127 ? 131070 : v;
}

bool clarus_clm_vectors_begin(const clm_hdr *h, clm_vectors *r);
bool clarus_clm_vector(const clm_hdr *h, clm_vectors *r, clm_check *c, int32_t *feat);

static inline bool clm_check_arg(const clm_vectors *r, bool form, uint32_t j, uint32_t *at,
                                 uint32_t limit, uint32_t *pos, int32_t *value)
{
    uint32_t u;
    if (r->keys)
        *pos = r->keys[j];
    else if (form)
        *pos = j;
    else if (*at < limit)
        *pos = r->data[(*at)++];
    else
        return false;
    if (!clm_read_uleb(r->data, limit, at, &u))
        return false;
    *value = clm_zz_decode(r->keys ? clm_check_code(u) : u);
    return true;
}

/* A tagged trace appends a positive predicate, then emits zero
   or more successive clauses, dropping one test after each clause. */
static inline bool clm_trace_step(const uint8_t *code, uint32_t end, uint32_t *at,
                                  unsigned *id, unsigned *drop)
{
    uint32_t op;
    if (!clm_read_uleb(code, end, at, &op))
        return false;
    *id = op >> 2;
    *drop = op & 3;
    if (*drop == 3) {
        if (*at >= end)
            return false;
        *drop += code[(*at)++];
    }
    return true;
}

/* Literal answers in ordered programs, family columns and legacy
   bytecode use the same encoding. The caller has consumed tag < 128. */
static inline bool clm_literal(const uint8_t *code, uint32_t end, uint32_t *pos,
                               uint8_t b0, int32_t *arg)
{
    uint32_t p = *pos;
    int32_t v;

    if (b0 < 0x30u) {
        v = (int32_t)b0;
    } else if (b0 < 0x7Du) {
        if (p >= end)
            return false;
        v = 48 + (((int32_t)(b0 - 0x30u) << 8) | (int32_t)code[p++]);
    } else if (b0 == 0x7Du) {
        if (end - p < 2)
            return false;
        v = (int32_t)(int16_t)((uint16_t)code[p] | ((uint16_t)code[p + 1] << 8));
        p += 2;
    } else if (b0 == 0x7Eu) {
        if (end - p < 2)
            return false;
        v = (int32_t)((uint32_t)code[p] | ((uint32_t)code[p + 1] << 8));
        p += 2;
    } else {
        if (end - p < 4)
            return false;
        v = (int32_t)((uint32_t)code[p] | ((uint32_t)code[p + 1] << 8) |
                      ((uint32_t)code[p + 2] << 16) | ((uint32_t)code[p + 3] << 24));
        p += 4;
    }
    *arg = v;
    *pos = p;
    return true;
}

/*
 * Decodes one format 2 tree node at code[pos..end).
 *   Leaf:     (b0 & 0x80) == 0:
 *               0x00..0x2F             -> 0..47 (1 byte)
 *               0x30..0x7C + b1        -> 48..19759 (2 bytes)
 *               0x7D + int16_t LE      -> -32768..32767 (3 bytes)
 *               0x7E + uint16_t LE     -> 0..65535 (3 bytes)
 *               0x7F + int32_t LE      -> full int32_t (5 bytes)
 *   Internal: (b0 & 0x80) != 0:
 *               bits 5..6: 0=IN, 1=LT, 2=EQ (3 invalid)
 *               bits 0..4: feat if < 31, else 31 followed by uint8_t feat
 *               arg:       uleb128 (IN) or zigzag uleb128 (LT, EQ)
 *               jump:      uleb128(yes_bytes - 1); yes starts at *next, no at *no_pos = *next + jump + 1.
 */
static inline bool clm_v2_decode_node(const uint8_t *code, uint32_t end, uint32_t pos,
                                      uint8_t *op, uint16_t *feat, int32_t *arg,
                                      uint32_t *next, uint32_t *no_pos)
{
    uint8_t b0;
    uint32_t p;

    if (pos >= end)
        return false;
    b0 = code[pos];
    p = pos + 1;
    if ((b0 & 0x80u) == 0) {
        if (!clm_literal(code, end, &p, b0, arg))
            return false;
        *op = CLM_N_LEAF;
        *feat = 0;
        *next = p;
        *no_pos = p;
        return true;
    }
    {
        unsigned opc = (b0 >> 5) & 3u;
        uint16_t f = (uint16_t)(b0 & 0x1Fu);
        uint32_t u = 0, j = 0;

        if (opc == 3u)
            return false;
        if (f == 31u) {
            if (p >= end)
                return false;
            f = code[p++];
        }
        if (!clm_read_uleb(code, end, &p, &u) || !clm_read_uleb(code, end, &p, &j))
            return false;
        if (end - p < 2 || j > end - p - 2)
            return false;
        *op = (uint8_t)(opc + 1u);
        *feat = f;
        *arg = opc == 0 ? (int32_t)u : clm_zz_decode(u);
        *next = p;
        *no_pos = p + j + 1u;
        return true;
    }
}

/* Read one ordered condition or answer. Literals share the format 2
   decoder. A condition ends immediately after its argument. */
static inline bool clm_row_token(uint32_t format, const uint8_t *code, uint32_t end, uint32_t *pos,
                                uint8_t *op, uint16_t *feat, int32_t *arg)
{
    if (*pos >= end)
        return false;
    uint8_t tag = code[*pos];
    if (tag < 128) {
        if (clm_answer_format(format)) {
            unsigned width = 1u + (tag >= CLM_DIRECT_ANSWERS);
            if (width > end - *pos)
                return false;
            *op = CLM_N_LEAF;
            *feat = 0;
            *arg = (int32_t)clm_answer_id(code + *pos);
            *pos += width;
            return true;
        }
        *op = CLM_N_LEAF;
        *feat = 0;
        (*pos)++;
        return clm_literal(code, end, pos, tag, arg);
    }
    (*pos)++;
    if (tag >= clm_short_base(format)) {
        *op = CLM_N_SHORT;
        *feat = tag - clm_short_base(format);
        *arg = 0;
        return true;
    }
    unsigned shift = clm_feature_shift(format);
    unsigned mask = (1u << shift) - 1u;
    *op = (uint8_t)(1u + ((tag - 128u) >> shift));
    *feat = (uint16_t)(tag & mask);
    if (*feat == mask) {
        if (*pos >= end)
            return false;
        *feat = code[(*pos)++];
    }
    uint32_t value;
    if (!clm_read_uleb(code, end, pos, &value))
        return false;
    *arg = *op == CLM_N_IN ? (int32_t)value : clm_zz_decode(value);
    return true;
}

/* In a bit-packed section, NODE starts with the sizes below and one
   descriptor per group of 1024 instructions. Three streams follow:
   one bit per instruction, guard codes and local answer IDs. */
typedef struct clm_bit_header {
    uint32_t count, guard_bits, answer_bits;
} clm_bit_header;

typedef struct clm_bit_group {
    uint32_t bias;         /* answer bit position minus width times its global rank */
    uint16_t first_set;    /* first new mask expected in this group */
    uint8_t width, extra;
} clm_bit_group;
_Static_assert(sizeof(clm_bit_header) == 12 && sizeof(clm_bit_group) == 8, "bit-packed rows");

enum { CLM_BIT_OFFSET = 0xffffffu, CLM_SYMBOLS = 208, CLM_CODE_BYTES = CLM_SYMBOLS / 2 };
typedef struct clm_codes {
    uint16_t decode[256];
    uint8_t prefix[CLM_SYMBOLS];
} clm_codes;

static inline uint32_t clm_prefix_bytes(uint32_t format)
{
    return clm_prefix_format(format) ? 256u * sizeof(uint16_t) : 0;
}

bool clarus_clm_codes(clm_codes *book, const uint8_t *lengths);
bool clarus_clm_lengths(const uint8_t *data, uint8_t *lengths);
unsigned clarus_clm_symbol(uint8_t tag, uint32_t first_set, uint32_t *value);


/* Only the current group's answer IDs need buffering. The exact widths
   are known once all its values have been interned. */
typedef struct clm_values {
    uint8_t *pool;
    uint32_t used, end, plain;
    uint16_t slots[CLM_ANSWER_SLOTS];
    int16_t value[CLM_ANSWER_GROUP];
    uint16_t freq[CLM_ANSWER_GROUP], order[CLM_ANSWER_GROUP], rank[CLM_ANSWER_GROUP];
} clm_values;

typedef struct clm_bit_writer {
    clm_bit_header header;
    clm_values *values;
    const clm_codes *codes;
    uint32_t plain_guards;
    uint8_t *groups, *shape, *guards, *answers;
    uint32_t ordinal, gp, ap, rank, first_set, next_set, used, distinct;
    uint16_t ids[CLM_ANSWER_GROUP];
} clm_bit_writer;
bool clarus_clm_values_begin(clm_bit_writer *w, clm_values *v, uint8_t *pool, uint32_t words);
bool clarus_clm_value(const uint8_t *code, const uint8_t *pool, uint32_t words,
                      uint32_t ordinal, uint32_t rank, int32_t *id);
uint32_t clarus_clm_bit_size(const clm_bit_header *header);
bool clarus_clm_bit_begin(clm_bit_writer *w, uint8_t *dst, uint32_t size, clm_bit_header header,
                          const clm_codes *book);
bool clarus_clm_bit_put(clm_bit_writer *w, uint8_t tag, uint16_t feat, uint32_t value);

/* The family filter supplies guard tags and three operand columns in
   encounter order. The opcode column also contains feature escapes. */
typedef struct clm_guard_columns {
    const uint8_t *ops, *const *args;
    const uint32_t *sizes;
    uint32_t remaining, nops, at[3], next_set;
} clm_guard_columns;

static inline bool clm_column_guard(clm_guard_columns *g, unsigned shift, uint8_t *tag,
                                    uint8_t *feat, uint32_t *arg)
{
    if (!g->remaining || !g->nops || *g->ops < 128)
        return false;
    g->remaining--;
    g->nops--;
    *tag = *g->ops++;
    *feat = 0;
    *arg = 0;
    unsigned k = (*tag - 128u) >> shift;
    if (k >= 3)
        return true;
    unsigned mask = (1u << shift) - 1u;
    if ((*tag & mask) == mask) {
        if (!g->nops)
            return false;
        g->nops--;
        *feat = *g->ops++;
    }
    if (!clm_read_uleb(g->args[k], g->sizes[k], &g->at[k], arg))
        return false;
    /* The first use of a new mask is encoded as 127. Larger IDs
       refer to previously numbered masks and are biased by one. */
    if (!k && *arg >= CLM_HOT_SETS)
        *arg = *arg == CLM_HOT_SETS ? g->next_set++ : *arg - 1;
    return true;
}

bool clarus_clm_bit_columns(clm_bit_writer *w, clm_answers *answers, const uint8_t *shape,
                            const uint8_t *values, uint32_t nvalues, clm_guard_columns *guards);
/* The row reader requires a checked layout and prefix table. The
   compiler and compatibility tests can also inspect standalone tokens. */
bool clarus_clm_bit_row(const clm_hdr *h, uint32_t ordinal, uint32_t rank, uint32_t *pos,
                        uint8_t *tag, uint16_t *feat, int32_t *arg);
bool clarus_clm_bit_token(uint32_t format, const uint8_t *code, uint32_t size, uint32_t ordinal,
                          uint32_t rank, uint32_t *pos, uint8_t *tag, uint16_t *feat, int32_t *arg);

/* Attribute the rounded stream prefixes and directory to consecutive
   outputs so the reported byte counts add up to the exact NODE size. */
static inline uint32_t clm_bit_start(uint32_t format, const clm_bit_header *p, const clm_out *o)
{
    if (!o->b)
        return 0;
    uint32_t g = o->b / CLM_ANSWER_GROUP;
    const clm_bit_group *groups = (const clm_bit_group *)(const void *)(p + 1);
    uint32_t rank = (o->b + (o->a >> 24)) / 2u;
    uint32_t ap = groups[g].bias + rank * groups[g].width;
    return sizeof *p + clm_prefix_bytes(format) + (g + 1u) * sizeof *groups + (o->b + 7u) / 8u +
           ((o->a & CLM_BIT_OFFSET) + 7u) / 8u + ap / 8u + (ap % 8u != 0);
}

/* Indexing only needs the token kind. Execution, validation and source
   inspection also need its operands. Short guards are never recursive. */
static inline bool clm_read_row(const clm_hdr *h, uint32_t ordinal, uint32_t rank, uint32_t *pos,
                                uint8_t *op, uint16_t *feat, int32_t *arg)
{
    const uint8_t *base = (const uint8_t *)h;
    const uint8_t *code = base + h->tab[CLM_T_NODE].off;
    uint32_t start = *pos;
    uint8_t tag;
    if (clm_bit_rows(h->format)) {
        if (!clarus_clm_bit_row(h, ordinal, rank, pos, &tag, feat, arg))
            return false;
        if (!tag) {
            *op = CLM_N_LEAF;
            return true;
        }
        if (tag >= CLM_DENSE_BASE) {
            *op = CLM_N_SHORT;
            *feat = tag - CLM_DENSE_BASE;
        } else {
            *op = 1u + ((tag - 128u) >> 3);
        }
    } else {
        if (!clm_row_token(h->format, code, h->tab[CLM_T_NODE].n, pos, op, feat, arg))
            return false;
        tag = code[start];
    }
    if (clm_answer_format(h->format) && *op == CLM_N_LEAF) {
        const uint8_t *pool = base + h->tab[CLM_T_BITS].off;
        uint32_t words = h->tab[CLM_T_BITS].n;
        return clarus_clm_answer(pool, words, ordinal, arg);
    }
    const clm_span *ints = &h->tab[CLM_T_INT];
    if (*op == CLM_N_SHORT) {
        if (!clm_short_format(h->format) || ints->n < clm_dictionary_words(h->format))
            return false;
        const clm_guard *table = (const clm_guard *)(const void *)(base + ints->off);
        const clm_guard *g = table + (ints->n - (256u - clm_short_base(h->format))) + *feat;
        if (g->op < CLM_N_IN || g->op > CLM_N_EQ)
            return false;
        *feat = g->feat;
        *op = g->op;
        *arg = g->op == CLM_N_IN ? g->arg : (int16_t)g->arg;
    } else if (clm_dense_format(h->format) && *op != CLM_N_LEAF) {
        unsigned slot = tag - 128u;
        if (ints->n < clm_dictionary_words(h->format))
            return false;
        if (slot % CLM_FEATURE_TAGS != CLM_FEATURE_TAGS - 1)
            *feat = base[ints->off + 4u * (ints->n - clm_dictionary_words(h->format)) + slot];
    }
    return true;
}

/* Count instructions and leaves in validated code[start..end). Both
   endpoints must be instruction boundaries. Format 2 scans whole
   subtrees and format 4 scans a short run from a checkpoint. */
static inline void clm_v2_count_subtree(const uint8_t *code, uint32_t start, uint32_t end,
                                        uint32_t *out_nodes, uint32_t *out_leaves)
{
    uint32_t p = start, nodes = 0, leaves = 0;

    while (p < end) {
        uint8_t b0 = code[p++];

        nodes++;
        if ((b0 & 0x80u) == 0) {
            leaves++;
            if (b0 < 0x30u)
                ;
            else if (b0 < 0x7Du)
                p += 1;
            else if (b0 < 0x7Fu)
                p += 2;
            else
                p += 4;
        } else {
            if ((b0 & 0x1Fu) == 31u)
                p++;
            while (p < end && (code[p++] & 0x80u) != 0)
                ;
            while (p < end && (code[p++] & 0x80u) != 0)
                ;
        }
    }
    if (out_nodes != NULL)
        *out_nodes = nodes;
    if (out_leaves != NULL)
        *out_leaves = leaves;
}

/* Format 4 indexes the instruction covering each 64-byte boundary.
   The low four bits are the distance back to its start (an instruction
   occupies at most twelve bytes). The rest count preceding leaves in
   this output. Different outputs can begin in the same block. */
enum { CLM_RANK_STRIDE = 64 };

static inline uint32_t clm_rank_words(uint32_t bytes)
{
    return bytes / CLM_RANK_STRIDE + (bytes % CLM_RANK_STRIDE != 0);
}

static inline bool clm_rank_boundary(uint32_t start, uint32_t end)
{
    return (0u - start) % CLM_RANK_STRIDE < end - start;
}

static inline uint32_t clm_rank_word(uint32_t start, uint32_t leaves)
{
    return (leaves << 4) | ((0u - start) % CLM_RANK_STRIDE);
}

/* For a validated model, count only the short run before pos. If this
   output started after the boundary, count from its root instead. */
static inline uint32_t clm_rank_at(const uint8_t *code, const uint32_t *index,
                                   uint32_t root, uint32_t pos)
{
    uint32_t block = pos / CLM_RANK_STRIDE;
    uint32_t start = block * CLM_RANK_STRIDE, rank = 0, tail;
    if (start > root) {
        uint32_t word = index[block];
        start -= word & 15u;
        rank = word >> 4;
    } else {
        start = root;
    }
    clm_v2_count_subtree(code, start, pos, NULL, &tail);
    return rank + tail;
}

#endif /* CLARUS_CLM_INT_H */
