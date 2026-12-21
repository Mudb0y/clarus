/* A creative voice program selected at build time. The only producer
   is gen_style. Each instruction is four bytes. A zero tag ends the
   program. No parser or per-utterance storage is needed at runtime. */
#ifndef CLARUS_MODEL_STYLE_H
#define CLARUS_MODEL_STYLE_H

#include <stdint.h>

enum {
    CLARUS_STYLE_NUCLEUS = 1, CLARUS_STYLE_LEAD, CLARUS_STYLE_PITCH,
    CLARUS_STYLE_F1, CLARUS_STYLE_F2, CLARUS_STYLE_F3,
    CLARUS_STYLE_ANY = 4
};

extern const uint8_t clarus_style_program[];

/* A scale has no destination. A blend moves by a signed fraction of
   the distance to the destination. Both round towards zero. */
static inline int32_t clarus_style_eval(const uint8_t *program, unsigned channel,
                                        unsigned stress, int32_t value)
{
    /* Zero can mean no transition or no target. Guard against values
       outside the domain of speech ticks and frequencies. */
    if (value <= 0 || value > 1000000)
        return value;
    for (const uint8_t *p = program; *p; p += 4) {
        unsigned key = *p & 15u;
        if ((unsigned)(*p >> 4) != channel || (key != CLARUS_STYLE_ANY && key != stress))
            continue;
        int32_t goal = p[2] + 256 * p[3];
        return goal ? value + (goal - value) * p[1] / 100 : value * p[1] / 100;
    }
    return value;
}

#endif
