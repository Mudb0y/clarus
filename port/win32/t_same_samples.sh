#!/bin/sh
# t_same_samples.sh BUILD_DIR -- verifies that the Windows build of clarus, run under Wine,
# produces byte-for-byte identical wave files to the host build across a suite of texts and
# options. BUILD_DIR is the Windows build directory; $CLARUS_HOST_BUILD names the host build.
# Exits 77 when the host engine cannot speak yet.
#
# `make check-arm64` runs the same texts through another program and runner: CLARUS_PROGRAM (in
# place of BUILD_DIR/clarus.exe) under CLARUS_RUN (in place of Wine), named CLARUS_SAME_WHAT.
set -u
b=${1:?usage: t_same_samples.sh BUILD_DIR}
host=${CLARUS_HOST_BUILD:?CLARUS_HOST_BUILD names the build for this machine}
wine=${WINE:-wine}
run=${CLARUS_RUN:-$wine}
prog=${CLARUS_PROGRAM:-$b/clarus.exe}
tmp=$(mktemp -d) || exit 1
trap 'rm -rf "$tmp"' EXIT
top=$(cd "$b" && pwd)
if [ -z "${CLARUS_RUN:-}" ]; then
    export WINEPREFIX="${CLARUS_WINEPREFIX:-$top/wineprefix}" WINEDEBUG="${WINEDEBUG:--all}" WINEDLLOVERRIDES="mscoree,mshtml="
    export WINEPATH="Z:$(printf '%s' "$top" | tr / '\\')"
    [ -d "$WINEPREFIX" ] || "$wine" wineboot --init >/dev/null 2>&1
fi

if ! "$host/clarus" -o "$tmp/probe.wav" "Hello." 2>/dev/null; then
    echo "the engine for the build's first language is not implemented yet"
    exit 77
fi
fail=0; n=0
check() {   # check ARGS... : the same arguments to both
    n=$((n + 1))
    "$host/clarus" -o "$tmp/h.wav" "$@" >/dev/null 2>&1; hrc=$?
    "$run" "$prog" -o "$tmp/w.wav" "$@" >/dev/null 2>&1; wrc=$?
    if [ "$hrc" != "$wrc" ] || ! cmp -s "$tmp/h.wav" "$tmp/w.wav"; then
        fail=$((fail + 1)); echo "differs (status $hrc and $wrc): $*" >&2
    fi
}
check "Hello world, this is a test of the engine."
check "It costs \$12.50 on 3 March 2024, at 10:45 a.m."
check "Dr. Smith lives at 221B Baker St., near the U.S. embassy."
check -v 3 -s 60 "A different voice, speaking slowly."
check -v 5 -p 40 -P 80 -V 90 "Pitch and volume are set."
check -R 16000 "Another sample rate."
check -R 22050 "Twenty two thousand and fifty hertz."
check -R 44100 -W "Forty four thousand one hundred hertz, wideband."
check -A "Annotated text with a \`vs50 speed change and more words."
check -S '<speak>Some <emphasis>marked up</emphasis> text.<break time="300ms"/>A pause.</speak>'
check -L de-DE "Guten Tag, wie geht es Ihnen?"
# Text that is not ASCII goes in a file: a Windows program's arguments are in the ANSI code page.
printf '\343\201\223\343\202\223\343\201\253\343\201\241\343\201\257\343\200\202\n' > "$tmp/ja.txt"
check -L ja-JP -f "$tmp/ja.txt"
printf 'Gr\303\274\303\237e aus K\303\266ln.\n' > "$tmp/de.txt"
check -L de-DE -f "$tmp/de.txt"
check "Numbers: 1, 22, 333, 4444, 55555, and 1,000,000."
check "One sentence. Another sentence? A third one!"
check "The quick brown fox jumps over the lazy dog while the engine counts samples."
if [ "$fail" -ne 0 ]; then echo "$fail of $n texts differ between the two builds" >&2; exit 1; fi
echo "the ${CLARUS_SAME_WHAT:-Windows} build says the same $n texts as this machine's, byte for byte"
