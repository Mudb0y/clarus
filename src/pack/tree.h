/*
 * pack/tree.h -- lossless coding of the six CLM2 columns and optional masks.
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
} clarus_tree_streams;

enum { TREE_STEPS = 15, TREE_MIDPOINT = 124 };

#ifdef CLARUS_HOST_TOOL
typedef struct clarus_tree_rules {
    size_t original, before_branch, history_saving, shape_saving, argument_saving, calibration_saving;
    bool branch, pooled, feature_tail, by_depth, discount, scoped, longer, shape_context, relative, calibrated;
    uint16_t step[TREE_STEPS];
    uint32_t hits[TREE_STEPS];
    unsigned count;
} clarus_tree_rules;

size_t clarus_tree_encode(clarus_tree_streams streams, uint8_t *dst, size_t capacity,
                          clarus_tree_rules *rules);
#endif
int clarus_tree_decode(clarus_tree_streams streams, const uint8_t *src, size_t length);

#endif
