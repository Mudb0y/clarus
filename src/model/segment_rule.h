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

/* The compiler's comparison and live synthesis must project edges identically. */
static inline int clarus_run_segments(const clarus_seg_vm *seg, const int32_t *v,
                                      int16_t out[7], unsigned *clause)
{
    uint32_t ph = (uint32_t)v[SEG_R_PH], prev = (uint32_t)v[SEG_R_PH_PREV], next = (uint32_t)v[SEG_R_PH_NEXT];
    uint32_t before = (uint32_t)v[SEG_R_JU_BEFORE];
    uint32_t stress = (uint32_t)v[SEG_R_STRESS], cls = (uint32_t)v[SEG_R_CLS_NEXT];

    if (ph >= seg->count || (prev != CLARUS_FEAT_EDGE && prev >= seg->count) ||
        (next != CLARUS_FEAT_EDGE && next >= seg->count) || before > CLARUS_JU_EDGE ||
        stress > 3 || (cls != CLARUS_FEAT_EDGE && cls > CLARUS_CL_PAUSE))
        return 0;
    uint8_t input[RULE_INPUTS] = {
        (uint8_t)ph, (uint8_t)(prev == CLARUS_FEAT_EDGE ? CLARUS_RULE_EDGE : prev),
        (uint8_t)(next == CLARUS_FEAT_EDGE ? CLARUS_RULE_EDGE : next), (uint8_t)before,
        (uint8_t)stress, (uint8_t)(cls == CLARUS_FEAT_EDGE ? CLARUS_RULE_EDGE : cls)
    };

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
