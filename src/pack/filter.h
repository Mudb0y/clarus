/*
 * pack/filter.h -- invertible section codecs for bundled embedded language packs.
 *
 * The build tool (tools/datac/dc_filter.c) transforms structured pack sections into more
 * compressible streams for the LZ and instruction coders. The runtime (src/pack/filter.c) reverses
 * the transform once per section. Sibling locales can share a compressed chunk
 * while expanding their own instruction streams independently.
 *
 * Layer 1.
 */
#ifndef CLARUS_PACK_FILTER_H
#define CLARUS_PACK_FILTER_H

#include "base/base.h"
#include "pack/pack.h"

#define CLARUS_PK_FILT_MAGIC "CF01"
#define CLARUS_PK_WORD_MAGIC "CF02"
enum { WORD_TRAILER = 24, WORD_PAIR_HEADER = 8 + 2 * 9 };

/* Restore shared spelling columns in the temporary LZ output.
   The remaining CF01 pool is then safe to read or defer as usual. */
int clarus_pk_restore_words_in(uint8_t *src, size_t *length, uint8_t *pool, size_t bytes,
                              const clarus_pack *wanted);
static inline int clarus_pk_restore_words(uint8_t *src, size_t *length)
{
    return clarus_pk_restore_words_in(src, length, NULL, 0, NULL);
}

/* INT columns for pitch and band programs. META also carries the
   literal bytes between consecutive programs. */
enum {
    PC_META, PC_FEATURE, PC_TEST, PC_ARG_LOW, PC_ARG_HIGH,
    PC_OP, PC_VALUE, PC_HEIGHT_LOW, PC_HEIGHT_HIGH, PC_ID,
    PC_SKIP, PC_TRACE, PC_DROP, PC_LONG_DROP, PC_COLUMNS
};

/* Count of zero bytes preceding the nonempty META column length. */
enum {
    PC_LAYOUT_EXPLICIT, PC_LAYOUT_PAIRED, PC_LAYOUT_JOINED, PC_LAYOUT_RELATIVE,
    PC_LAYOUT_SHORT_DROPS
};
/* Smaller tokens are zigzag byte offsets into the current synthesis run. */
enum { PC_REF_LITERAL = 32768 };

/* Two bits per marker. A closing marker either shares the preceding
   return or carries its own. Opening markers include the polarity. */
enum { PC_CLOSE, PC_RETURN, PC_OPEN, PC_OPEN_NEGATED };

enum {
    CLARUS_PK_CODEC_RAW      = 0,
    CLARUS_PK_CODEC_CLM2     = 1,
    CLARUS_PK_CODEC_TABLE_V2 = 2,
    CLARUS_PK_CODEC_LEX_V2   = 3,
    CLARUS_PK_CODEC_TREE     = 4,
    CLARUS_PK_CODEC_LEX_RULES = 5,
    CLARUS_PK_CODEC_TREE_SETS = 6,
    CLARUS_PK_CODEC_CONTOURS = 7,
    CLARUS_PK_CODEC_WEIGHTS = 8,
    CLARUS_PK_CODEC_LEX_SHORT = 9,
    CLARUS_PK_CODEC_LEX_SHORT_RULES = 10,
    CLARUS_PK_CODEC_LEX_LETTERS = 11,
    CLARUS_PK_CODEC_LEX_PAIR = 12,
    CLARUS_PK_BANDS = 64,         /* INT columns on TREE, TREE_SETS or CONTOURS */
    CLARUS_PK_TARGET_PAIRS = 128  /* optional flag on TREE and TREE_SETS */
};

/* Static rANS for signed six-bit matrix entries. Store the 63 interior
   cumulative counts. The two endpoints are always 0 and 4096. */
enum {
    WEIGHT_SYMBOLS = 64, WEIGHT_LIMIT_BYTES = 2 * (WEIGHT_SYMBOLS - 1),
    WEIGHT_SCALE = 4096, WEIGHT_BASE = 1u << 23
};

#if defined(CLARUS_PROCEDURAL) || defined(CLARUS_HOST_TOOL)
/* With a stats pointer, propose in-place replacements on a private copy.
   With NULL, restore the original leaf IDs from the target pool. */
int clarus_target_pairs(uint8_t *leaf, size_t size, const uint8_t *off, uint32_t offsets, bool narrow,
                        const uint8_t *val, uint32_t length, uint32_t *encoded);
#endif

enum { SET_LITERAL = 255 };

/* A second lexicon can reuse the preceding pronunciation stream.
   Pairing is by spelling and variant number at build time. */
enum {
    LEX_COPY, LEX_SKIP, LEX_INSERT, LEX_LITERAL, LEX_RULE,
    LEX_RULE_LIMIT = 64, LEX_EDIT_LIMIT = 8, LEX_PRON_LIMIT = 1023
};

typedef struct clarus_lex_pron {
    const uint8_t *src;
    size_t size, pos;
    uint32_t len;
    bool compact;
    uint8_t value[LEX_PRON_LIMIT];
} clarus_lex_pron;

bool clarus_lex_read(clarus_lex_pron *p);

/* Sub-codecs inside CLARUS_PK_CODEC_TABLE_V2. */
enum {
    TCOL_RAW              = 0,
    TCOL_BLOCKED_PLAIN    = 1,
    TCOL_BLOCKED_FC       = 2,
    TCOL_FIXED_B64_DELTA  = 3,
    TCOL_DICT_COMPACT     = 4,
    TCOL_BLOCKED_SEMIPIPE = 5,
    TCOL_DICT_MATRIX      = 6,
    TCOL_BLOCKED_SORTED   = 7,
    TCOL_BLOCKED_RANKED   = 8,
    TCOL_DICT_LENGTH      = 9,
    TCOL_HEX_KEYS         = 10,
    TCOL_ALTERNATES       = 11,
    TCOL_PAIRED           = 12,
    TCOL_BLOCKED_GROUPED  = 13,
    TCOL_TAGS             = 14,
    TCOL_BLOCKED_SUFFIX   = 15
};

static inline bool clarus_sorted_column(unsigned mode)
{
    return mode == TCOL_BLOCKED_SORTED || mode == TCOL_BLOCKED_RANKED ||
           mode == TCOL_BLOCKED_GROUPED || mode == TCOL_BLOCKED_SUFFIX;
}

/* Only canonical uppercase text can be represented as a number
   without losing bytewise key and prefix matching. */
static inline int clarus_hex_key(const uint8_t *p, size_t n)
{
    unsigned v = 0;
    for (size_t i = 0; i < n; i++) {
        unsigned c = p[i];
        if (c >= '0' && c <= '9')
            v = v * 16u + c - '0';
        else if (c >= 'A' && c <= 'F')
            v = v * 16u + c - 'A' + 10;
        else
            return -1;
    }
    return (int)v;
}

/* Group later dictionary indices by the length of the first column's
   spelling. Both callers use the spans from a checked sorted column.
   Spans with an escape store prefix and total length in two bytes. */
enum { SORTED_HEADER = 10, LENGTH_GROUPS = 5 };

static inline unsigned clarus_pk_length_group(const uint8_t **spans)
{
    unsigned v = *(*spans)++;
    if (v == 255) {
        v = (*spans)[1];
        *spans += 2;
    } else {
        v &= 15u;
    }
    return v < LENGTH_GROUPS ? v - 1u : LENGTH_GROUPS - 1u;
}

static inline void clarus_pk_length_starts(const uint8_t *spans, uint32_t rows, uint32_t starts[LENGTH_GROUPS])
{
    uint32_t counts[LENGTH_GROUPS] = { 0 };
    for (uint32_t i = 0; i < rows; i++)
        counts[clarus_pk_length_group(&spans)]++;
    starts[0] = 0;
    for (unsigned i = 1; i < LENGTH_GROUPS; i++)
        starts[i] = starts[i - 1] + counts[i - 1];
}

/* Keep the low score bytes for the most common parts of speech
   together. Rare tags share one final range. */
enum { TAG_GROUPS = 17, TAG_RANGES = LENGTH_GROUPS * TAG_GROUPS };

static inline unsigned clarus_tag_group(uint8_t high)
{
    unsigned tag = high >> 1;
    return tag < TAG_GROUPS ? tag : TAG_GROUPS - 1;
}

static inline void clarus_tag_starts(const uint8_t *high, uint32_t rows,
                                     const uint32_t next[LENGTH_GROUPS], uint32_t low[TAG_RANGES])
{
    for (unsigned j = 0; j < TAG_RANGES; j++)
        low[j] = 0;
    /* Spelling order interleaves lengths. Keep a cursor for each
       length inside a tag so that we can scatter both bytes at once. */
    for (unsigned g = 0; g < LENGTH_GROUPS; g++) {
        uint32_t end = g + 1 < LENGTH_GROUPS ? next[g + 1] : rows;
        for (uint32_t j = next[g]; j < end; j++)
            low[clarus_tag_group(high[j]) * LENGTH_GROUPS + g]++;
    }
    uint32_t start = 0;
    for (unsigned j = 0; j < TAG_RANGES; j++) {
        uint32_t count = low[j];
        low[j] = start;
        start += count;
    }
}

/* A row of BMP scalars always fits a single-byte ULEB length. */
enum { SORTED_MAX = 127 / 3 };

/* A character often has the same neighbours in different compounds.
   Keep the last 16 distinct ranks after it, separating final letters
   from internal ones. A collision only changes which ranks are recent. */
enum { SUFFIX_BUCKETS = 4096, SUFFIX_RECENT = 16, SUFFIX_GROUPS = 4 };
typedef uint16_t clarus_suffix_ranks[SUFFIX_RECENT];

static inline unsigned clarus_suffix_bucket(unsigned prev, bool final)
{
    return (prev * 97u + !final) % SUFFIX_BUCKETS;
}

static inline unsigned clarus_suffix_group(unsigned i, unsigned n)
{
    return 2u * (i > 2) + (i + 1u < n);
}

/* Zero means unused. Ranks start at zero and the alphabet size is u16. */
static inline void clarus_remember_suffix(clarus_suffix_ranks recent, unsigned at, unsigned rank)
{
    if (at >= SUFFIX_RECENT)
        at = SUFFIX_RECENT - 1;
    for (; at; at--)
        recent[at] = recent[at - 1];
    recent[0] = (uint16_t)(rank + 1u);
}

/* In a FRONT column each block starts with a full spelling. On
   success advance to the following entry and return this suffix. */
static inline const uint8_t *clarus_front_span(const uint8_t **cursor, const uint8_t *end,
                                                bool first, unsigned last,
                                                unsigned *keep, unsigned *length)
{
    const uint8_t *p = *cursor;
    if (p == end)
        return NULL;
    unsigned i = 0, n = *p++;
    if (!first) {
        if (n == 255) {
            if (end - p < 2)
                return NULL;
            i = *p++;
            n = *p++;
        } else {
            i = n >> 4;
            n &= 15;
        }
    }
    if (i > last || i >= n || n > SORTED_MAX || 2u * (n - i) > (size_t)(end - p))
        return NULL;
    *keep = i;
    *length = n;
    *cursor = p + 2u * (n - i);
    return p;
}

/* Sorted lists of commonly changed characters, most frequent first.
   A code counts forward within one list, skipping the earlier letters. */
enum { GAP_COMMON = 512, GAP_MIDDLE = 2048, GAP_LETTERS = 4096 };

static inline unsigned gap_start(unsigned id)
{
    return id < GAP_COMMON ? 0u : id < GAP_MIDDLE ? GAP_COMMON : GAP_MIDDLE;
}

static inline unsigned gap_end(unsigned id)
{
    return id < GAP_COMMON ? GAP_COMMON : id < GAP_MIDDLE ? GAP_MIDDLE : GAP_LETTERS;
}

/* A prefix with many continuations tends to have small gaps between
   successive letters. Separate the second letter from later ones.
   Each half has bins for 2-3, 4-7, ... and 256 or more choices. */
enum { GAP_GROUPS = 16 };

typedef struct gap_scan {
    uint32_t until[SORTED_MAX];
    uint8_t group[SORTED_MAX];
} gap_scan;

/* Called just after a change at depth d, with at least two choices
   already known. Count further changes at d until the prefix changes.
   Each span is visited at most once per depth. */
static inline unsigned clarus_gap_group(gap_scan *scan, const uint8_t *spans, size_t size,
                                        size_t pos, unsigned d)
{
    if (pos > scan->until[d]) {
        unsigned count = 2;
        while (pos < size) {
            unsigned byte = spans[pos], depth = byte >> 4;
            if (byte == 255) {
                if (size - pos < 3) return GAP_GROUPS;
                depth = spans[pos + 1];
            }
            if (depth < d) break;
            if (depth == d && count < 256) count++;
            pos += byte == 255 ? 3u : 1u;
        }
        unsigned group = d == 1;
        while (count >= 4) {
            group += 2;
            count >>= 1;
        }
        scan->group[d] = (uint8_t)group;
        scan->until[d] = (uint32_t)pos;
    }
    return scan->group[d];
}

/* Per-field modes inside TCOL_BLOCKED_SEMIPIPE. */
enum {
    FMODE_STR_NUL   = 0,
    FMODE_S16_LE    = 1,
    FMODE_COPY_PREV = 2,
    FMODE_STR_FC    = 3,
    FMODE_S16_SPLIT = 4,
    FMODE_GROUPED_TAIL = 5,
    FMODE_UTF8_PAGE = 6,
    FMODE_COST_DELTA = 7,
    FMODE_KANA_ENDING = 8,
    FMODE_COST_PAIRS = 9,
    FMODE_KANA_PARTS = 10,
    FMODE_MORA_TAIL = 11,
    FMODE_COST_SCRIPT = 12,
    FMODE_COST_GROUPS = 13
};

/* A high bit starts a field and 255 is reserved for an empty field. */
enum { FIELD_PAGE_LIMIT = 126 };

/* Copy an exact kana ending from the spelling, after converting
   hiragana to katakana. Zero cannot be a relative katakana byte. */
static inline uint8_t clarus_field_kana(unsigned cp)
{
    if (cp >= 0x3041 && cp <= 0x3096)
        cp += 0x60;
    return cp >= 0x30a0 && cp <= 0x30ff ? (uint8_t)(cp - 0x3080) : 0;
}

/* Character readings use the same normalized key for the two kana
   scripts. A choice is the position in this character's frequency list.
   Move the previous choice for the same position to the front. */
enum {
    KANA_KEYS = 8192, KANA_OPTIONS = 15, KANA_MASKS = 65536 / 32,
    KANA_EMPTY = 0, KANA_LITERAL = 1, KANA_LIST = 2, KANA_DEFAULT = 3
};

static inline uint16_t clarus_kana_key(unsigned cp)
{
    uint8_t c = clarus_field_kana(cp);
    return c ? (uint16_t)(0x3080 + c) : (uint16_t)cp;
}

typedef struct clarus_kana_prior {
    unsigned length;
    uint16_t key[SORTED_MAX];
    uint8_t rank[SORTED_MAX];
} clarus_kana_prior;

static inline unsigned clarus_kana_previous(clarus_kana_prior *prev, unsigned i, uint16_t key)
{
    unsigned v = i < prev->length && prev->key[i] == key ? prev->rank[i] : 0;
    prev->key[i] = key;
    return v;
}

/* The last character of a stem often has the same two-kana reading
   in several compounds. Four recently used pairs per bucket, newest
   first. A collision can only lose an opportunity to abbreviate. */
enum { KANA_BUCKETS = 4096, KANA_RECENT = 4 };
typedef uint16_t clarus_kana_pairs[KANA_RECENT];

static inline uint16_t clarus_kana_pair(const uint8_t *s)
{
    return (uint16_t)((unsigned)s[0] << 8 | s[1]);
}

static inline void clarus_remember_kana(clarus_kana_pairs pairs, uint16_t pair)
{
    for (unsigned i = 0; i < KANA_RECENT; i++) {
        uint16_t old = pairs[i];
        pairs[i] = pair;
        if (!old || old == pair)
            break;
        pair = old;
    }
}

/* A grouped dictionary stores the final fields as one string. The first
   field supplies a small nonnegative class number. All split integers
   and suffix indices are stably grouped by this class. Delta-coded
   integers use the original order and a baseline per class. */
enum {
    SEMIPIPE_CLASSES = 2048,
    SEMIPIPE_PACKED = 128,        /* flag on the field count */
    SEMIPIPE_CODES = 240         /* remaining 16 lead bytes carry 12-bit literals */
};

/* Group accent IDs within each class by approximate mora count. Small
   vowels and small ya/yu/yo/wa usually join the preceding kana. The
   estimate only changes storage order, never the choice of accent.
   Fold the class IDs into 512 buckets to bound the counters at 32 KiB. */
enum { MORA_BINS = 16, ACCENT_CLASSES = 512, ACCENT_GROUPS = ACCENT_CLASSES * MORA_BINS };

static inline unsigned clarus_accent_group(unsigned key, const uint16_t *word, unsigned letters,
                                            const uint8_t *reading, size_t n)
{
    unsigned beats = 0;
    for (size_t i = 0; i < (n ? n : letters); i++) {
        unsigned c = n ? 0x3080u + reading[i] : clarus_kana_key(word[i]);
        if ((c & 1u) && ((c >= 0x30a1 && c <= 0x30a9) || (c >= 0x30e3 && c <= 0x30e7)))
            continue;
        if (c != 0x30ee && ++beats == MORA_BINS - 1)
            break;
    }
    return (key % ACCENT_CLASSES) * MORA_BINS + beats;
}

/* Costs can follow the difference between adjacent grammatical classes.
   Use one bounded table for both transitions between spellings and
   alternatives within a spelling. The previous class is one-based, or
   zero before the first spelling. Colliding pairs share a baseline. */
enum { COST_PAIR_BITS = 14, COST_PAIRS = 1u << COST_PAIR_BITS };

/* Some word classes have a stable cost within a writing system.
   A pair marked COST_ABSOLUTE uses that cost instead of a step. */
enum { COST_ABSOLUTE = 0x8000, COST_BY_SCRIPT = 4 * SEMIPIPE_CLASSES, COST_GROUPS = 64 };

static inline unsigned clarus_cost_script(unsigned first)
{
    if (first >= 0x3041 && first <= 0x3096) return SEMIPIPE_CLASSES;     /* hiragana */
    if (first >= 0x30a0 && first <= 0x30ff) return 2 * SEMIPIPE_CLASSES; /* katakana */
    if (first >= 0x3400 && first <= 0x9fff) return 3 * SEMIPIPE_CLASSES; /* kanji */
    return 0;
}

static inline unsigned clarus_cost_pair(unsigned prior, unsigned key, bool first)
{
    uint32_t pair = (prior * SEMIPIPE_CLASSES + key) * 2u + first;
    return (pair * 2654435761u) >> (32u - COST_PAIR_BITS);
}

static inline bool clarus_script_costs(unsigned mode)
{
    return mode == FMODE_COST_SCRIPT || mode == FMODE_COST_GROUPS;
}

static inline bool clarus_cost_mode(unsigned mode)
{
    return mode == FMODE_COST_DELTA || mode == FMODE_COST_PAIRS || clarus_script_costs(mode);
}

static inline unsigned clarus_field_class(const uint8_t *keys, uint32_t i)
{
    return keys[2u * i] | ((unsigned)keys[2u * i + 1u] << 8);
}

static inline void clarus_field_offsets(uint32_t *next, unsigned groups)
{
    uint32_t pos = 0;
    for (unsigned j = 0; j < groups; j++) {
        uint32_t count = next[j];
        next[j] = pos;
        pos += count;
    }
}

static inline bool clarus_field_starts(uint32_t *next, const uint8_t *keys, uint32_t n)
{
    for (unsigned j = 0; j < SEMIPIPE_CLASSES; j++)
        next[j] = 0;
    for (uint32_t i = 0; i < n; i++) {
        unsigned key = clarus_field_class(keys, i);
        if (key >= SEMIPIPE_CLASSES)
            return false;
        next[key]++;
    }
    clarus_field_offsets(next, SEMIPIPE_CLASSES);
    return true;
}

/* Matrix corrections with similar magnitudes share a stream. Each row
   and column has a class in 0..7. The number of cells in a class pair
   is the product of its row and column counts, so no offsets are stored. */
enum { MATRIX_CLASSES = 8, MATRIX_GROUPS = MATRIX_CLASSES * MATRIX_CLASSES };

/* Visit parents before their dependents, even when the best match
   comes later in the dictionary. Start with zero, then append each
   unseen chain in reverse. A second visit within a chain is a cycle.
   Both ends derive this order from the same little-endian references.
   Text tables keep the original backward-reference restriction. */
static inline bool clarus_matrix_order(const uint8_t *refs, unsigned n, bool paired,
                                       uint16_t *order, uint16_t *seen)
{
    if (!n || n > UINT16_MAX)
        return false;
    for (unsigned i = 0; i < n; i++)
        seen[i] = 0;
    unsigned count = 1;
    order[0] = 0;
    seen[0] = 1;
    for (unsigned i = 1; i < n; i++) {
        unsigned start = count, x = i;
        while (!seen[x]) {
            order[count++] = (uint16_t)x;
            seen[x] = (uint16_t)count;
            const uint8_t *p = refs + 2u * (x - 1u);
            unsigned parent = p[0] | ((unsigned)p[1] << 8);
            if (parent >= n || (!paired && parent >= x))
                return false;
            x = parent;
        }
        if (seen[x] > start)
            return false;
        for (unsigned end = count; start < end; start++) {
            uint16_t last = order[--end];
            order[end] = order[start];
            order[start] = last;
        }
    }
    return true;
}

static inline bool clarus_matrix_starts(uint32_t next[MATRIX_GROUPS],
                                        const uint8_t *r, uint32_t rows,
                                        const uint8_t *c, uint32_t cols)
{
    uint32_t nr[MATRIX_CLASSES] = { 0 }, nc[MATRIX_CLASSES] = { 0 };
    uint32_t at = 0;

    for (uint32_t i = 0; i < rows; i++) {
        if (r[i] >= MATRIX_CLASSES)
            return false;
        nr[r[i]]++;
    }
    for (uint32_t j = 0; j < cols; j++) {
        if (c[j] >= MATRIX_CLASSES)
            return false;
        nc[c[j]]++;
    }
    for (unsigned i = 0; i < MATRIX_CLASSES; i++)
        for (unsigned j = 0; j < MATRIX_CLASSES; j++) {
            next[i * MATRIX_CLASSES + j] = at;
            at += nr[i] * nc[j];
        }
    return true;
}

/* A family shares the LZ prefix. Defer streams and compact dictionaries
   outside the requested directory. Only the embedded suffix and dst need
   to live until the list is consumed. The caller holds the cache lock.
   Start with a null list and discard it on errors and at shutdown. */
typedef struct clarus_pk_pending clarus_pk_pending;
/* Expand an embedded family in its private LZ buffer. Codec LEX_PAIR
   restores shared spellings in place before visiting the two records. */
int clarus_pk_expand(uint8_t *src, size_t length, const uint8_t *trees, size_t tree_len,
                     uint8_t *dst, size_t bytes, const clarus_pack *wanted, clarus_pk_pending **pending);
/* Plain CF01 input, without in-place spelling transforms. */
int clarus_pk_unfilter_family(const uint8_t *src, size_t src_len, const uint8_t *trees,
                              size_t tree_len, uint8_t *dst, size_t dst_len,
                              const clarus_pack *wanted, clarus_pk_pending **pending);
int clarus_pk_load_pending(clarus_pk_pending **pending, const clarus_pack *wanted);
void clarus_pk_discard_pending(clarus_pk_pending **pending);

/* Reconstruct the entire CF01 pool, including every separate stream. */
static inline int clarus_pk_unfilter_split(const uint8_t *src, size_t src_len, const uint8_t *trees,
                                           size_t tree_len, uint8_t *dst, size_t dst_len)
{
    return clarus_pk_unfilter_family(src, src_len, trees, tree_len, dst, dst_len, NULL, NULL);
}

static inline int clarus_pk_unfilter(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_len)
{
    return clarus_pk_unfilter_split(src, src_len, NULL, 0, dst, dst_len);
}

#endif /* CLARUS_PACK_FILTER_H */
