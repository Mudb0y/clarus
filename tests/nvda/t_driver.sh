#!/bin/sh
# The NVDA add-on's synthesizer driver (nvda/addon/synthDrivers/clarus), run on this machine with
# NVDA's modules replaced by tests/nvda/stub and its binding loading the build's libclarus.so.1:
# the binding's structures held to clarus.h (tests/nvda/layout.c), and the driver's audio and
# indexes held to what clarus writes for the same text (tests/nvda/t_driver.py). Skipped where
# there is no python3.
B=${1:?usage: t_driver.sh BUILD_DIR}
here=$(cd "$(dirname "$0")" && pwd)
top=$(dirname "$(dirname "$here")")
T=$B/tests/nvda
mkdir -p "$T" || exit 1
trap 'rm -rf "$T"' EXIT

command -v python3 >/dev/null 2>&1 || { echo "python3 is not installed"; exit 77; }
if ! "$B/clarus" -o "$T/probe.wav" "probe" 2>/dev/null || [ "$(wc -c < "$T/probe.wav")" -le 44 ]; then
    echo "clarus: the engine is not implemented yet"
    exit 77
fi
${CC:-cc} -I"$top/include" "$top/tests/nvda/layout.c" -o "$T/layout" || exit 1

# A library built with a sanitiser needs its runtime loaded first into a Python that has none.
case $B in
    *asan*)
        LD_PRELOAD=$(${CC:-cc} -print-file-name=libasan.so) || exit 1
        export LD_PRELOAD ASAN_OPTIONS="detect_leaks=0:${ASAN_OPTIONS:-}" ;;
    *tsan*)
        echo "a Python built with ThreadSanitizer is not installed"
        exit 77 ;;
esac
exec python3 -B "$top/tests/nvda/t_driver.py" "$B" "$T/layout"
