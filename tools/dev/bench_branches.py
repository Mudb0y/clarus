#!/usr/bin/env python3
"""Measure exact and translated subtree sharing on compiled Clarus packs.

Pass the paths to pack_TAG.pack printed by zig build check-rules -Dfuse-rules.
Uses only trusted local compiler output. Integer operands, including set and
record indices, are decoded in the destination model's own namespace.
"""

import argparse
from collections import Counter
import itertools
import lzma
from pathlib import Path
import struct

EXACT, OFFSET = 224, 225


def sections(path):
    pack = path.read_bytes()
    for i in range(struct.unpack_from('<I', pack, 12)[0]):
        name, start, length = struct.unpack_from('<24sII', pack, 32 + i * 40)
        name = name.rstrip(b'\0').decode()
        if name not in ('model/timing', 'model/pitch', 'model/targets'):
            continue
        # Tags 224 and 225 belong to the sharing experiment here. Expand
        # the section's own short guards before using those tags.
        model = expand_guards(memoryview(pack)[start:start + length])
        version, = struct.unpack_from('<I', model, 4)
        assert model[:4] == b'CLMB' and version in (3, 4, 5)
        offset, size = struct.unpack_from('<II', model, 32)
        if size:
            yield path.stem.removeprefix('pack_'), name, version == 5, bytes(model[offset:offset + size])


def varint(x):
    return bytes([x]) if x < 128 else bytes([128 | (x & 127)]) + varint(x >> 7)


def leaf(x):
    if 0 <= x < 48:
        return bytes([x])
    if 48 <= x < 48 + 77 * 256:
        return bytes([48 + (x - 48) // 256, (x - 48) % 256])
    if -32768 <= x < 0:
        return b'\x7d' + struct.pack('<h', x)
    if 0 <= x <= 65535:
        return b'\x7e' + struct.pack('<H', x)
    return b'\x7f' + struct.pack('<i', x)


GUARD_INDEX = 0x100
TIME16 = 0x200
BIT_ROWS = 0x400
VALUES = 0x800
PREFIX = 0x1000


def layout(model):
    version, = struct.unpack_from('<I', model, 4)
    if version & PREFIX:
        if not version & BIT_ROWS:
            raise ValueError('unsupported prefix layout')
        version ^= PREFIX
    if version & VALUES:
        if not version & BIT_ROWS:
            raise ValueError('unsupported value layout')
        version ^= VALUES
    if version & BIT_ROWS:
        if not version & GUARD_INDEX or version & ~(GUARD_INDEX | TIME16 | BIT_ROWS) not in (13, 15):
            raise ValueError('unsupported bitcode layout')
        version ^= BIT_ROWS
    if version & (GUARD_INDEX | TIME16):
        version &= ~(GUARD_INDEX | TIME16)
        if version not in (13, 14, 15):
            raise ValueError('unsupported ordered layout flags')
    return version


class Guards(list):
    features = ()


def guard_table(model):
    """Expand the INT dictionary into ordinary format 5 comparisons."""
    version = layout(model)
    if version == 14:
        version = 8
    if version not in (6, 7, 8, 9, 10, 11, 12, 13, 15):
        return ()
    offset, count = struct.unpack_from('<II', model, 16 + 11 * 8)
    size = 104 if version >= 10 else 32
    if count < (110 if version >= 10 else 32):
        raise ValueError('missing guard dictionary')
    sets, = struct.unpack_from('<I', model, 20 + 3 * 8)
    if version == 15:
        sets &= (1 << 26) - 1
    table = Guards()
    if version >= 10:
        start = offset + (count - 110) * 4
        table.features = model[start:start + 24]
    for i in range(count - size, count):
        feature, op, arg = struct.unpack_from('<BBh', model, offset + i * 4)
        value = arg if op == 1 else (arg << 1) ^ (arg >> 15)
        if op not in (1, 2, 3) or not 0 <= value < 127 or (op == 1 and arg >= sets):
            raise ValueError('invalid short guard')
        tag = 128 + (op - 1) * 32 + min(feature, 31)
        table.append(bytes([tag, value]) if feature < 31 else bytes([tag, feature, value]))
    return table


def answer_groups(model):
    """Read signed answer lists, one per 1024 instructions."""
    if layout(model) not in (9, 10, 11, 12, 13, 15):
        return ()
    start, words = struct.unpack_from('<II', model, 16 + 8 * 4)
    header, = struct.unpack_from('<I', model, start)
    if header < 4 or header % 2 or header > 2 * words:
        raise ValueError('invalid answer directory')
    offsets = struct.unpack_from(f'<{header // 2}I', model, start)
    if 2 * words - offsets[-1] not in (0, 1):
        raise ValueError('invalid answer length')
    groups = []
    for lo, hi in zip(offsets, offsets[1:]):
        if not 0 < hi - lo <= 1024 or hi > 2 * words:
            raise ValueError('invalid answer group')
        values = struct.unpack_from(f'<{hi - lo}h', model, start + 2 * lo)
        if len(set(values)) != len(values):
            raise ValueError('duplicate answer')
        groups.append(values)
    return groups


def page_index(blocks, guards, split=False):
    """Derive carry bits and the next strictly smaller depth for each block."""
    size = 4 if split else 6 if guards else 8
    page = 8 if split else 16
    bases = [block[0] for block in blocks[::page]]
    result = bytearray((size * len(blocks) + 3) & ~3)
    later = []
    for i in reversed(range(len(blocks))):
        start, depth, minimum, pending = blocks[i]
        while later and blocks[later[-1]][2] >= minimum:
            later.pop()
        skip = (later[-1] if later else len(blocks)) - i
        later.append(i)
        relative = start - bases[i // page]
        if depth > 31 or minimum > 31 or relative > 4095:
            raise ValueError('block exceeds page limits')
        info = relative | (depth << 12) | (minimum << 17) | (min(1023, skip) << 22)
        carry = sum(1 << bit for bit in pending)
        if split:
            struct.pack_into('<I', result, size * i, info)
        else:
            struct.pack_into('<HI' if guards else '<II', result, size * i, carry, info)
    return result + struct.pack(f'<{len(bases)}I', *bases)


def prefix_table(model, start):
    """Check all replicated decode cells and the canonical prefix order."""
    payload = (4, 6, 6, 6, 10, 15, 4, 7, 10, 17, 5, 4, 7)
    table = []
    order = {}
    for i, cell in enumerate(struct.unpack_from('<256H', model, start)):
        symbol, length, width = cell & 255, ((cell >> 8) & 7) + 1, (cell >> 11) + 1
        if symbol >= 208:
            raise ValueError('unknown packed symbol')
        if symbol < 104:
            size = feature = 0
        else:
            size = payload[(symbol - 104)//8]
            feature = 7 if symbol % 8 == 7 else 0
        if width != size + feature + length:
            raise ValueError('incorrect prefix width')
        rev = int(f'{i:08b}'[::-1], 2)
        key = (length, symbol)
        first = order.setdefault(key, rev)
        if rev >> (8-length) != first >> (8-length):
            raise ValueError('duplicate packed symbol')
        table.append((symbol, length, size, feature))
    code = 0
    for (length, symbol), rev in sorted(order.items()):
        if code != rev:
            raise ValueError('invalid prefix order')
        code += 256 >> length
    if code != 256 or len({symbol for length, symbol in order}) != len(order):
        raise ValueError('invalid prefix lengths')
    return table


def expand_prefixes(model, positions=None):
    """Reconstruct uniform guard tags and both levels of the bit index."""
    version, = struct.unpack_from('<I', model, 4)
    if not version & PREFIX:
        return model
    layout(model)
    spans = [struct.unpack_from('<II', model, 16 + 8*i) for i in range(15)]
    (outs, nout), (nodes, size), (sets, _) = spans[1:4]
    index, words = spans[14]
    count, guard_bits, answer_bits = struct.unpack_from('<III', model, nodes)
    book = nodes + 12 + 8*((count+1023)//1024)
    shape = book + 512
    guards = shape + (count+7)//8
    answers = guards + (guard_bits+7)//8
    if (not count or sets != nodes + ((size+3) & ~3) or index + 4*words != len(model)
            or answers + (answer_bits+7)//8 + 4 != nodes + size or
            (guard_bits % 8 and model[answers-1] >> (guard_bits % 8))):
        raise ValueError('invalid prefix extent')
    table = prefix_table(model, book)
    result = bytearray(model[:book])
    result.extend(model[shape:guards])
    gp = uniform = pending = depth = 0
    blocks, previous = [], []
    payload = struct.Struct('<I').unpack_from
    outputs = {}
    for i in range(nout):
        o = outs + 20*i
        if model[o+4] in (16, 17):
            start, ordinal = struct.unpack_from('<II', model, o + 8)
            outputs[ordinal] = (i, start, o+8)
    for i in range(count):
        if i in outputs:
            row, start, offset = outputs[i]
            if start & 0xffffff != gp:
                raise ValueError('incorrect prefix offset')
            if positions is not None:
                positions[row] = gp
            struct.pack_into('<I', result, offset, uniform | (start & 0xff000000))
        if i % 1024 == 0:
            base, = struct.unpack_from('<H', model, nodes + 16 + 8*(i//1024))
        if (i + depth)//32 == len(blocks):
            blocks.append([gp, depth, 255, []])
            previous.append([uniform, depth, 255, []])
        if not model[shape + i//8] & (1 << (i%8)):
            depth = max(0, depth-1)
            blocks[-1][2] = previous[-1][2] = min(blocks[-1][2], depth)
            continue
        depth += 1
        if gp >= guard_bits:
            raise ValueError('truncated prefix')
        lead = (payload(model, guards + gp//8)[0] >> (gp%8)) & 255
        sym, length, bits, feature = table[lead]
        gp += length
        if gp + bits + feature > guard_bits:
            raise ValueError('truncated prefix value')
        if sym < 104:
            code, width = 24 + sym, 7
        else:
            kind, slot = divmod(sym-104, 8)
            value = payload(model, guards + gp//8)[0] >> (gp%8)
            gp += bits + feature
            feat = (value >> bits) & 127
            x = value & ((1 << bits) - 1)
            if kind < 6:
                if kind in (2, 3):
                    x += base + 64*(kind-2)
                if x < 64:
                    arg, span = x*2, 7
                elif 0 <= x-base < 128:
                    arg, span = (x-base)*4+1, 9
                else:
                    arg, span = x*4+3, 17
                tag = slot
            elif kind < 10:
                z = x if kind == 9 else 2*x
                arg, span = z*2 + (z >= 512), 18 if z >= 512 else 10
                tag = 8+slot
            else:
                arg, span = x if kind == 12 else 2*(x + 32*(kind == 11)), 7
                tag = 16+slot
            code, width = tag | (arg << 7), 7 + span
            if feature:
                code |= feat << width
                width += feature
        pending |= code << (uniform % 8)
        for _ in range((uniform%8 + width)//8):
            result.append(pending & 255)
            pending >>= 8
        uniform += width
    if gp != guard_bits or depth or page_index(blocks, True, True) != model[index:]:
        raise ValueError('invalid prefix index or guard length')
    if uniform % 8:
        result.append(pending)
    result.extend(model[answers:nodes+size])
    struct.pack_into('<I', result, nodes + 4, uniform)
    struct.pack_into('<I', result, 20 + 8*2, len(result)-nodes)
    result.extend(bytes(-len(result) % 4))
    added = len(result) - sets
    result.extend(model[sets:index])
    result.extend(page_index(previous, True, True))
    for i in range(3, 15):
        struct.pack_into('<I', result, 16 + 8*i, spans[i][0]+added)
    struct.pack_into('<II', result, 4, version ^ PREFIX, len(result))
    return bytes(result)


def expand_values(model, positions=None):
    """Recover the original local IDs from base deltas and sparse exceptions."""
    version, = struct.unpack_from('<I', model, 4)
    if not version & VALUES:
        return model
    layout(model)
    spans = [struct.unpack_from('<II', model, 16 + 8*i) for i in range(15)]
    (nodes, size), (sets, _), (pool, words), (records, _) = spans[2:6]
    if sets != nodes + ((size + 3) & ~3) or records != pool + 4*words or records > len(model):
        raise ValueError('invalid value pool extent')
    count, guard_bits, answer_bits = struct.unpack_from('<III', model, nodes)
    groups = (count + 1023) // 1024
    shape = nodes + 12 + groups*8 + (512 if version & PREFIX else 0)
    answers = shape + (count + 7)//8 + (guard_bits + 7)//8
    end = answers + (answer_bits + 7)//8
    if not count or end + 4 != nodes + size or any(model[end:sets]) or groups + 1 >= words:
        raise ValueError('invalid value pool size')
    if answer_bits % 8 and model[end - 1] >> (answer_bits % 8):
        raise ValueError('invalid value padding')
    offsets = struct.unpack_from(f'<{groups+1}I', model, pool)
    if (offsets[0] != 4*(groups+1) or not 4 <= 4*words - offsets[-1] <= 7
            or any(model[pool + offsets[-1]:records])):
        raise ValueError('invalid value offsets or tail')
    result = bytearray(model[:answers])
    directory = bytearray(offsets[0])
    struct.pack_into('<I', directory, 0, len(directory)//2)
    ap = rank = old_ap = pending = 0

    def field(p, i, width):
        bit = i*width
        x, = struct.unpack_from('<I', model, p + bit//8)
        return (x >> (bit % 8)) & ((1 << width) - 1)

    for g, (start, stop) in enumerate(zip(offsets, offsets[1:])):
        p = pool + start
        if start + 8 > stop or stop > offsets[-1]:
            raise ValueError('invalid value group span')
        base, first, n, bits, blocks = struct.unpack_from('<hHHBB', model, p)
        at = nodes + 12 + g*8
        bias, first_set, width, extra = struct.unpack_from('<IHBB', model, at)
        length = min(count - g*1024, 1024)
        flags = model[shape + 128*g:shape + 128*g + (length + 7)//8]
        total = length - int.from_bytes(flags, 'little').bit_count()
        common = 1 << width
        if (total <= 0 or n > total or first != rank % 65536 or bits > 16 or width + extra > 16
                or bias != (ap - rank*width) & 0xffffffff or ap + total*width > answer_bits):
            raise ValueError('invalid value group header')
        if extra:
            if (blocks != (total+63)//64 or common > n
                    or width + extra != (bits if n == common else (n-common-1).bit_length())):
                raise ValueError('invalid exception width')
        elif blocks or width != ((n-1).bit_length() if n else bits):
            raise ValueError('invalid direct width')
        table = p + 8
        masks = table + (n*bits+7)//8
        high = masks + 10*blocks
        if high > pool + stop or (n*bits % 8 and model[masks-1] >> (n*bits % 8)):
            raise ValueError('invalid value table')
        if positions is not None:
            positions[g] = (ap, rank, width)
        ids = {}
        selected = []
        rare = 0
        for i in range(total):
            raw, = struct.unpack_from('<I', model, answers + ap//8)
            code = (raw >> (ap % 8)) & (common-1)
            ap += width
            literal = not n
            if extra:
                if i % 64 == 0:
                    prev, mask = struct.unpack_from('<HQ', model, masks + 10*(i//64))
                    if prev != rare or mask >> min(64, total - i):
                        raise ValueError('invalid exception mask')
                if mask & (1 << (i % 64)):
                    if (rare+1)*extra > (pool+stop-high)*8:
                        raise ValueError('missing exception')
                    code |= field(high, rare, extra) << width
                    rare += 1
                    literal = n == common
                    if not literal:
                        code += common
            if not literal:
                if code >= n:
                    raise ValueError('invalid exception ID')
                code = field(table, code, bits)
            value = base + code
            if value > 32767:
                raise ValueError('value outside the signed range')
            selected.append(ids.setdefault(value, len(ids)))
        if (high + (rare*extra+7)//8 != pool + stop or
                (rare*extra % 8 and model[pool+stop-1] >> (rare*extra % 8))):
            raise ValueError('invalid exception extent')
        directory.extend(struct.pack(f'<{len(ids)}h', *ids))
        struct.pack_into('<I', directory, 4*(g+1), len(directory)//2)
        old_width = (len(ids)-1).bit_length()
        struct.pack_into('<IHBB', result, at, (old_ap-rank*old_width) & 0xffffffff, first_set, old_width, 0)
        for i in selected:
            pending |= i << (old_ap % 8)
            complete = (old_ap % 8 + old_width)//8
            for _ in range(complete):
                result.append(pending & 255)
                pending >>= 8
            old_ap += old_width
        rank += total
    if ap != answer_bits:
        raise ValueError('incorrect low bit length')
    if old_ap % 8:
        result.append(pending)
    result.extend(bytes(4))
    struct.pack_into('<I', result, nodes + 8, old_ap)
    struct.pack_into('<I', result, 20 + 8*2, len(result)-nodes)
    result.extend(bytes(-len(result) % 4))
    added = len(result) - sets
    result.extend(model[sets:pool])
    directory.extend(bytes(-len(directory) % 4))
    result.extend(directory)
    struct.pack_into('<I', result, 20 + 8*4, len(directory)//4)
    for i in range(3, 15):
        change = added if i <= 4 else len(result)-records
        struct.pack_into('<I', result, 16 + 8*i, spans[i][0]+change)
    result.extend(model[records:])
    struct.pack_into('<II', result, 4, version ^ VALUES, len(result))
    return bytes(result)


def expand_bit_rows(model, charges=None):
    """Check all three streams and reconstruct the dense bytecode and skip masks."""
    version, = struct.unpack_from('<I', model, 4)
    positions, guards_at = {}, {}
    original_size, = struct.unpack_from('<I', model, 36)
    if version & PREFIX:
        model = expand_prefixes(model, guards_at)
        version ^= PREFIX
    if version & VALUES:
        model = expand_values(model, positions)
        version ^= VALUES
    if not version & BIT_ROWS:
        return model
    layout(model)
    spans = [struct.unpack_from('<II', model, 16 + 8*i) for i in range(15)]
    (outs, nout), (nodes, size), (sets, _) = spans[1:4]
    index, words = spans[14]
    if sets != nodes + ((size + 3) & ~3) or index + 4*words != len(model):
        raise ValueError('invalid bitcode extent')
    count, guard_bits, answer_bits = struct.unpack_from('<III', model, nodes)
    groups = answer_groups(model)
    if not count or len(groups) != (count + 1023) // 1024:
        raise ValueError('invalid bitcode group count')
    shape = nodes + 12 + 8*len(groups)
    guards = shape + (count + 7)//8
    answers = guards + (guard_bits + 7)//8
    end = answers + (answer_bits + 7)//8
    if end + 4 != nodes + size or any(model[end:sets]):
        raise ValueError('invalid bitcode padding')
    for start, n in [(shape, count), (guards, guard_bits), (answers, answer_bits)]:
        if n % 8 and model[start + n//8] >> (n % 8):
            raise ValueError('nonzero unused bits')
    result = bytearray(model[:nodes])
    blocks, plain = [], []
    ordinal = rank = depth = gp = ap = rows = 0
    next_set = 127
    payload = struct.Struct('<I').unpack_from
    starts = []
    for i in range(nout):
        o = outs + 20*i
        if model[o+4] not in (16, 17):
            continue
        a, b, entries = struct.unpack_from('<III', model, o + 8)
        if (a, b) != (gp | (rows << 24), ordinal) or not entries or ordinal + 2*entries - 1 > count:
            raise ValueError('incorrect packed output start')
        low = ap
        if positions:
            first, before, stride = positions[ordinal//1024]
            low = first + (rank - before)*stride
        head = 12 + 8*(ordinal//1024 + 1) + (512 if guards_at else 0)
        start = head + (ordinal + 7)//8 + (guards_at.get(i, gp) + 7)//8 + (low + 7)//8
        starts.append((i, start if ordinal else 0))
        struct.pack_into('<I', result, o + 8, len(result) - nodes)
        rows += 1
        for token in range(2*entries - 1):
            if ordinal % 1024 == 0:
                g = ordinal//1024
                bias, base, width, zero = struct.unpack_from('<IHBB', model, nodes + 12 + 8*g)
                if (width != (len(groups[g]) - 1).bit_length() or zero or base != next_set
                        or bias != (ap - rank*width) & 0xffffffff):
                    raise ValueError('invalid packed group')
            at = (ordinal + depth)//2
            if at//16 == len(blocks):
                blocks.append([gp, depth, 255, []])
                plain.append([len(result) - nodes, depth, 255, []])
            if model[shape + ordinal//8] & (1 << (ordinal % 8)):
                if gp + 7 > guard_bits:
                    raise ValueError('missing packed guard')
                tag = 128 | ((payload(model, guards + gp//8)[0] >> (gp % 8)) & 127)
                result.append(tag)
                gp += 7
                if tag < 152:
                    bits = payload(model, guards + gp//8)[0] >> (gp % 8)
                    if tag < 136:
                        if not bits & 1:
                            value, length = (bits >> 1) & 63, 7
                        elif not bits & 2:
                            value, length = base + ((bits >> 2) & 127), 9
                        else:
                            value, length = (bits >> 2) & 32767, 17
                        next_set += value == next_set
                    elif tag < 144:
                        length = 18 if bits & 1 else 10
                        value = (bits & ((1 << length) - 1)) >> 1
                    else:
                        value, length = bits & 127, 7
                    if tag & 7 == 7:
                        result.append((bits >> length) & 127)
                        length += 7
                    gp += length
                    result.extend(varint(value))
                plain[-1][3].append(15 - at % 16)
                depth += 1
            else:
                if (not depth) != (token == 2*entries - 2):
                    raise ValueError('invalid answer position')
                if ap + width > answer_bits:
                    raise ValueError('missing packed answer')
                value = (payload(model, answers + ap//8)[0] >> (ap % 8)) & ((1 << width) - 1)
                if value >= len(groups[g]):
                    raise ValueError('invalid packed answer')
                if value >= 124:
                    value -= 124
                    result.append(124 + (value >> 8))
                result.append(value & 255)
                ap += width
                rank += 1
                depth = max(0, depth - 1)
                if plain[-1][3]:
                    plain[-1][3].pop()
                blocks[-1][2] = plain[-1][2] = min(plain[-1][2], depth)
            ordinal += 1
        if depth:
            raise ValueError('open guard at end of output')
    if (ordinal, gp, ap) != (count, guard_bits, answer_bits) or model[index:] != page_index(blocks, True, True):
        raise ValueError('incorrect bitcode index or length')
    if charges is not None:
        starts.append((nout, original_size))
        charges.update({i: after - start for (i, start), (_, after) in zip(starts, starts[1:])})
    struct.pack_into('<I', result, 20 + 8*2, len(result) - nodes)
    result.extend(bytes(-len(result) % 4))
    added = len(result) - sets
    result.extend(model[sets:index])
    old_index = page_index(plain, True)
    for i in range(3, 15):
        struct.pack_into('<I', result, 16 + 8*i, spans[i][0] + added)
    struct.pack_into('<I', result, 20 + 8*14, len(old_index)//4)
    result.extend(old_index)
    struct.pack_into('<II', result, 4, version ^ BIT_ROWS, len(result))
    return bytes(result)


def expand_times(model):
    """Recover every original shape and exact numerator, denominator and time offset."""
    model = expand_bit_rows(model)
    version, = struct.unpack_from('<I', model, 4)
    if not version & TIME16:
        return model
    layout(model)
    spans = [struct.unpack_from('<II', model, 16 + 8*i) for i in range(15)]
    (shapes, n), (forms, count), (end, _) = spans[7:10]
    if (forms != shapes + ((2*n + 3) & ~3) or end != forms + ((2*count + 3) & ~3)
            or end > len(model) or any(model[shapes + 2*n:forms]) or any(model[forms + 2*count:end])):
        raise ValueError('invalid time table extent')
    result = bytearray(model[:shapes])
    ends = struct.unpack_from(f'<{n}H', model, shapes) if n else range(1, count + 1)
    first = 0
    for limit in ends:
        if not first <= limit <= min(first + 8, count):
            raise ValueError('invalid shape end')
        result.extend(struct.pack('<II', first, limit - first))
        first = limit
    if first != count:
        raise ValueError('incomplete shape table')
    ratios = [(1, 2), (1, 3), (2, 3), (1, 4), (3, 4), (1, 5), (2, 5), (3, 5), (4, 5)]
    begin = len(result)
    for code, in struct.iter_unpack('<H', model[forms:forms + 2*count]):
        pair, pos = divmod(code, 128)
        a, b = divmod(pair, 24)
        if a == b:
            num, den, offset = 0, 1, pos - 64
        elif pos == 0:
            raise ValueError('invalid percentage')
        elif pos <= 100:
            num, den, offset = pos, 100, 0
        else:
            ratio, delta = divmod(pos - 101, 3)
            num, den = ratios[ratio]
            offset = delta - 1
        result.extend(struct.pack('<BBBBi', a, b, num, den, offset))
    added = len(result) - end
    result.extend(model[end:])
    struct.pack_into('<II', result, 4, version ^ TIME16, len(result))
    struct.pack_into('<II', result, 20 + 8*7, len(ends), begin)
    for i in range(9, 15):
        struct.pack_into('<I', result, 16 + i*8, spans[i][0] + added)
    return bytes(result)


def expand_guard_index(model):
    """Check all six-byte blocks and reproduce the old eight-byte blocks."""
    model = expand_times(model)
    version, = struct.unpack_from('<I', model, 4)
    if not version & GUARD_INDEX:
        return model
    nodes, size = struct.unpack_from('<II', model, 16 + 8 * 2)
    index, words = struct.unpack_from('<II', model, 16 + 8 * 14)
    reader = Reader(memoryview(model)[nodes:nodes+size], guard_table(model), answer_groups(model))
    plain, compact = [], []
    ordinal = depth = 0
    while reader.pos < size:
        start = reader.pos
        answer = isinstance(reader.operand(), int)
        after = max(0, depth - 1) if answer else depth + 1
        for blocks, at, bits in ((plain, ordinal, 32), (compact, (ordinal + depth) // 2, 16)):
            if at // bits == len(blocks):
                blocks.append([start, depth, 255, []])
            block = blocks[-1]
            if answer:
                block[2] = min(block[2], after)
                if block[3]:
                    block[3].pop()
            else:
                block[3].append(bits - 1 - at % bits)
        ordinal += 1
        depth = after
    if (depth or reader.pos != size or index + 4 * words != len(model)
            or model[index:] != page_index(compact, True)):
        raise ValueError('incorrect guard index')
    result = bytearray(model[:index]) + page_index(plain, False)
    struct.pack_into('<II', result, 4, layout(model), len(result))
    struct.pack_into('<I', result, 20 + 8 * 14, (len(result) - index) // 4)
    return bytes(result)


def expand_sounds(model):
    """Restore the six-byte masks and high category slots of format 13."""
    model = expand_guard_index(model)
    if struct.unpack_from('<I', model, 4)[0] != 15:
        return model
    spans = [struct.unpack_from('<II', model, 16 + 8*i) for i in range(15)]
    sets, shape = spans[3]
    width, count = divmod(shape, 1 << 26)
    ints, words = spans[11]
    end = spans[4][0]
    if not width or not count or words < 126 or end != sets + ((width * count + 31) // 32) * 4:
        raise ValueError('invalid packed sound tables')
    start = ints + (words - 126) * 4
    slots = model[start:start + 64]
    if sorted(x for x in slots if x != 255) != list(range(width)):
        raise ValueError('invalid sound category map')
    high = bytearray([255] * 32)
    pairs = []
    next_bit = 32
    for bit, slot in enumerate(slots):
        if slot == 255:
            continue
        if bit >= 32:
            if next_bit == 48:
                raise ValueError('too many high categories for format 13')
            high[bit - 32] = next_bit
            bit = next_bit
            next_bit += 1
        pairs.append((slot, bit))
    result = bytearray(model[:sets])
    source = iter(model[sets:end])
    bits = avail = 0
    for _ in range(count):
        while avail < width:
            bits |= next(source) << avail
            avail += 8
        mask = sum(((bits >> slot) & 1) << bit for slot, bit in pairs)
        result.extend(mask.to_bytes(6, 'little'))
        avail -= width
        bits >>= width
    if bits or any(source):
        raise ValueError('nonzero padding after sound masks')
    result.extend(bytes(-len(result) % 4))
    added = len(result) - end
    result.extend(model[end:start])
    result.extend(high)
    result.extend(model[start + 64:])
    struct.pack_into('<II', result, 4, 13, len(result))
    struct.pack_into('<I', result, 20 + 8*3, count)
    for i, (offset, n) in enumerate(spans):
        if i >= 4:
            struct.pack_into('<II', result, 16 + i * 8, offset + added - 32 * (i > 11),
                             n - 8 * (i == 11))
    return bytes(result)


def expand_checks(model):
    """Expand shared keys and literal value references, preserving the original check order."""
    model = expand_sounds(model)
    version, = struct.unpack_from('<I', model, 4)
    if version not in (13, 14):
        return model
    spans = [struct.unpack_from('<II', model, 16 + 8*i) for i in range(15)]
    outputs, nout = spans[1]
    start, size = spans[12]
    end = spans[13][0]
    if end != start + ((size + 3) & ~3) or end > len(model):
        raise ValueError('invalid check table')
    r = Reader(memoryview(model)[start:start + size])
    count = r.uint() if size else 0
    data = bytearray(varint(count)) if count else bytearray()
    keys = None
    for _ in range(count):
        before = r.pos
        tag = r.uint()
        index = tag >> 2
        if index >= nout:
            raise ValueError('unknown check output')
        form = model[outputs + index * 20 + 4] == 4
        if not tag & 1:
            n = r.uint()
            if n > 256 or r.pos + n > size:
                raise ValueError('invalid check keys')
            keys = r.data[r.pos:r.pos + n]
            r.pos += n
        if keys is None:
            raise ValueError('missing check keys')
        data.extend(varint(index) + varint(len(keys)))
        values = r
        if tag & 2:
            distance = r.uint()
            if not 0 < distance <= before:
                raise ValueError('invalid check reference')
            values = Reader(r.data[before - distance:before])
        for j, k in enumerate(keys):
            if form and k != j:
                raise ValueError('invalid form position')
            if not form:
                data.append(k)
            v = values.uint()
            data.extend(varint(131070 if v == 127 else 127 if v == 131070 else v))
        data.extend(varint(r.uint()) + varint(r.uint()))
    if r.pos != size or (size and not count):
        raise ValueError('invalid check length')
    result = bytearray(model[:start]) + data
    result.extend(bytes(-len(result) % 4))
    added = len(result) - end
    result.extend(model[end:])
    # The sole zero offset has the same padded bytes as a 32-bit zero.
    version = 8 if version == 14 else 12 if spans[5][1] > 1 else 11
    struct.pack_into('<II', result, 4, version, len(result))
    struct.pack_into('<I', result, 20 + 8 * 12, len(data))
    for i in (13, 14):
        struct.pack_into('<I', result, 16 + 8*i, spans[i][0] + added)
    return bytes(result)


def expand_offsets(model):
    """Restore the 32-bit record offsets and aligned table positions of format 11."""
    model = expand_checks(model)
    if struct.unpack_from('<I', model, 4)[0] != 12:
        return model
    spans = [struct.unpack_from('<II', model, 16 + 8*i) for i in range(15)]
    start, count = spans[5]
    stop, length = spans[6]
    if stop != start + ((2 * count + 3) & ~3) or stop + 2 * length > len(model):
        raise ValueError('invalid record table position')
    offsets = struct.unpack_from(f'<{count}H', model, start)
    if not offsets or offsets[0] or offsets[-1] != length or any(x > y for x, y in zip(offsets, offsets[1:])):
        raise ValueError('invalid record offsets')
    result = bytearray(model[:start])
    result.extend(struct.pack(f'<{count}I', *offsets))
    added = len(result) - stop
    result.extend(model[stop:])
    struct.pack_into('<II', result, 4, 11, len(result))
    for i in range(6, len(spans)):
        struct.pack_into('<I', result, 16 + 8*i, spans[i][0] + added)
    return bytes(result)


def expand_slim(model):
    """Restore format 10 masks by inverting the high category map."""
    model = expand_offsets(model)
    if struct.unpack_from('<I', model, 4)[0] != 11:
        return model
    spans = [struct.unpack_from('<II', model, 16 + 8*i) for i in range(15)]
    sets, count = spans[3]
    ints, words = spans[11]
    if words < 118 or spans[4][0] != sets + ((6 * count + 3) & ~3):
        raise ValueError('invalid slim tables')
    start = ints + (words - 118) * 4
    slots = []
    for i, value in enumerate(model[start:start + 32]):
        if value == 255:
            continue
        if value != 32 + len(slots) or value >= 48:
            raise ValueError('invalid high category map')
        slots.append(i)
    result = bytearray(model[:sets])
    for i in range(count):
        low, high = struct.unpack_from('<IH', model, sets + 6*i)
        if high >> len(slots):
            raise ValueError('unknown high category')
        word = sum(1 << v for j, v in enumerate(slots) if (high >> j) & 1)
        result.extend(struct.pack('<II', low, word))
    added = len(result) - spans[4][0]
    result.extend(model[spans[4][0]:start])
    result.extend(model[start + 32:])
    struct.pack_into('<II', result, 4, 10, len(result))
    for i, (offset, n) in enumerate(spans):
        if i >= 4:
            struct.pack_into('<II', result, 16 + i * 8, offset + added - 32 * (i > 11),
                             n - 8 * (i == 11))
    return bytes(result)


def expand_dense(model):
    """Restore format 9, selecting its 32 guards independently by bytes saved."""
    model = expand_slim(model)
    if struct.unpack_from('<I', model, 4)[0] != 10:
        return model
    table, groups = guard_table(model), answer_groups(model)
    start, size = struct.unpack_from('<II', model, 32)
    reader = Reader(model[start:start + size], table, groups)
    scores = Counter()
    while reader.pos < size:
        op = reader.operand()
        if isinstance(op, int):
            continue
        feature = op[0] & 31
        if len(op) == 2 + (feature == 31) and op[-1] < 127:
            key = ((op[0] >> 5) & 3, op[1] if feature == 31 else feature, op[-1])
            scores[key] += len(op) - 1
    chosen = sorted(sorted(scores, key=lambda k: (-scores[k], k))[:32])
    if len(chosen) != 32:
        raise ValueError('incomplete short guard set')
    tags, dictionary = {}, bytearray()
    for i, (kind, feature, v) in enumerate(chosen):
        tag = 128 + 32 * kind + min(31, feature)
        guard = bytes([tag, v]) if feature < 31 else bytes([tag, feature, v])
        tags[guard] = bytes([224 + i])
        arg = v if not kind else (v >> 1) ^ -(v & 1)
        dictionary.extend(struct.pack('<BBh', feature, kind + 1, arg))
    return expand_rows(model, table, groups, tags, dictionary)


def expand_answers(model):
    """Restore format 8 literals and page offsets from local answer IDs."""
    model = expand_dense(model)
    groups = answer_groups(model)
    if not groups:
        return model
    return expand_rows(model, guard_table(model), groups)


def expand_pages(model):
    """Reconstruct format 7 absolute offsets and full skip distances."""
    model = expand_answers(model)
    if struct.unpack_from('<I', model, 4)[0] != 8:
        return model
    offset, words = struct.unpack_from('<II', model, 16 + 8 * 14)
    pages = (words + 32) // 33
    n = (words - pages) // 2
    if (not n or pages != (n + 15) // 16 or words != pages + 2 * n
            or offset + 4 * words != len(model)):
        raise ValueError('invalid paged index length')
    result = bytearray(model[:offset]) + bytearray(12 * n)
    bases = struct.unpack_from(f'<{pages}I', model, offset + 8 * n)
    # Maintain the nearest later minimum at each depth. This uses
    # no stored skip distances, including at the saturation boundary.
    later = []
    for i in reversed(range(n)):
        carry, info = struct.unpack_from('<II', model, offset + i * 8)
        relative, depth, minimum = info & 4095, (info >> 12) & 31, (info >> 17) & 31
        if i % 16 == 0 and relative:
            raise ValueError('invalid page start')
        while later and later[-1][1] >= minimum:
            later.pop()
        distance = (later[-1][0] if later else n) - i
        if info >> 22 != min(1023, distance):
            raise ValueError('invalid paged skip')
        later.append((i, minimum))
        struct.pack_into('<IIBBH', result, offset + i * 12,
                         bases[i // 16] + relative, carry, depth, minimum, min(65535, distance))
    struct.pack_into('<II', result, 4, 7, len(result))
    struct.pack_into('<I', result, 20 + 8 * 14, n * 3)
    return bytes(result)


def expand_masks(model):
    """Recreate format 6 descriptors, bit words and signed exceptions."""
    model = expand_pages(model)
    if struct.unpack_from('<I', model, 4)[0] != 7:
        return model
    sets, count, bits, words = struct.unpack_from('<IIII', model, 16 + 8 * 3)
    if words or bits != sets + 8 * count or bits > len(model):
        raise ValueError('inconsistent direct mask tables')
    result = bytearray(model[:bits])
    for i in range(count):
        mask, = struct.unpack_from('<Q', model, sets + 8 * i)
        regular = mask & ((1 << 59) - 1)
        width = regular.bit_length()
        extra = [v for j, v in enumerate((-2, -1, 65533, 65534, 65535), 59) if mask & (1 << j)]
        struct.pack_into('<HHI', result, sets + 8 * i, width, len(extra), (len(result) - bits) // 4)
        result.extend(regular.to_bytes(4 * ((width + 31) // 32), 'little'))
        for value in extra:
            result.extend(struct.pack('<i', value))
    added = len(result) - bits
    result.extend(model[bits:])
    struct.pack_into('<II', result, 4, 6, len(result))
    struct.pack_into('<I', result, 20 + 8 * 4, added // 4)
    for i in range(5, 15):
        pos = 16 + 8 * i
        start, = struct.unpack_from('<I', result, pos)
        struct.pack_into('<I', result, pos, start + added)
    return bytes(result)


def expand_guards(model):
    """Recreate format 5, including output and block offsets, from a trusted local pack."""
    model = expand_masks(model)
    table = guard_table(model)
    if not table:
        return model
    return expand_rows(model, table, ())


def expand_rows(model, table, groups, tags=None, dictionary=None):
    """Change one instruction encoding and rebuild every affected offset."""
    spans = [struct.unpack_from('<II', model, 16 + 8 * i) for i in range(15)]
    parts = [bytearray(model[start:spans[i+1][0] if i < 14 else len(model)])
             for i, (start, _) in enumerate(spans)]
    outputs, code, ints, index = 1, 2, 11, 14
    r = Reader(parts[code][:spans[code][1]], table, groups)
    words = spans[index][1]
    blocks = (words - (words + 32) // 33) // 2 if groups else words // 3
    if groups and words != 2 * blocks + (blocks + 15) // 16:
        raise ValueError('invalid paged index length')
    expanded = bytearray()
    ordinal = 0
    for i in range(spans[outputs][1]):
        start = i * 20
        if parts[outputs][start + 4] not in (16, 17):
            continue
        pos, first, rows = struct.unpack_from('<III', parts[outputs], start + 8)
        if (pos, first) != (r.pos, ordinal):
            raise ValueError('inconsistent program offset')
        struct.pack_into('<I', parts[outputs], start + 8, len(expanded))
        for _ in range(2 * rows - 1):
            if ordinal % 32 == 0:
                block = ordinal // 32
                if groups:
                    old_index = spans[index][0]
                    page = 8 * blocks + 4 * (block // 16)
                    info, = struct.unpack_from('<I', model, old_index + block * 8 + 4)
                    base, = struct.unpack_from('<I', model, old_index + page)
                    if base + (info & 4095) != r.pos:
                        raise ValueError('inconsistent paged offset')
                    if block % 16 == 0:
                        new_base = len(expanded)
                        struct.pack_into('<I', parts[index], page, new_base)
                    delta = len(expanded) - new_base
                    if delta > 4095:
                        raise ValueError('page overflow')
                    struct.pack_into('<I', parts[index], block * 8 + 4, (info & ~4095) | delta)
                else:
                    if struct.unpack_from('<I', parts[index], block * 12)[0] != r.pos:
                        raise ValueError('inconsistent block offset')
                    struct.pack_into('<I', parts[index], block * 12, len(expanded))
            start_pos = r.pos
            op = r.operand()
            original = r.data[start_pos:r.pos]
            if tags:
                expanded.extend(original if isinstance(op, int) else tags.get(op, op))
            elif groups:
                expanded.extend(leaf(op) if isinstance(op, int) else original)
            else:
                expanded.extend(original if isinstance(op, int) else op)
            ordinal += 1
    if r.pos != len(r.data) or blocks != (ordinal + 31) // 32 or (
            len(groups) != (ordinal + 1023) // 1024 if groups else words != 3 * blocks):
        raise ValueError('inconsistent instruction or index length')
    parts[code] = expanded
    spans[code] = 0, len(expanded)
    if tags:
        parts[ints][-440:] = dictionary
        spans[ints] = 0, len(parts[ints]) // 4
    elif groups:
        parts[4] = b''
        spans[4] = 0, 0
    else:
        del parts[ints][-4 * len(table):]
        spans[ints] = 0, spans[ints][1] - len(table)
    result = bytearray(model[:136])
    for i, part in enumerate(parts):
        struct.pack_into('<II', result, 16 + 8 * i, len(result), spans[i][1])
        result.extend(part)
        result.extend(bytes(-len(result) % 4))
    struct.pack_into('<II', result, 4, 9 if tags else 8 if groups else 5, len(result))
    return bytes(result)


class Reader:
    def __init__(self, data, guards=(), groups=(), ordinal=0):
        self.groups = groups
        self.ordinal = ordinal
        self.data = data
        self.guards = guards
        self.short = 0
        self.pos = 0

    def uint(self):
        value = shift = 0
        while True:
            byte = self.data[self.pos]
            self.pos += 1
            value |= (byte & 127) << shift
            if byte < 128:
                return value
            shift += 7

    def operand(self):
        start = self.pos
        op = self.data[start]
        self.pos += 1
        if self.groups:
            group = self.ordinal // 1024
            self.ordinal += 1
            if op < 128:
                if op >= 124:
                    op = 124 + (op - 124) * 256 + self.data[self.pos]
                    self.pos += 1
                if group >= len(self.groups) or op >= len(self.groups[group]):
                    raise ValueError('invalid answer ID')
                return self.groups[group][op]
        if op < 48:
            return op
        if op < 125:
            self.pos += 1
            return 48 + (op - 48) * 256 + self.data[start + 1]
        if op < 128:
            self.pos += 4 if op == 127 else 2
            return int.from_bytes(self.data[start + 1:self.pos], 'little', signed=op != 126)
        if op >= 256 - len(self.guards):
            self.short += 1
            return self.guards[op - 256]
        if len(self.guards) == 104:
            slot = op - 128
            if slot % 8 == 7:
                feature = self.data[self.pos]
                self.pos += 1
            else:
                feature = self.guards.features[slot]
            tag = 128 + (slot // 8) * 32 + min(feature, 31)
            prefix = bytes([tag, feature]) if feature >= 31 else bytes([tag])
            return prefix + varint(self.uint())
        assert op < EXACT
        self.pos += (op & 31) == 31
        self.uint()
        return self.data[start:self.pos]


def parse(r, ids, ordered):
    """Intern the shape, predicates and relative answers, excluding jumps."""
    pred = r.operand()
    if isinstance(pred, int):
        return 0, pred, len(leaf(pred)), None
    if not ordered:
        length = r.uint() + 1
        start = r.pos
    yes = parse(r, ids, ordered)
    if not ordered:
        assert r.pos == start + length
    no = parse(r, ids, ordered)
    key = pred, yes[0], no[0], no[1] - yes[1]
    ident = ids.setdefault(key, len(ids) + 1)
    return ident, yes[1], len(pred) + yes[2] + no[2], (pred, yes, no)


class Encoder:
    def __init__(self, mode):
        self.mode = mode
        self.last = {}
        self.count = 0
        self.stats = Counter()
        self.data = bytearray()

    def write(self, node):
        ident, base, size, branch = node
        if not ident:
            self.data.extend(leaf(base))
            return
        if self.mode != 'literal':
            choices = []
            key = ident, base
            if key in self.last:
                choices.append(bytes([EXACT]) + varint(self.count - self.last[key] - 1))
            if self.mode == 'offset' and ident in self.last:
                index, origin = self.last[ident]
                delta = base - origin
                z = delta * 2 if delta >= 0 else -delta * 2 - 1
                choices.append(bytes([OFFSET]) + varint(self.count - index - 1) + varint(z))
            if choices:
                ref = min(choices, key=len)
                if len(ref) < size:
                    self.data.extend(ref)
                    self.stats[ref[0]] += 1
                    return
        pred, yes, no = branch
        self.data.extend(pred)
        self.write(yes)
        self.write(no)
        if self.mode != 'literal':
            self.last[key] = self.count
            if self.mode == 'offset':
                self.last[ident] = self.count, base
        self.count += 1


def decode(r, done):
    """A separate decoder numbers complete literal tests in postorder."""
    tag = r.data[r.pos]
    if tag in (EXACT, OFFSET):
        r.pos += 1
        previous = done[-1 - r.uint()]
        z = r.uint() if tag == OFFSET else 0
        return None, previous, (z >> 1) ^ -(z & 1)
    op = r.operand()
    if isinstance(op, bytes):
        branch = op, decode(r, done), decode(r, done)
        done.append(branch)
        return branch
    return op


def expand(node, ordered, bias=0):
    if isinstance(node, int):
        return leaf(node + bias)
    pred, yes, no = node
    if pred is None:
        return expand(yes, ordered, bias + no)
    left = expand(yes, ordered, bias)
    jump = b'' if ordered else varint(len(left) - 1)
    return pred + jump + left + expand(no, ordered, bias)


def trial(group, mode):
    ids = {}
    out = Encoder(mode)
    expected = bytearray()
    ordered = None
    for _, _, rows, data in group:
        assert ordered is None or rows == ordered, 'use one instruction format per trial'
        ordered = rows
        r = Reader(data)
        while r.pos < len(data):
            out.write(parse(r, ids, ordered))
        expected.extend(data)
    del ids
    out.last.clear()
    filters = [dict(id=lzma.FILTER_LZMA1, preset=6)]
    packed = lzma.compress(out.data, format=lzma.FORMAT_RAW, filters=filters)
    plain = lzma.decompress(packed, format=lzma.FORMAT_RAW, filters=filters)
    assert plain == out.data
    done = []
    got = bytearray()
    r = Reader(plain)
    while r.pos < len(plain):
        got.extend(expand(decode(r, done), ordered))
    assert got == expected
    return Counter(code=len(got), literal_tests=len(done), exact=out.stats[EXACT],
                   translated=out.stats[OFFSET], raw=len(plain), lzma=len(packed))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('packs', type=Path, nargs='+')
    parser.add_argument('--scope', choices=['model', 'family', 'global'], nargs='+', default=['family'])
    parser.add_argument('--mode', choices=['literal', 'exact', 'offset'], nargs='+',
                        default=['literal', 'exact', 'offset'])
    args = parser.parse_args()
    if not __debug__:
        parser.error("verification needs Python assertions")
    models = sorted(model for path in args.packs for model in sections(path))
    if not models:
        parser.error('no branch instructions found')
    print(len(models), 'sections')
    keys = {'model': lambda m: m[:2], 'family': lambda m: m[0][:2], 'global': lambda m: None}
    for scope in args.scope:
        for mode in args.mode:
            total = Counter()
            for _, group in itertools.groupby(models, key=keys[scope]):
                total.update(trial(group, mode))
            print(scope, mode, dict(total), flush=True)


if __name__ == '__main__':
    main()
