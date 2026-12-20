/*
 * pack/rule_vm.h -- ordered clauses over small categorical inputs.
 * Layer 1. Immutable bytecode. No stack, jumps backwards or allocations.
 */
#ifndef CLARUS_RULE_VM_H
#define CLARUS_RULE_VM_H

#include "base/base.h"

/* A program starts with the number of 8-byte membership masks, then
   the masks, then clauses. Each clause gives a guard count and a result,
   followed by that many pairs of input slot and mask index. A failed
   guard skips to the next clause. The final clause is unconditional. */
enum { CLARUS_RULE_MASK = 8, CLARUS_RULE_EDGE = 63, CLARUS_RULE_LIMIT = 4096 };

typedef struct clarus_rule_vm {
    const uint8_t *masks;
    const uint8_t *code;
} clarus_rule_vm;

int clarus_rule_open(clarus_rule_vm *vm, const uint8_t *bytes, size_t size, unsigned slots, unsigned results);
unsigned clarus_rule_run(const clarus_rule_vm *vm, const uint8_t *input, unsigned *clause);

/* Stage C starts with a two-byte sound spelling per phoneme. Each
   sound's high bit requests its source phoneme in the emitted segment.
   The rule program selects the onset or source of the first sound,
   or suppresses the spelling. RULE_FROM + p records phoneme p. */
#define CLARUS_SEG_PROGRAM "rules/seg"
enum {
    RULE_PH, RULE_PREV, RULE_NEXT, RULE_BEFORE, RULE_STRESS, RULE_NEXT_CLASS,
    RULE_PREV2, RULE_NEXT2, RULE_NEXT3, RULE_PREV_CLASS, RULE_AFTER, RULE_PREV_STRESS,
    RULE_NEXT_STRESS, RULE_SYL_POS, RULE_WORD_POS, RULE_PHRASE_POS, RULE_SYL_SIZE,
    RULE_PH_INDEX, RULE_INPUTS
};
enum { RULE_PLAIN, RULE_H, RULE_GLOTTAL, RULE_HH, RULE_MUTE, RULE_FROM };
enum { RULE_SOURCE = 128, RULE_SOUND = 127, RULE_SEG_VERSION = 1, RULE_SCOPED = 2 };

/* Version 2 dispatches by phoneme. A five-byte guard holds a slot,
   an optional inversion, a membership operand and a forward span.
   The first 64 operands denote singletons. Other operands name masks. */
enum {
    RULE_ADD = RULE_FROM + CLARUS_RULE_EDGE, RULE_LINK, RULE_LINKED, RULE_EMIT,
    RULE_SLOT = 63, RULE_NOT = 64, RULE_IF = 128, RULE_GUARD = 5,
    RULE_SINGLE = 64, RULE_DEPTH = 64, RULE_SOUNDS = 3, RULE_RECORD = 1 + 3 * RULE_SOUNDS
};

static inline unsigned clarus_rule_word(const uint8_t *p)
{
    return p[0] | ((unsigned)p[1] << 8);
}

typedef struct clarus_seg_vm {
    const uint8_t *spelling;
    const uint8_t *offsets;
    clarus_rule_vm vm;
    uint32_t count;
} clarus_seg_vm;

int clarus_seg_open(clarus_seg_vm *seg, const uint8_t *bytes, size_t size, uint32_t phones, uint32_t sounds,
                    uint32_t schema);
int clarus_seg_run(const clarus_seg_vm *seg, const uint8_t input[RULE_INPUTS], int16_t *out, unsigned *clause);

#endif
