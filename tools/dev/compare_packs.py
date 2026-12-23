#!/usr/bin/env python3
"""Compare all data and program sections from two local check-rules logs.

Use trusted compiler output. Keep both Zig caches until the check finishes.
Paths in the logs are relative to the build directories, usually two checkouts.
"""

import argparse
from pathlib import Path
import re
import struct

from bench_branches import expand_answers, expand_guards, expand_masks, expand_pages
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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("--reference-root", type=Path, default=Path.cwd())
    parser.add_argument("--candidate-root", type=Path, default=Path.cwd())
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--expand-guards", dest="expand", action="store_const", const=expand_guards,
                       help="expand direct masks and short guards to format 5 before byte comparison")
    group.add_argument("--expand-masks", dest="expand", action="store_const", const=expand_masks,
                       help="expand direct masks to format 6 before byte comparison")
    group.add_argument("--expand-answers", dest="expand", action="store_const", const=expand_answers,
                       help="expand local answers to format 8 before byte comparison")
    group.add_argument("--expand-pages", dest="expand", action="store_const", const=expand_pages,
                       help="expand page-relative indexes to format 7 before byte comparison")
    args = parser.parse_args()
    try:
        compare(packs(args.reference, args.reference_root), packs(args.candidate, args.candidate_root), args.expand)
    except (ValueError, OSError, struct.error, IndexError) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
