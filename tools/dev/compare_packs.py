#!/usr/bin/env python3
"""Compare all data and program sections from two local check-rules logs.

Use trusted compiler output. Keep both Zig caches until the check finishes.
Paths in the logs are relative to the build directories, usually two checkouts.
"""

import argparse
from pathlib import Path
import re
import struct

from bench_branches import expand_answers, expand_dense, expand_guards, expand_masks, expand_offsets, expand_pages, expand_slim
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


def compare(reference, candidate, expand=None):
    total = manifests = 0
    for tag in sorted(reference):
        a, b = sections(reference[tag], expand), sections(candidate[tag], expand)
        manifests += a.pop("manifest") != b.pop("manifest")
        changed = sorted(k for k in a.keys() | b.keys() if a.get(k) != b.get(k))
        if changed:
            raise ValueError(f"{tag}: different sections {', '.join(changed)}")
        total += len(a)
    print(f"{total} matching sections in {len(reference)} languages, {manifests} changed manifests")


def ordered_rows(model):
    """Expand every ordered guard and answer, including unreachable entries."""
    from bench_branches import Reader, answer_groups, guard_table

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
    if n and (limits[0] or limits[-1] != length):
        raise ValueError("invalid record offsets")
    reader = Reader(model[code:code + size], guard_table(model), answer_groups(model))
    ordinal = 0
    for i in range(count):
        name, kind, feat, unit, source, start, first, entries = struct.unpack_from(
            "<IBBBBIII", model, outputs + 20*i)
        if kind not in (16, 17):
            continue
        label = model[symbols + name:model.index(b"\0", symbols + name)]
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
                    lo, hi = limits[operand:operand + 2]
                    operand = model[records + 2*lo:records + 2*hi]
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


def compare_rows(reference, candidate):
    """Check resolved operands in order, independently of IDs and encoding."""
    counts = dict.fromkeys(("program", "membership", "bound", "answer"), 0)
    for tag in sorted(reference):
        a, b = sections(reference[tag]), sections(candidate[tag])
        for stage in ("timing", "targets", "pitch"):
            name = "model/" + stage
            x, y = ordered_rows(a[name][2]), ordered_rows(b[name][2])
            for i, (old, new) in enumerate(zip(x, y, strict=True)):
                if old != new:
                    raise ValueError(f"{tag} {stage} item {i} differs: {old} vs {new}")
                counts[old[0]] += 1
    print("Matching ordered programs", *(f"{k}={v}" for k, v in counts.items()))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("--reference-root", type=Path, default=Path.cwd())
    parser.add_argument("--candidate-root", type=Path, default=Path.cwd())
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--compare-rows", action="store_true",
                       help="compare only ordered programs, resolving masks, singleton equalities and records")
    group.add_argument("--expand-guards", dest="expand", action="store_const", const=expand_guards,
                       help="expand direct masks and short guards to format 5 before byte comparison")
    group.add_argument("--expand-masks", dest="expand", action="store_const", const=expand_masks,
                       help="expand direct masks to format 6 before byte comparison")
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
        if args.compare_rows:
            compare_rows(reference, candidate)
        else:
            compare(reference, candidate, args.expand)
    except (ValueError, OSError, struct.error, IndexError) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
