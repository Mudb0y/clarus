/*
 * model/segment_rule.h -- spelling, onset and source decisions.
 * Shared by the optional realiser and the compiler's equivalence check.
 */
#ifndef CLARUS_SEGMENT_RULE_H
#define CLARUS_SEGMENT_RULE_H

#include <stdint.h>

#include "model/feat_list.h"

#define SEG_CAT(id, name, domain, tier) SEG_##id,
#define SEG_INT(id, name, tier) SEG_##id,
enum { CLARUS_FL_REALISE(SEG_CAT, SEG_INT) SEG_FEATURES };
#undef SEG_INT
#undef SEG_CAT

/* The reference segment model requests a separate source prediction. */
enum { SEG_OF_FLAP = -3 };

#if defined(CLARUS_RULE_VM) || defined(CLARUS_HOST_TOOL)
#include "pack/rule_vm.h"
#include "model/feat.h"

static const uint8_t clarus_seg_feature[RULE_INPUTS] = {
    SEG_R_PH, SEG_R_PH_PREV, SEG_R_PH_NEXT, SEG_R_JU_BEFORE, SEG_R_STRESS, SEG_R_CLS_NEXT,
    SEG_R_PH_PREV2, SEG_R_PH_NEXT2, SEG_R_PH_NEXT3, SEG_R_CLS_PREV, SEG_R_JU_AFTER,
    SEG_R_STRESS_PREV, SEG_R_STRESS_NEXT, SEG_R_POS_SYL, SEG_R_POS_WORD, SEG_R_POS_PHRASE,
    SEG_R_SYL_NPH, SEG_R_PH_IN_SYL
};

/* The compiler and live synthesis must project edges identically.
   All count tests are below 64. Larger counts share the last bin. */
static inline int clarus_run_segments(const clarus_seg_vm *seg, const int32_t *v,
                                      int16_t *out, unsigned *clause)
{
    uint8_t input[RULE_INPUTS];
    unsigned slots = seg->offsets ? RULE_INPUTS : RULE_PREV2;
    for (unsigned i = 0; i < slots; i++) {
        uint32_t x = (uint32_t)v[clarus_seg_feature[i]];
        unsigned limit = seg->count;
        bool edge = false;
        switch (i) {
        case RULE_PH: break;
        case RULE_BEFORE: case RULE_AFTER: limit = CLARUS_JU_EDGE + 1; break;
        case RULE_PREV_CLASS: case RULE_NEXT_CLASS: limit = CLARUS_CL_PAUSE + 1; edge = true; break;
        case RULE_PREV_STRESS: case RULE_NEXT_STRESS: limit = 4; edge = true; break;
        case RULE_STRESS: case RULE_SYL_POS: case RULE_WORD_POS: case RULE_PHRASE_POS: limit = 4; break;
        case RULE_SYL_SIZE: case RULE_PH_INDEX:
            input[i] = x < RULE_SINGLE ? (uint8_t)x : RULE_SINGLE - 1;
            continue;
        default: edge = true; break;
        }
        if (edge && x == CLARUS_FEAT_EDGE)
            input[i] = CLARUS_RULE_EDGE;
        else if (x < limit)
            input[i] = (uint8_t)x;
        else
            return 0;
    }
    return clarus_seg_run(seg, input, out, clause);
}
#endif

/* Two sound IDs per phoneme. A second ID of zero ends the spelling.
   A Japanese /h/ and a vowel that accepts it carry complementary flags.
   Edges have neither flag and cannot cause an out-of-range lookup. */
enum { SEG_ACCEPT_H = 128, SEG_GIVE_H = 128, SEG_SOUND = 127 };
#define SEG_RULE_SECTION "inv/seg"

static inline int clarus_segment_rule(const uint8_t *map, uint32_t count,
                                      const int32_t *features, int16_t out[7])
{
    uint32_t ph = (uint32_t)features[SEG_R_PH];
    uint32_t prev = (uint32_t)features[SEG_R_PH_PREV], next = (uint32_t)features[SEG_R_PH_NEXT];

    if (ph >= count)
        return 0;
    unsigned first = map[2 * ph], second = map[2 * ph + 1];

    if ((second & SEG_GIVE_H) && next < count && (map[2 * next] & SEG_ACCEPT_H)) {
        out[0] = 0;
        return 1;
    }
    out[0] = (second & SEG_SOUND) ? 2 : 1;
    out[1] = (int16_t)(first & SEG_SOUND);
    out[2] = -1;
    out[3] = (first & SEG_ACCEPT_H) && prev < count && (map[2 * prev + 1] & SEG_GIVE_H);
    out[4] = (int16_t)(second & SEG_SOUND);
    out[5] = -1;
    out[6] = 0;
    return 1 + 3 * out[0];
}

#endif
