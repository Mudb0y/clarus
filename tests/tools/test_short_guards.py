"""Run with python3 -B tests/tools/test_short_guards.py from the checkout."""

from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/dev"))
from compare_packs import check_vectors, ordered_rows, other_output
from bench_branches import (expand_answers, expand_bit_rows, expand_checks, expand_dense,
                            expand_guard_index, expand_guards,
                            expand_masks, expand_offsets, expand_pages, expand_slim, expand_sounds, expand_times,
                            expand_prefixes, expand_values, varint)


def section(short):
    """Two outputs sharing a block. Hand-encode both sides of the comparison."""
    # Sixteen guards followed by seventeen answers. Leave the final
    # answer in its long form to catch accidental literal rewrites.
    guards = bytes([224, 255] if short else [131, 0, 191, 35, 125]) * 8
    block = guards + bytes(range(16))
    first = block + bytes([125, 1, 0])
    second = bytes([193, 4, 7, 8])
    rows = (struct.pack('<IB3xIII', 0, 16, 0, 0, 17) +
            struct.pack('<IB3xIII', 0, 17, len(first), 33, 2))
    ints = struct.pack('<i', -777)
    if short:
        ints += struct.pack('<BBh', 3, 1, 0) + bytes([0, 3, 0, 0]) * 30 + struct.pack('<BBh', 35, 2, -63)
    index = struct.pack('<6I', 0, 0, 131072, len(block), 0, 65536)
    tables = {1: (rows, 2), 2: (first + second, len(first + second)), 3: (bytes(8), 1),
              11: (ints, len(ints) // 4), 14: (index, 6)}
    return assemble(tables, 6 if short else 5)


def assemble(tables, version):
    data = bytearray(136)
    data[:4] = b'CLMB'
    for i in range(15):
        body, count = tables.get(i, (b'', 0))
        struct.pack_into('<II', data, 16 + 8 * i, len(data), count)
        data.extend(body)
        data.extend(bytes(-len(data) % 4))
    struct.pack_into('<II', data, 4, version, len(data))
    return data


class ShortGuards(unittest.TestCase):
    def test_shared_checks(self):
        outputs = bytearray(40)
        outputs[4], outputs[24] = 16, 4

        def model(version, checks):
            return assemble({1: (outputs, 2), 5: (bytes(4), 1), 12: (checks, len(checks)),
                             13: (b'x\0', 2), 14: (bytes(12), 3)}, version)

        missing, negative = varint(131070), varint(127)
        literal = (bytes([3, 0, 2, 7]) + missing + bytes([3, 2, 6, 1, 0, 2, 7]) +
                   negative + bytes([3, 0, 4, 2, 1, 2]) + missing + bytes([2, 6, 0]))
        packed = (bytes([3, 0, 2, 7, 3]) + negative + bytes([2, 6, 1, 1]) +
                  missing + bytes([0, 4, 2, 6, 2, 0, 1, 11, 6, 0]))
        for version, original in ((13, 11), (14, 8)):
            self.assertEqual(expand_checks(model(version, packed)), model(original, literal))
        for bad in (bytes([1, 1]), bytes([1, 0, 2, 7]), packed[:-3] + bytes([90, 6, 0])):
            with self.assertRaises(ValueError):
                expand_checks(model(13, bad))

    def test_release_checks(self):
        # A form with a positional input, then a record check on feature 7.
        data = bytes([2, 0, 1, 3, 5, 0, 1, 1, 7, 4, 2, 3])
        rows = list(check_vectors(data, [4, 17], [b'a', b'b']))
        self.assertEqual(rows, [('check', 0, 1, b'\x03', -3, 0),
                                ('check', 1, 1, b'\x07\x04', b'b', 3)])
        moved = data[:-2] + bytes([0, 3])
        self.assertEqual(rows, list(check_vectors(moved, [4, 17], [b'b', b'a'])))
        self.assertNotEqual(rows, list(check_vectors(data[:-1] + bytes([1]), [4, 17], [b'a', b'b'])))
        with self.assertRaisesRegex(ValueError, 'check record'):
            list(check_vectors(data, [4, 17], [b'a']))
        with self.assertRaisesRegex(ValueError, 'unaccounted check'):
            list(check_vectors(data + b'!', [4, 17], [b'a', b'b']))

    def test_release_guards(self):
        def guarded(index, members):
            words = bytes([90, 100, 1, 1, 3, 1, index, 0, 0, 1, 0, 0])
            return other_output(6, 0, 3, 2, words, members, [])

        reference = guarded(0, [(3, 5), (4,)])
        self.assertEqual(reference, guarded(1, [(4,), (3, 5)]))
        self.assertNotEqual(reference, guarded(1, [(3, 5), (4,)]))

    def test_release_selectors(self):
        records = [b'first', b'second']
        self.assertEqual(other_output(7, 1, 6, 1, b'', [], records), (b'second', 6))
        header = bytes([128, 0, 1, 1])
        self.assertEqual(other_output(8, 0, 2, 1, header + bytes([0, 1, 0, 0]), [], records),
                         (b'second', bytes(2)))
        self.assertEqual(other_output(12, 0, 2, 1, header + bytes([1, 2, 0, 0]), [], records),
                         (b'second', bytes(2)))
        with self.assertRaisesRegex(ValueError, 'unsupported companion'):
            other_output(12, 0, 2, 1, header + bytes([1, 3, 0, 0]), [], records)

    def test_compare_guards_and_record_contents(self):
        def rows(mask, guard, answers, records):
            code = guard + answers
            model = assemble({1: (struct.pack('<IB3xIII', 0, 17, 0, 0, 2), 1),
                              2: (code, len(code)), 3: (struct.pack('<Q', mask), 1),
                              5: (struct.pack('<III', 0, 1, 2), 3),
                              6: (struct.pack('<hh', *records), 2),
                              11: (bytes([4, 1, 0, 0]) * 32, 32),
                              13: (b'sound\0', 6)}, 7)
            return list(ordered_rows(model))

        direct = rows(0, bytes([196, 1]), bytes([0, 1]), (-45, 80))
        old = rows(1 << 60, bytes([224]), bytes([1, 0]), (80, -45))
        self.assertEqual(direct, old)
        self.assertNotEqual(direct, rows(1 << 63, bytes([224]), bytes([1, 0]), (80, -45)))
        self.assertNotEqual(direct, rows(1 << 60, bytes([224]), bytes([0, 1]), (80, -45)))
        self.assertNotEqual(direct, rows(1 << 60, bytes([224]), bytes([1, 0]), (80, 45)))

    def test_narrow_offsets(self):
        def model(version, offsets):
            width = 'H' if version == 12 else 'I'
            return assemble({5: (struct.pack(f'<{len(offsets)}{width}', *offsets), len(offsets)),
                             6: (bytes(2 * 65535), 65535), 13: (b'result\0', 7)}, version)

        for offsets in ([0, 0, 65535], [0, 1, 32768, 65535]):
            self.assertEqual(expand_offsets(model(12, offsets)), model(11, offsets))
        for bad in ([1, 65535], [0, 2, 1, 65535], [0, 65534]):
            with self.assertRaisesRegex(ValueError, 'record offsets'):
                expand_offsets(model(12, bad))

    def test_time_codes(self):
        codes = [0, 25 * 128 + 127, 128 + 38, 24 * 128 + 101, 65535]
        forms = [(0, 0, 0, 1, -64), (1, 1, 0, 1, 63), (0, 1, 38, 100, 0),
                 (1, 0, 1, 2, -1), (21, 7, 4, 5, 1)]

        def compact(ends, values=codes, version=0x30e):
            return assemble({7: (struct.pack(f'<{len(ends)}H', *ends), len(ends)),
                             8: (struct.pack(f'<{len(values)}H', *values), len(values)),
                             13: (b'mark\0', 5)}, version)

        def full(shapes):
            return assemble({7: (b''.join(struct.pack('<II', *s) for s in shapes), len(shapes)),
                             8: (b''.join(struct.pack('<BBBBi', *f) for f in forms), len(forms)),
                             13: (b'mark\0', 5)}, 0x10e)

        self.assertEqual(expand_times(compact([])), full([(i, 1) for i in range(5)]))
        self.assertEqual(expand_times(compact([2, 2, 5])), full([(0, 2), (2, 0), (2, 3)]))
        for bad in (compact([2, 1, 5]), compact([6]), compact([4]), compact([9], [0]*9),
                    compact([], [128]), compact([], version=0x208)):
            with self.assertRaises(ValueError):
                expand_times(bad)

    def test_guard_prefixes(self):
        def model(version, code):
            rows = struct.pack('<IB3xIII', 0, 16, 0, 0, 2)
            index = struct.pack('<II', 1 << 22, 0)
            return assemble({1: (rows, 1), 2: (code, len(code)),
                             4: (struct.pack('<IIhh', 4, 6, 7, 9), 3),
                             14: (index, 2)}, version)

        packed = struct.pack('<IIIIHBB', 3, 7, 2, 0, 127, 1, 0) + bytes([1, 24, 2]) + bytes(4)
        plain = model(0x50d, packed)
        head = struct.pack('<IIIIHBB', 3, 1, 2, 0, 127, 1, 0)
        book = struct.pack('<HH', 0, 1)*128
        tail = bytes([1, 0, 2]) + bytes(4)
        data = model(0x150d, head + book + tail)
        self.assertEqual(expand_prefixes(data), plain)
        charges = {}
        self.assertEqual(expand_bit_rows(data, charges), expand_bit_rows(plain))
        self.assertEqual(charges, {0: len(head + book + tail)})
        for i in (0, 1, 2, 3, 255, 510, 511):
            damaged = bytearray(book)
            damaged[i] ^= 128
            with self.assertRaises(ValueError):
                expand_prefixes(model(0x150d, head + damaged + tail))
        with self.assertRaisesRegex(ValueError, 'unsupported'):
            expand_prefixes(model(0x110d, packed))

    def test_sparse_values(self):
        # With one common value, a single literal exception suffices
        # for the second of three answers. No primary bits are needed.
        def model(version, code, pool):
            first = struct.pack('<IB3xIII', 0, 16, 0, 0, 2)
            second = struct.pack('<IB3xIII', 0, 16, (1 << 24) | 7, 3, 1)
            index = struct.pack('<II', 1 << 22, 0)
            return assemble({1: (first + second, 2), 2: (code, len(code)),
                             4: (pool, len(pool) // 4), 14: (index, 2)}, version)

        packed = struct.pack('<IIIIHBB', 4, 7, 3, 0, 127, 1, 0) + bytes([1, 24, 2]) + bytes(4)
        plain = model(0x50d, packed, struct.pack('<IIhh', 4, 6, 7, 9))
        code = struct.pack('<IIIIHBB', 4, 7, 0, 0, 127, 0, 2) + bytes([1, 24]) + bytes(4)
        header = struct.pack('<IIhHHBB', 8, 28, 7, 0, 1, 2, 1)
        pool = header + bytes(1) + struct.pack('<HQB', 0, 2, 2) + bytes(4)
        data = model(0xd0d, code, pool)
        self.assertEqual(expand_values(data), plain)
        charges = {}
        self.assertEqual(expand_bit_rows(data, charges), expand_bit_rows(plain))
        self.assertEqual(charges, {0: 22, 1: 4})
        for i in (0, 4, 10, 12, 14, 15, 16, 17, 19, 27, 31):
            damaged = bytearray(pool)
            damaged[i] ^= 128
            with self.assertRaises(ValueError):
                expand_values(model(0xd0d, code, damaged))
        with self.assertRaisesRegex(ValueError, 'unsupported'):
            expand_values(model(0x90d, code, pool))

    def test_bit_rows(self):
        def model(version, code, index, offset):
            first = struct.pack('<IB3xIII', 0, 16, 0, 0, 2)
            second = struct.pack('<IB3xIII', 0, 16, offset, 3, 1)
            return assemble({1: (first + second, 2), 2: (code, len(code)),
                             4: (struct.pack('<IIhh', 4, 6, 7, 9), 3),
                             14: (index, len(index) // 4)}, version)

        # A guard and two answers, then an output with only a default.
        packed = struct.pack('<IIIIHBB', 4, 7, 3, 0, 127, 1, 0) + bytes([1, 24, 2]) + bytes(4)
        index = struct.pack('<II', 1 << 22, 0)
        old_index = struct.pack('<HHII', 0, 0, 64, 0)
        data = model(0x50d, packed, index, (1 << 24) | 7)
        charges = {}
        self.assertEqual(expand_bit_rows(data, charges),
                         model(0x10d, bytes([152, 0, 1, 0]), old_index, 3))
        self.assertEqual(charges, {0: 23, 1: 4})
        for i in (0, 4, 8, 12, 16, 18, 19, 20, 21, 22, 23, 26):
            damaged = bytearray(packed)
            damaged[i] ^= 128
            with self.assertRaises(ValueError):
                expand_bit_rows(model(0x50d, damaged, index, (1 << 24) | 7))
        with self.assertRaisesRegex(ValueError, 'output start'):
            expand_bit_rows(model(0x50d, packed, index, 7))
        with self.assertRaisesRegex(ValueError, 'index'):
            expand_bit_rows(model(0x50d, packed, bytes(8), (1 << 24) | 7))
        with self.assertRaisesRegex(ValueError, 'unsupported'):
            expand_bit_rows(model(0x40d, packed, index, (1 << 24) | 7))

    def test_guard_index(self):
        # The second output begins at token one. The index jumps to
        # token 31 while two of the sixteen guards are still active.
        code = bytes([4, 224]) + bytes([225, 3]) * 15 + bytes([5, 7])
        dictionary = bytes([0, 3, 0, 0]) * 32

        def model(version, index):
            return assemble({2: (code, len(code)), 11: (dictionary, 32),
                             14: (index, len(index) // 4)}, version)

        compact = struct.pack('<HIHII', 0x8001, 2 << 22, 0, (1 << 22) | 0x201f, 0)
        plain = struct.pack('<5I', 1 << 30, 2 << 22, 0, (1 << 22) | 0x1020, 0)
        self.assertEqual(expand_guard_index(model(0x10e, compact)), model(14, plain))
        for i in range(len(compact)):
            damaged = bytearray(compact)
            damaged[i] ^= 1
            with self.assertRaisesRegex(ValueError, 'guard index'):
                expand_guard_index(model(0x10e, damaged))
        with self.assertRaisesRegex(ValueError, 'unsupported'):
            expand_guard_index(model(0x108, compact))

    def test_sound_masks(self):
        def model(version, shape, masks, slots):
            ints = bytes(12) + slots + bytes(110 * 4)
            return assemble({3: (masks, shape), 4: (bytes(8), 2), 11: (ints, len(ints) // 4),
                             13: (b'x\0', 2)}, version)

        high = bytes([32] + [255] * 26 + [33] + [255] * 3 + [34])
        slim = struct.pack('<IHIH', 1, 5, 2, 2)
        slots = bytearray([255] * 64)
        slots[0], slots[1], slots[32], slots[59], slots[63] = 4, 1, 0, 3, 2
        shape = (5 << 26) + 2
        packed = bytes([0x55, 1])
        self.assertEqual(expand_sounds(model(15, shape, packed, slots)), model(13, 2, slim, high))
        with self.assertRaisesRegex(ValueError, 'padding'):
            expand_sounds(model(15, shape, bytes([0x55, 5]), slots))
        for bad in (0, 5, 255):
            slots[63] = bad
            with self.assertRaisesRegex(ValueError, 'category map'):
                expand_sounds(model(15, shape, packed, slots))

    def test_slim_masks(self):
        # Odd count requires two alignment bytes before the next table.
        mapping = bytes([32, 33] + [255] * 29 + [34])
        prefix, suffix = bytes(range(12)), bytes(110 * 4)
        slim = struct.pack('<IHIHIH', 3, 5, 0, 2, 0, 4)
        old = struct.pack('<3Q', 3 + (1 << 32) + (1 << 63), 1 << 33, 1 << 63)

        def model(version, masks, slots):
            ints = prefix + slots + suffix
            return assemble({3: (masks, 3), 4: (bytes(8), 2), 11: (ints, len(ints) // 4),
                             13: (b'x\0', 2)}, version)

        self.assertEqual(expand_slim(model(11, slim, mapping)), model(10, old, b''))
        with self.assertRaisesRegex(ValueError, 'high category'):
            expand_slim(model(11, slim, mapping[:-1] + bytes([35])))
        with self.assertRaisesRegex(ValueError, 'high category'):
            expand_slim(model(11, slim, mapping[:-1] + bytes([255])))

    def test_feature_slots(self):
        def model(dense):
            pairs = []
            dictionary = bytearray()
            if dense:
                # The final ordinary comparisons use a feature slot and an escape.
                dictionary.extend(bytes([0] * 16 + [41] + [0] * 7))
                dictionary.extend(struct.pack('<BBh', 1, 3, 0) * 72)
            for i in range(32):
                dictionary.extend(struct.pack('<BBh', 1, 3, i))
                pairs.append(bytes([224 + i, 0]))
            # Two longer ordinary comparisons displace the last two above.
            if dense:
                pairs.extend((bytes([144, 2, 0]), bytes([151, 42, 4, 0])))
            else:
                pairs[30:] = [bytes([193, 60, 0]), bytes([193, 62, 0]), bytes([254, 0]), bytes([255, 0])]
                dictionary[-8:] = struct.pack('<BBhBBh', 41, 3, 1, 42, 3, 2)
            code = b''.join(pairs) + bytes([1])
            rows = struct.pack('<IB3xIII', 0, 16, 0, 0, 35)
            index = struct.pack('<7I', 0, 3 << 22, 0, (2 << 22) | 32, 0, (1 << 22) | (64 if dense else 66), 0)
            return assemble({1: (rows, 1), 2: (code, len(code)),
                             4: (struct.pack('<IIhh', 4, 6, 9, -1), 3),
                             11: (dictionary, len(dictionary) // 4), 14: (index, 7)}, 10 if dense else 9)

        self.assertEqual(expand_dense(model(True)), model(False))

    def test_local_answers(self):
        def model(pooled):
            pair = bytes([224, 0]) if pooled else bytes([224, 125, 0, 128])
            block = pair * 16
            rows = struct.pack('<IB3xIII', 0, 16, 0, 0, 17)
            rows += struct.pack('<IB3xIII', 0, 17, len(block) + 1, 33, 1)
            code = block + (bytes([1, 0]) if pooled else bytes([7, 125, 0, 128]))
            index = struct.pack('<5I', 0, 2 << 22, 0, (1 << 22) | len(block), 0)
            tables = {1: (rows, 2), 2: (code, len(code)), 11: (bytes([0, 3, 0, 0]) * 32, 32),
                      14: (index, 5)}
            if pooled:
                tables[4] = struct.pack('<IIhh', 4, 6, -32768, 7), 3
            return assemble(tables, 9 if pooled else 8)

        data = model(True)
        self.assertEqual(expand_answers(data), model(False))
        bits, = struct.unpack_from('<I', data, 16 + 8 * 4)
        code, = struct.unpack_from('<I', data, 16 + 8 * 2)
        for field in (bits, bits + 4, code + 33, len(data) - 8):
            with self.subTest(field=field), self.assertRaisesRegex(ValueError, 'answer|offset'):
                damaged = data.copy()
                damaged[field] ^= 4
                expand_answers(damaged)

    def test_paged_index(self):
        expected = section(True)
        expected[4] = 7
        data = expected[:-24] + struct.pack('<5I', 0, 2 << 22, 0, (1 << 22) | 32, 0)
        struct.pack_into('<II', data, 4, 8, len(data))
        struct.pack_into('<I', data, 132, 5)
        self.assertEqual(expand_pages(data), expected)
        self.assertEqual(expand_guards(data), section(False))
        for field in (-16, -5, 132):
            with self.subTest(field=field), self.assertRaisesRegex(ValueError, 'page'):
                damaged = data.copy()
                damaged[field] ^= 1
                expand_pages(damaged)

    def test_direct_masks(self):
        data = section(True)
        data[4] = 7
        sets, _, bits, _ = struct.unpack_from('<IIII', data, 16 + 8 * 3)
        struct.pack_into('<Q', data, sets, (63 << 58) | (1 << 32) | 1)
        legacy = expand_masks(data)
        self.assertEqual(struct.unpack_from('<II', legacy, 4), (6, len(data) + 28))
        self.assertEqual(struct.unpack_from('<HHI', legacy, sets), (59, 5, 0))
        self.assertEqual(struct.unpack_from('<7i', legacy, bits),
                         (1, (1 << 26) + 1, -2, -1, 65533, 65534, 65535))
        self.assertEqual(expand_guards(data), expand_guards(legacy))
        data[20 + 8 * 4] = 1
        with self.assertRaisesRegex(ValueError, 'direct mask'):
            expand_masks(data)

    def test_expansion(self):
        expected = section(False)
        self.assertEqual(expand_guards(section(True)), expected)
        self.assertEqual(expand_guards(expected), expected)

    def test_missing_or_invalid_dictionary(self):
        data = section(True)
        offset, = struct.unpack_from('<I', data, 16 + 8 * 11)
        base = offset + 4  # one ordinary INT before the dictionary
        # Too few words, unknown opcode, missing set, then a threshold of -64.
        for field, value in ((20 + 8 * 11, 31), (base + 1, 0), (base + 2, 1), (base + 31 * 4 + 2, 192)):
            with self.subTest(field=field), self.assertRaisesRegex(ValueError, 'dictionary|short guard'):
                damaged = data.copy()
                damaged[field] = value
                expand_guards(damaged)

    def test_offsets_checked_before_replacement(self):
        for table, field in ((1, 28), (1, 32), (14, 12)):
            data = section(True)
            offset, = struct.unpack_from('<I', data, 16 + 8 * table)
            data[offset + field] += 1
            with self.subTest(table=table, field=field), self.assertRaisesRegex(ValueError, 'offset'):
                expand_guards(data)


if __name__ == "__main__":
    unittest.main()
