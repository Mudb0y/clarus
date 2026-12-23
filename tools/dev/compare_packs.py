#!/usr/bin/env python3
"""Compare all data and program sections from two local check-rules logs.

Use trusted compiler output. Keep both Zig caches until the check finishes.
Paths in the logs are relative to the build directories, usually two checkouts.
"""

import argparse
from collections import Counter
from pathlib import Path
import re
import struct

from bench_branches import (Reader, answer_groups, expand_answers, expand_bit_rows, expand_checks, expand_dense,
                            expand_guard_index, expand_guards,
                            expand_masks, expand_offsets, expand_pages, expand_slim, expand_sounds, expand_times,
                            expand_prefixes, expand_values, guard_table)
from compare_speech import SAMPLES
from compare_stages import language_code


def packs(log, root):
    found = {}
    for line in log.read_text().splitlines():
        # Older audits called unmarked reference outputs simply "tree outputs".
        match = re.fullmatch(r"(.+pack_(\w+)\.pack): \d+ rule outputs?, 0 (?:reference )?tree outputs", line)
        if match:
            path, tag = match.groups()
            if tag in found:
                raise ValueError(f"{log}: repeated audit for {tag}")
            found[tag] = root / path
    expected = {language_code(tag) for tag in SAMPLES}
    if found.keys() != expected:
        raise ValueError(f"{log}: missing or unexpected audits {sorted(expected ^ found.keys())}")
    return found


def sections(path, expand=None):
    data = path.read_bytes()
    if len(data) < 32 or struct.unpack_from("<4sII", data) != (b"CLPK", 1, len(data)):
        raise ValueError(f"{path}: invalid pack header")
    count, = struct.unpack_from("<I", data, 12)
    end = 32 + 40 * count
    if end > len(data):
        raise ValueError(f"{path}: incomplete directory")
    result = {}
    for i in range(count):
        key, start, size, items, schema = struct.unpack_from("<24sIIII", data, 32 + i * 40)
        name = key.rstrip(b"\0").decode("ascii")
        if not name or name in result or start < end or start + size > len(data):
            raise ValueError(f"{path}: invalid section {name!r}")
        end = start + size
        payload = data[start:end]
        if expand and name.startswith("model/"):
            payload = expand(payload)
        result[name] = (items, schema, payload)
    if "manifest" not in result or len(result) < 2:
        raise ValueError(f"{path}: missing manifest or contents")
    return result


def check_sections(tag, a, b):
    changed = sorted(k for k in a.keys() | b.keys() if a.get(k) != b.get(k))
    if changed:
        raise ValueError(f"{tag}: different sections {', '.join(changed)}")
    return len(a)


def compare(reference, candidate, expand=None):
    total = manifests = 0
    for tag in sorted(reference):
        a, b = sections(reference[tag], expand), sections(candidate[tag], expand)
        manifests += a.pop("manifest") != b.pop("manifest")
        total += check_sections(tag, a, b)
    print(f"{total} matching sections in {len(reference)} languages, {manifests} changed manifests")


def check_vectors(data, kinds, records):
    """Expand the CHECK stream including a check's expected diagnostic entry."""
    reader = Reader(data)
    for _ in range(reader.uint() if data else 0):
        index, n = reader.uint(), reader.uint()
        kind = kinds[index]
        start = reader.pos
        for _ in range(n):
            if kind != 4:  # forms take positional inputs, others use (feature, value)
                reader.pos += 1
            reader.uint()
        inputs = data[start:reader.pos]
        value, entry = reader.uint(), reader.uint()
        value = (value >> 1) ^ -(value & 1)
        if kind in (7, 8, 12, 14, 17):
            if not 0 <= value < len(records):
                raise ValueError("invalid check record")
            value = records[value]
        yield "check", index, n, inputs, value, entry
    if reader.pos != len(data):
        raise ValueError("unaccounted check bytes")


def other_output(kind, start, span, entries, words, members, records):
    """Resolve non-row outputs used alongside ordered programs in release packs."""
    if kind in (4, 5):  # form or fixed integer
        return start, span
    if kind == 7:  # accent program
        return records[start], span
    data = words[4*start:4*(start + span)]
    if kind == 6:  # two-way reduction and its entry table
        tests = []
        end = 4 + 4*data[3]
        for offset in range(4, end, 4):
            feat, op, arg = struct.unpack_from("<BBH", data, offset)
            tests.append((feat, op, members[arg] if op == 1 else arg))
        return data[:4], tests, data[end:]
    # The current release has a few remaining constant selectors for
    # targets and pitch. Refuse more general programs instead of silently
    # comparing record or set IDs that could denote different values.
    if kind in (8, 12) and entries == 1 and data[:4] == bytes([128, 0, 1, 1]):
        r = Reader(data[4:])
        first, result = r.uint(), r.uint()
        if kind == 8 and first == 0:  # no predicates, then a record ID
            return records[result], data[4 + r.pos:]
        if kind == 12 and first == r.pos - 1 and result % 2 == 0:  # a block with one return
            return records[result >> 1], data[4 + r.pos:]
    raise ValueError(f"unsupported companion program of type {kind}")


def ordered_rows(model, full=False):
    """Expand every ordered guard and answer, including unreachable entries."""
    model = expand_slim(model)
    version, = struct.unpack_from("<I", model, 4)
    if model[:4] != b"CLMB" or version not in (5, 6, 7, 8, 9, 10):
        raise ValueError("expected an ordered section")
    tables = [struct.unpack_from("<II", model, 16 + 8*i) for i in range(15)]
    (outputs, count), (code, size), (sets, masks) = tables[1:4]
    symbols = tables[13][0]
    values = tuple(range(59)) + (-2, -1, 65533, 65534, 65535)
    members = []
    for i in range(masks):
        offset = sets + 8*i
        if version >= 7:
            mask, = struct.unpack_from("<Q", model, offset)
            members.append(tuple(v for j, v in enumerate(values) if mask & (1 << j)))
        else:
            width, extra, start = struct.unpack_from("<HHI", model, offset)
            begin = tables[4][0] + 4*start
            end = begin + 4*((width + 31) // 32)
            mask = int.from_bytes(model[begin:end], "little")
            regular = tuple(j for j in range(width) if mask & (1 << j))
            members.append(regular + struct.unpack_from(f"<{extra}i", model, end))
    offsets, n = tables[5]
    records, length = tables[6]
    limits = struct.unpack_from(f"<{n}I", model, offsets)
    if n and (limits[0] or limits[-1] != length or any(a > b for a, b in zip(limits, limits[1:]))):
        raise ValueError("invalid record offsets")
    pool = [model[records + 2*lo:records + 2*hi] for lo, hi in zip(limits, limits[1:])]
    if full:
        # Feature bindings, shapes, time forms, steps, tables and strings.
        for i in (0, 7, 8, 9, 10, 13):
            offset, length = tables[i]
            yield "table", i, length, model[offset:tables[i + 1][0]]
        words = model[tables[11][0]:tables[12][0]]
        kinds = []
    reader = Reader(model[code:code + size], guard_table(model), answer_groups(model))
    ordinal = 0
    for i in range(count):
        name, kind, feat, unit, source, start, first, entries = struct.unpack_from(
            "<IBBBBIII", model, outputs + 20*i)
        if not full and kind not in (16, 17):
            continue
        label = model[symbols + name:model.index(b"\0", symbols + name)]
        if full:
            kinds.append(kind)
        if kind not in (16, 17):
            result = other_output(kind, start, first, entries, words, members, pool)
            yield "companion", label, kind, feat, unit, source, entries, result
            continue
        if (reader.pos, ordinal) != (start, first) or not entries:
            raise ValueError(f"{label} invalid start or length")
        yield "program", label, kind, feat, unit, source, entries
        for _ in range(2*entries - 1):
            operand = reader.operand()
            ordinal += 1
            if isinstance(operand, int):
                if kind == 17:
                    if operand < 0 or operand + 1 >= n:
                        raise ValueError("unknown record")
                    operand = pool[operand]
                yield "answer", operand
                continue
            arg = Reader(operand)
            pos = operand[0] & 31
            arg.pos = 1 + (pos == 31)
            if pos == 31:
                pos = operand[1]
            value = arg.uint()
            op = operand[0] >> 5
            if op == 4:
                yield "membership", pos, members[value]
            else:
                signed = (value >> 1) ^ -(value & 1)
                if op == 5:
                    yield "bound", pos, signed
                elif op == 6:
                    yield "membership", pos, (signed,)
                else:
                    raise ValueError("unknown guard")
    if reader.pos != size:
        raise ValueError("unaccounted instruction bytes")
    if full:
        start, length = tables[12]
        yield from check_vectors(model[start:start + length], kinds, pool)


def compare_rows(reference, candidate, full=False):
    """Check resolved operands in order, independently of IDs and encoding."""
    counts = Counter()
    for tag in sorted(reference):
        a, b = sections(reference[tag]), sections(candidate[tag])
        for stage in ("timing", "targets", "pitch"):
            name = "model/" + stage
            left, right = a.pop(name), b.pop(name)
            if full and left[:2] != right[:2]:
                raise ValueError(f"{tag} {stage} changed item count or schema")
            x, y = ordered_rows(left[2], full), ordered_rows(right[2], full)
            for i, (old, new) in enumerate(zip(x, y, strict=True)):
                if old != new:
                    raise ValueError(f"{tag} {stage} item {i} differs: {str(old)[:160]} vs {str(new)[:160]}")
                counts[old[0]] += 1
        if full:
            a.pop("manifest")
            b.pop("manifest")
            counts["other_sections"] += check_sections(tag, a, b)
    print("Matching release" if full else "Matching ordered programs", *(f"{k}={v}" for k, v in counts.items()))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("--reference-root", type=Path, default=Path.cwd())
    parser.add_argument("--candidate-root", type=Path, default=Path.cwd())
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--compare-release", action="store_true",
                       help="also check companion outputs, self-check vectors and all other non-manifest sections")
    group.add_argument("--compare-rows", action="store_true",
                       help="compare only ordered programs, resolving masks, singleton equalities and records")
    group.add_argument("--expand-guards", dest="expand", action="store_const", const=expand_guards,
                       help="expand direct masks and short guards to format 5 before byte comparison")
    group.add_argument("--expand-masks", dest="expand", action="store_const", const=expand_masks,
                       help="expand direct masks to format 6 before byte comparison")
    group.add_argument("--expand-prefixes", dest="expand", action="store_const", const=expand_prefixes,
                       help="reconstruct uniform guard tags and the original bit positions")
    group.add_argument("--expand-values", dest="expand", action="store_const", const=expand_values,
                       help="reconstruct fixed-width local answer IDs and signed value lists")
    group.add_argument("--expand-bit-rows", dest="expand", action="store_const", const=expand_bit_rows,
                       help="verify the bit streams and reconstruct dense bytecode and skip masks")
    group.add_argument("--expand-times", dest="expand", action="store_const", const=expand_times,
                       help="reconstruct full shapes and time forms before byte comparison")
    group.add_argument("--expand-guard-index", dest="expand", action="store_const", const=expand_guard_index,
                       help="verify the compact skip masks and reconstruct eight-byte index blocks")
    group.add_argument("--expand-sounds", dest="expand", action="store_const", const=expand_sounds,
                       help="reconstruct six-byte sound sets before byte comparison")
    group.add_argument("--expand-checks", dest="expand", action="store_const", const=expand_checks,
                       help="reconstruct literal check inputs before byte comparison")
    group.add_argument("--expand-offsets", dest="expand", action="store_const", const=expand_offsets,
                       help="reconstruct format 11 from half-width record offsets")
    group.add_argument("--expand-slim", dest="expand", action="store_const", const=expand_slim,
                       help="reconstruct format 10 from six-byte masks")
    group.add_argument("--expand-dense", dest="expand", action="store_const", const=expand_dense,
                       help="reconstruct format 9 from the larger comparison dictionary")
    group.add_argument("--expand-answers", dest="expand", action="store_const", const=expand_answers,
                       help="expand local answers to format 8 before byte comparison")
    group.add_argument("--expand-pages", dest="expand", action="store_const", const=expand_pages,
                       help="expand page-relative indexes to format 7 before byte comparison")
    args = parser.parse_args()
    try:
        reference = packs(args.reference, args.reference_root)
        candidate = packs(args.candidate, args.candidate_root)
        if args.compare_rows or args.compare_release:
            compare_rows(reference, candidate, args.compare_release)
        else:
            compare(reference, candidate, args.expand)
    except (ValueError, OSError, struct.error, IndexError) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
