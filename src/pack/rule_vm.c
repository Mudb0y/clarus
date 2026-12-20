/* pack/rule_vm.c -- verified forward-only rule execution. */
#include "pack/rule_vm.h"

#if defined(CLARUS_RULE_VM) || defined(CLARUS_HOST_TOOL)
int clarus_rule_open(clarus_rule_vm *vm, const uint8_t *bytes, size_t size, unsigned slots, unsigned results)
{
    if (!vm)
        return CLARUS_E_ARG;
    *vm = (clarus_rule_vm){ 0 };
    if (!bytes || size < 3 || size > CLARUS_RULE_LIMIT)
        return CLARUS_E_DATA;
    size_t start = 1u + bytes[0] * CLARUS_RULE_MASK;

    for (size_t pc = start; pc + 2 <= size;) {
        unsigned guards = bytes[pc++], value = bytes[pc++];

        if (value >= results || guards * 2u > size - pc)
            return CLARUS_E_DATA;
        if (!guards) {
            if (pc != size)
                return CLARUS_E_DATA;
            vm->masks = bytes + 1;
            vm->code = bytes + start;
            return CLARUS_E_OK;
        }
        for (unsigned j = 0; j < guards; j++, pc += 2)
            if (bytes[pc] >= slots || bytes[pc + 1] >= bytes[0])
                return CLARUS_E_DATA;
    }
    return CLARUS_E_DATA;
}

unsigned clarus_rule_run(const clarus_rule_vm *vm, const uint8_t *input, unsigned *clause)
{
    const uint8_t *pc = vm->code;

    for (unsigned i = 0; ; i++) {
        const uint8_t *guard = pc + 2;
        const uint8_t *next = guard + pc[0] * 2u;

        for (; guard < next; guard += 2) {
            unsigned v = input[guard[0]];
            const uint8_t *mask = vm->masks + guard[1] * CLARUS_RULE_MASK;

            if (v > CLARUS_RULE_EDGE || !(mask[v >> 3] & (1u << (v & 7u))))
                break;
        }
        if (guard == next) {
            if (clause)
                *clause = i;
            return pc[1];
        }
        pc = next;
    }
}

int clarus_seg_open(clarus_seg_vm *seg, const uint8_t *bytes, size_t size, uint32_t phones, uint32_t sounds)
{
    if (!seg)
        return CLARUS_E_ARG;
    *seg = (clarus_seg_vm){ 0 };
    if (!bytes || !phones || phones > CLARUS_RULE_EDGE || sounds < 2 || size < 2u * phones)
        return CLARUS_E_DATA;
    for (unsigned i = 0; i < 2u * phones; i += 2) {
        unsigned a = bytes[i], b = bytes[i + 1];

        if (a == RULE_SOURCE || b == RULE_SOURCE || (!a && b) ||
            (a & RULE_SOUND) >= sounds || (b & RULE_SOUND) >= sounds)
            return CLARUS_E_DATA;
    }
    if (clarus_rule_open(&seg->vm, bytes + 2u * phones, size - 2u * phones,
                         RULE_INPUTS, RULE_FROM + phones) != CLARUS_E_OK)
        return CLARUS_E_DATA;
    seg->spelling = bytes;
    seg->count = phones;
    return CLARUS_E_OK;
}

int clarus_seg_run(const clarus_seg_vm *seg, const uint8_t input[RULE_INPUTS], int16_t out[7], unsigned *clause)
{
    unsigned ph = input[RULE_PH];

    if (ph >= seg->count)
        return 0;
    const uint8_t *row = seg->spelling + 2 * ph;
    unsigned action = clarus_rule_run(&seg->vm, input, clause);

    out[0] = action == RULE_MUTE || !row[0] ? 0 : row[1] ? 2 : 1;
    for (int i = 0; i < out[0]; i++) {
        out[1 + 3 * i] = (int16_t)(row[i] & RULE_SOUND);
        out[2 + 3 * i] = (row[i] & RULE_SOURCE) ? (int16_t)ph : -1;
        out[3 + 3 * i] = i == 0 && action < RULE_FROM ? (int16_t)action : 0;
    }
    if (out[0] && action >= RULE_FROM)
        out[2] = (int16_t)(action - RULE_FROM);
    return 1 + 3 * out[0];
}
#endif
