#!/usr/bin/env python3
"""Compare Linux Clarus builds in fresh processes.

    python3 -B tools/dev/bench_speech.py work/baseline zig-out --rounds 5
    python3 -B tools/dev/bench_speech.py work/baseline zig-out --after en-US --language en-GB
    python3 -B tools/dev/bench_speech.py work/baseline zig-out --together

Supply installation prefixes or shared library paths. The table gives
medians. CPU times exclude loading the shared library. Anonymous memory
is the change in /proc/self/smaps_rollup since loading the library.
By default each process opens one engine. With --together, keep the
selected engines open in one process. Opening and warm speech times
then cover a complete pass through the selected languages.
Measure audio and event equivalence separately with compare_speech.py.
"""

import argparse
import ctypes as c
from pathlib import Path
from statistics import median
import subprocess
import sys
from time import process_time_ns

from compare_cases import library as load_library
from compare_speech import SAMPLES


def anonymous_kib():
    with open("/proc/self/smaps_rollup", encoding="ascii") as stats:
        for line in stats:
            if line.startswith("Anonymous:"):
                return int(line.split()[1])
    raise RuntimeError("no Anonymous field in smaps_rollup")


def measure(library, tags, repeats, after=None):
    lib = load_library(library)
    new = lib.clarus_engine_new
    speak = lib.clarus_engine_speak
    free = lib.clarus_engine_free

    def check_language(engine, tag):
        language = lib.clarus_engine_language(engine)
        if not language or language.contents.tag != tag.encode("ascii"):
            raise RuntimeError(f"{library} does not provide {tag}")

    engines = [(c.c_void_p(), tag, tag.encode("ascii"), SAMPLES[tag].encode("utf-8")) for tag in tags]
    if after:
        prior = c.c_void_p()
        status = new(after.encode("ascii"), c.byref(prior))
        if status:
            raise RuntimeError(f"{library} cannot open {after} ({status})")
        try:
            check_language(prior, after)
        finally:
            free(prior)
    before = anonymous_kib()
    count = 0
    try:
        start = process_time_ns()
        for engine, tag, language, _ in engines:
            status = new(language, c.byref(engine))
            if status:
                raise RuntimeError(f"{library} cannot open {tag} ({status})")
            count += 1
        elapsed = process_time_ns() - start
        opened = anonymous_kib()
        for engine, tag, _, _ in engines:
            check_language(engine, tag)
        # A null handler still synthesises every sample. Warm up once.
        for batch in (1, repeats):
            start = process_time_ns()
            for _ in range(batch):
                for engine, tag, _, text in engines:
                    status = speak(engine, text, len(text), 0)
                    if status:
                        raise RuntimeError(f"{library} could not speak {tag} ({status})")
            spoken = process_time_ns() - start
        return elapsed / 1e6, spoken / repeats / 1e6, opened - before, anonymous_kib() - before
    finally:
        for engine, _, _, _ in engines[:count]:
            free(engine)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("build", type=Path, nargs="+")
    parser.add_argument("--rounds", type=int, default=5, help="fresh processes per build and group")
    parser.add_argument("--repeats", type=int, default=10, help="warm utterances per engine")
    parser.add_argument("--language", action="append", choices=SAMPLES)
    parser.add_argument("--together", action="store_true",
                        help="keep all selected engines open and measure a full pass")
    parser.add_argument("--after", choices=SAMPLES,
                        help="open and free this locale before measuring each process")
    parser.add_argument("--worker", action="store_true", help=argparse.SUPPRESS)
    args = parser.parse_args()
    if args.rounds < 1 or args.repeats < 1:
        parser.error("rounds and repeats must be positive")
    tags = args.language or list(SAMPLES)
    if args.worker:
        print(*measure(args.build[0], tags, args.repeats, args.after))
        return
    libs = [b / "lib/libclarus.so" if b.is_dir() else b for b in args.build]
    unit = "pass_ms" if args.together else "utterance_ms"
    print(f"language\tbuild\tbytes\tinit_ms\t{unit}\tinit_anon_KiB\twarm_anon_KiB", flush=True)
    groups = [tags] if args.together else [[tag] for tag in tags]
    for group in groups:
        samples = [[] for _ in libs]
        for turn in range(args.rounds):
            for j in range(len(libs)):
                i = (j + turn) % len(libs)
                command = [sys.executable, "-B", __file__, "--worker", libs[i], "--repeats", str(args.repeats)]
                for tag in group:
                    command.extend(["--language", tag])
                if args.after:
                    command.extend(["--after", args.after])
                line = subprocess.check_output(command, text=True)
                samples[i].append(tuple(map(float, line.split())))
        for lib, build, rows in zip(libs, args.build, samples):
            values = [round(median(col), 3) for col in zip(*rows)]
            print(",".join(group), build, lib.stat().st_size, *values, sep="\t", flush=True)


if __name__ == "__main__":
    main()
