#!/usr/bin/env python3
"""Compare Linux Clarus builds in fresh processes, one engine at a time.

    python3 -B tools/dev/bench_speech.py work/baseline zig-out --rounds 5
    python3 -B tools/dev/bench_speech.py work/baseline zig-out --after en-US --language en-GB

Supply installation prefixes or shared library paths. The table gives
medians. CPU times exclude loading the shared library. Anonymous memory
is the change in /proc/self/smaps_rollup since loading the library.
Measure audio and event equivalence separately with compare_speech.py.
"""

import argparse
import ctypes as c
from pathlib import Path
from statistics import median
import subprocess
import sys
from time import process_time_ns

from compare_speech import SAMPLES


def anonymous_kib():
    with open("/proc/self/smaps_rollup", encoding="ascii") as stats:
        for line in stats:
            if line.startswith("Anonymous:"):
                return int(line.split()[1])
    raise RuntimeError("no Anonymous field in smaps_rollup")


def measure(library, tag, repeats, after=None):
    lib = c.CDLL(str(library.resolve()))
    new = lib.clarus_engine_new
    new.argtypes = [c.c_char_p, c.POINTER(c.c_void_p)]
    speak = lib.clarus_engine_speak
    speak.argtypes = [c.c_void_p, c.c_char_p, c.c_size_t, c.c_uint]
    free = lib.clarus_engine_free
    free.argtypes = [c.c_void_p]
    free.restype = None
    engine = c.c_void_p()
    language = tag.encode("ascii")
    text = SAMPLES[tag].encode("utf-8")
    if after:
        prior = c.c_void_p()
        status = new(after.encode("ascii"), c.byref(prior))
        if status:
            raise RuntimeError(f"{library} cannot open {after} ({status})")
        free(prior)
    before = anonymous_kib()
    start = process_time_ns()
    status = new(language, c.byref(engine))
    elapsed = process_time_ns() - start
    if status:
        raise RuntimeError(f"{library} cannot open {tag} ({status})")
    try:
        opened = anonymous_kib()
        # A null handler still synthesises every sample. Warm up once.
        for batch in (1, repeats):
            start = process_time_ns()
            for _ in range(batch):
                status = speak(engine, text, len(text), 0)
                if status:
                    raise RuntimeError(f"{library} could not speak {tag} ({status})")
            spoken = process_time_ns() - start
        return elapsed / 1e6, spoken / repeats / 1e6, opened - before, anonymous_kib() - before
    finally:
        free(engine)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path, nargs="+")
    parser.add_argument("--rounds", type=int, default=5, help="fresh processes per build and language")
    parser.add_argument("--repeats", type=int, default=10, help="warm utterances per process")
    parser.add_argument("--language", action="append", choices=SAMPLES)
    parser.add_argument("--after", choices=SAMPLES,
                        help="open and free this locale before measuring each engine in the same process")
    parser.add_argument("--worker", action="store_true", help=argparse.SUPPRESS)
    args = parser.parse_args()
    if args.rounds < 1 or args.repeats < 1:
        parser.error("rounds and repeats must be positive")
    if args.worker:
        print(*measure(args.build[0], args.language[0], args.repeats, args.after))
        return
    libs = [b / "lib/libclarus.so" if b.is_dir() else b for b in args.build]
    print("language\tbuild\tbytes\tinit_ms\tutterance_ms\tinit_anon_KiB\twarm_anon_KiB", flush=True)
    for tag in args.language or SAMPLES:
        samples = [[] for _ in libs]
        for turn in range(args.rounds):
            for j in range(len(libs)):
                i = (j + turn) % len(libs)
                command = [sys.executable, "-B", __file__, "--worker", libs[i],
                           "--language", tag, "--repeats", str(args.repeats)]
                if args.after:
                    command.extend(["--after", args.after])
                line = subprocess.check_output(command, text=True)
                samples[i].append(tuple(map(float, line.split())))
        for lib, build, rows in zip(libs, args.build, samples):
            values = [round(median(col), 3) for col in zip(*rows)]
            print(tag, build, lib.stat().st_size, *values, sep="\t", flush=True)


if __name__ == "__main__":
    main()
