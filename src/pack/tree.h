/*
 * pack/tree.h -- lossless coding of CLM2 columns, masks and dictionary tags.
 * The caller supplies sizes from the CLM2 header. The host writes at most
 * capacity bytes and returns zero if this representation doesn't fit.
 * Layer 1.
 */
#ifndef CLARUS_PACK_TREE_H
#define CLARUS_PACK_TREE_H

#include "base/base.h"

enum { TREE_SHAPE, TREE_OP, TREE_IN, TREE_LT, TREE_EQ, TREE_LEAF, TREE_STREAMS };

typedef struct clarus_tree_streams {
    uint32_t nodes;
    uint8_t *data[TREE_STREAMS];
    size_t   size[TREE_STREAMS];
    uint32_t mask_count;
    unsigned mask_bits;     /* contiguous active bits per mask, or zero for fixed-width masks */
    const uint8_t *mask_src;
    uint8_t *mask_dst;
    bool target_pairs;
    bool compact;           /* formats 6 and later omit the operands of frequent guards */
    bool indexed;           /* format 4 permits feature-specific continuation bytes */
    bool dense;             /* eight ordinary tags per operator */
    bool slim;              /* six bytes per direct mask instead of eight */
    bool guard_index;       /* guard-indexed rules permit the depth predictor */
    const uint8_t *guards;  /* dense feature map and short tests at the end of INT */
} clarus_tree_streams;

enum { TREE_STEPS = 15, TREE_MIDPOINT = 124 };

/* Paired score and part-of-speech indices. The high byte of each
   two-byte index is coded in spelling order using the FRONT column. */
typedef struct clarus_tag_keys {
    const uint8_t *data;
    size_t size;
    uint32_t rows;
    unsigned shift;
} clarus_tag_keys;

#ifdef CLARUS_HOST_TOOL
typedef struct clarus_tree_rules {
    size_t original, before_branch, history_saving, shape_saving, argument_saving;
    size_t calibration_saving, constraint_saving, set_saving, rank_saving, outer_saving;
    bool branch, pooled, feature_tail, by_depth, discount, scoped, longer;
    bool shape_context, relative, calibrated, constrained, set_context, popular, parent_rank, outer_guard;
    uint16_t step[TREE_STEPS];
    uint32_t hits[TREE_STEPS];
    unsigned count;
} clarus_tree_rules;

size_t clarus_tree_encode(clarus_tree_streams streams, uint8_t *dst, size_t capacity,
                          clarus_tree_rules *rules);
size_t clarus_tags_encode(const clarus_tag_keys *keys, const uint8_t *indices, uint8_t *dst, size_t capacity);
size_t clarus_words_encode(const uint8_t *words, size_t bytes, uint8_t *dst, size_t capacity);
#endif
int clarus_tree_decode(clarus_tree_streams streams, const uint8_t *src, size_t length);
int clarus_tags_decode(const clarus_tag_keys *keys, uint8_t *indices, const uint8_t *src, size_t length);
/* Optional work area in an unpublished, eight-byte-aligned allocation. */
int clarus_words_decode(uint8_t *words, size_t bytes, const uint8_t *src, size_t length,
                        void *work, size_t capacity);

#endif
