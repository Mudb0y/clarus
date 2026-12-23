#!/usr/bin/env python3
"""Rank fused speech outputs by instruction size across all languages.

Use the log of a local zig build check-rules and keep its pack files.
Compare legacy branches with ordered rows. 'uniform' counts
original diagnostic splits that always return one value on both sides.
"""

import argparse
from collections import Counter, defaultdict
from pathlib import Path
import struct

from bench_branches import Reader, answer_groups, expand_bit_rows, guard_table, layout
from compare_packs import packs, sections


def visit(reader, counts, ordered):
    """Return the common integer or record index, or None for mixed results."""
    operand = reader.operand()
    if isinstance(operand, int):
        counts["entries"] += 1
        return operand
    counts["guards" if ordered else "tests"] += 1
    # In ordered rows the end of a shared prefix is implicit. Pair each
    # extension with its drop to recover the original diagnostic split.
    if not ordered:
        length = reader.uint() + 1
        end = reader.pos + length
    yes = visit(reader, counts, ordered)
    if not ordered and reader.pos != end:
        raise ValueError("invalid branch length")
    no = visit(reader, counts, ordered)
    if yes is not None and yes == no:
        counts["uniform"] += 1
        return yes
    return None


def outputs(model):
    # clm_hdr and clm_out in src/pack/clm_int.h. Only current local packs.
    if model[:4] != b"CLMB" or layout(model) not in (3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15):
        raise ValueError("expected a format 3 through 15 model")
    charges = {}
    model = expand_bit_rows(model, charges)
    guards = guard_table(model)
    groups = answer_groups(model)
    table, count, nodes, size = struct.unpack_from("<IIII", model, 24)
    strings, = struct.unpack_from("<I", model, 16 + 13 * 8)
    row = struct.Struct("<IB2xBIII")
    ordinal = end = 0
    for i in range(count):
        name, kind, source, start, span, entries = row.unpack_from(model, table + i * row.size)
        ordered = kind in (16, 17)  # CLM_O_ROWS_INT, CLM_O_ROWS_REC
        if not ordered and kind not in (1, 2):  # CLM_O_TREE_INT, CLM_O_TREE_REC
            continue
        if (not ordered and source != 1) or start >= size or (ordered and (start != end or span != ordinal)):
            raise ValueError("expected fused rule instructions")
        label = model[strings + name:model.index(b"\0", strings + name)].decode()
        reader = Reader(memoryview(model)[nodes + start:nodes + size], guards, groups, ordinal)
        counts = Counter({"ordered" if ordered else "trees": 1})
        visit(reader, counts, ordered)
        counts["bytes"] = charges.get(i, reader.pos)
        counts["short"] = reader.short
        if counts["entries"] != entries or (not ordered and span != reader.pos):
            raise ValueError(f"{label} disagrees with its output header")
        ordinal += 2 * entries - 1
        end = start + reader.pos
        yield label, counts


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    args = parser.parse_args()
    rows = defaultdict(Counter)
    stages = defaultdict(Counter)
    storage = Counter()
    try:
        for path in packs(args.log, Path.cwd()).values():
            for name, (_, _, model) in sections(path).items():
                if not name.startswith("model/"):
                    continue
                stage = name.removeprefix("model/")
                if stage in ("timing", "targets", "pitch"):
                    n = [struct.unpack_from("<I", model, 20 + i * 8)[0] for i in range(15)]
                    answers = 4*n[4] if model[4] in (9, 10, 11, 12, 13, 15) else 0
                    sets = n[3]
                    if model[4] == 15:
                        width, sets = divmod(sets, 1 << 26)
                        masks = (sets * width + 7) // 8 + 64
                    elif model[4] in (11, 12, 13):
                        masks = 6 * sets + 32
                    else:
                        masks = 8 * sets + 4 * n[4] - answers
                    storage.update(sections=1, expanded=len(model), instructions=n[2], index=n[14]*4,
                                   sets=sets, mask_bytes=masks,
                                   answer_bytes=answers, check_bytes=n[12],
                                   records=max(n[5]-1, 0),
                                   record_bytes=(2 if model[4] in (12, 13, 15) else 4)*n[5] + 2*n[6])
                for label, counts in outputs(model):
                    rows[f"{stage}/{label}"].update(counts)
                    stages[stage].update(counts)
    except (OSError, ValueError, struct.error, IndexError) as exc:
        parser.error(str(exc))
    fields = ("trees", "ordered", "entries", "tests", "guards", "short", "uniform", "bytes")
    print(" ".join(f"{key}={value}" for key, value in storage.items()))
    print("".join(f"{key:>10}" for key in fields), " stage/output")
    for name in sorted(rows, key=lambda n: (-rows[n]["bytes"], n)):
        print("".join(f"{rows[name][key]:10}" for key in fields), "", name)
    print()
    stages["total"] = sum(stages.values(), Counter())
    for name, counts in sorted(stages.items()):
        print("".join(f"{counts[key]:10}" for key in fields), "", name)


if __name__ == "__main__":
    main()
