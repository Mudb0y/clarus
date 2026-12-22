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
        model = memoryview(pack)[start:start + length]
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


class Reader:
    def __init__(self, data):
        self.data = data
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
        if op < 48:
            return op
        if op < 125:
            self.pos += 1
            return 48 + (op - 48) * 256 + self.data[start + 1]
        if op < 128:
            self.pos += 4 if op == 127 else 2
            return int.from_bytes(self.data[start + 1:self.pos], 'little', signed=op != 126)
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
