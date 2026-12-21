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

/* Verify a sequence of independently terminating programs. Offsets
   must point at program starts, never at operands or inner guards.
   The end of every conditional block is an instruction boundary. */
static bool scopes(clarus_seg_vm *seg, const uint8_t *p, size_t size, uint32_t phones, uint32_t sounds)
{
    if (size < 2)
        return false;
    unsigned masks = clarus_rule_word(p);
    size_t header = 2u + masks * CLARUS_RULE_MASK + phones * 2u;
    if (header >= size || size - header > UINT16_MAX)
        return false;
    const uint8_t *code = p + header, *offsets = code - phones * 2u;
    bool found[CLARUS_RULE_EDGE] = { false };
    uint16_t limit[RULE_DEPTH + 1];
    unsigned at = 0, depth = 0;
    limit[0] = (uint16_t)(size - header);
    bool start = true;
    while (at < limit[0]) {
        if (start) {
            for (unsigned i = 0; i < phones; i++)
                if (clarus_rule_word(offsets + 2 * i) == at)
                    found[i] = true;
            start = false;
        }
        unsigned end = limit[depth], op = code[at];
        if (op & RULE_IF) {
            if ((op & RULE_SLOT) >= RULE_INPUTS || depth == RULE_DEPTH || end - at < RULE_GUARD ||
                clarus_rule_word(code + at + 1) >= RULE_SINGLE + masks)
                return false;
            unsigned span = clarus_rule_word(code + at + 3);
            at += RULE_GUARD;
            if (!span || span > end - at)
                return false;
            limit[++depth] = (uint16_t)(at + span);
            continue;
        }
        at++;
        if (op == RULE_ADD || op == RULE_LINK) {
            if (at == end || !code[at] || code[at] >= sounds)
                return false;
            at++;
        } else if (op >= RULE_EMIT) {
            unsigned n = op - RULE_EMIT + 1;
            if (n > RULE_SOUNDS || n * 3 > end - at)
                return false;
            for (unsigned i = 0; i < n; i++, at += 3)
                if (!code[at] || code[at] >= sounds || code[at + 1] >= phones + 2 || code[at + 2] > 4)
                    return false;
        } else if (op != RULE_LINKED && op >= RULE_FROM + phones) {
            return false;
        }
        if (!depth)
            start = true;
        else if (at != end)
            return false;
        while (depth && at == limit[depth])
            depth--;
    }
    if (!start)
        return false;
    for (unsigned i = 0; i < phones; i++)
        if (!found[i])
            return false;
    seg->offsets = offsets;
    seg->vm.masks = p + 2;
    seg->vm.code = code;
    return true;
}

int clarus_seg_open(clarus_seg_vm *seg, const uint8_t *bytes, size_t size, uint32_t phones, uint32_t sounds,
                    uint32_t schema)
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
    if (schema == RULE_SCOPED) {
        if (!scopes(seg, bytes + 2u * phones, size - 2u * phones, phones, sounds))
            return CLARUS_E_DATA;
    } else if (schema != RULE_SEG_VERSION ||
               clarus_rule_open(&seg->vm, bytes + 2u * phones, size - 2u * phones,
                                RULE_PREV2, RULE_FROM + phones) != CLARUS_E_OK)
        return CLARUS_E_DATA;
    seg->spelling = bytes;
    seg->count = phones;
    return CLARUS_E_OK;
}

static const uint8_t *select_spelling(const clarus_seg_vm *seg, const uint8_t *input)
{
    const uint8_t *pc = seg->vm.code + clarus_rule_word(seg->offsets + 2 * input[RULE_PH]);
    while (*pc & RULE_IF) {
        unsigned v = input[*pc & RULE_SLOT], id = clarus_rule_word(pc + 1);
        bool hit = id < RULE_SINGLE ? v == id :
                   v < RULE_SINGLE && (seg->vm.masks[(id - RULE_SINGLE) * CLARUS_RULE_MASK + (v >> 3)]
                                       & (1u << (v & 7)));
        pc += RULE_GUARD + (hit == ((*pc & RULE_NOT) != 0) ? clarus_rule_word(pc + 3) : 0);
    }
    return pc;
}

int clarus_seg_run(const clarus_seg_vm *seg, const uint8_t input[RULE_INPUTS], int16_t *out, unsigned *clause)
{
    unsigned ph = input[RULE_PH];

    if (ph >= seg->count)
        return 0;
    const uint8_t *row = seg->spelling + 2 * ph;
    const uint8_t *pc = seg->offsets ? select_spelling(seg, input) : NULL;
    unsigned action = pc ? *pc : clarus_rule_run(&seg->vm, input, clause);
    if (pc && clause)
        *clause = (unsigned)(pc - seg->vm.code);
    if (action >= RULE_EMIT) {
        out[0] = (int16_t)(action - RULE_EMIT + 1);
        for (int i = 1; i <= 3 * out[0]; i += 3) {
            out[i] = pc[i];
            out[i + 1] = (int16_t)(pc[i + 1] - 2);
            out[i + 2] = pc[i + 2];
        }
        return 1 + 3 * out[0];
    }

    out[0] = action == RULE_MUTE || !row[0] ? 0 : row[1] ? 2 : 1;
    for (int i = 0; i < out[0]; i++) {
        out[1 + 3 * i] = (int16_t)(row[i] & RULE_SOUND);
        out[2 + 3 * i] = (row[i] & RULE_SOURCE) ? (int16_t)ph : -1;
        out[3 + 3 * i] = i == 0 && action < RULE_FROM ? (int16_t)action : 0;
    }
    if (action == RULE_ADD || action == RULE_LINK) {
        int at = 1 + 3 * out[0]++;
        out[at] = pc[1];
        out[at + 1] = -1;
        out[at + 2] = action == RULE_LINK ? 4 : 0;
    } else if (out[0] && action == RULE_LINKED)
        out[3] = 4;
    else if (out[0] && action >= RULE_FROM)
        out[2] = (int16_t)(action - RULE_FROM);
    return 1 + 3 * out[0];
}
#endif
