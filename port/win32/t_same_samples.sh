#!/bin/sh
# t_same_samples.sh BUILD_DIR -- verifies that the Windows build of clarus, run under Wine,
# produces byte-for-byte identical wave files to the host build across a suite of texts and
# options. BUILD_DIR is the Windows build directory; $CLARUS_HOST_BUILD names the host build.
# Exits 77 when the host engine cannot speak yet.
set -u
b=${1:?usage: t_same_samples.sh BUILD_DIR}
host=${CLARUS_HOST_BUILD:?CLARUS_HOST_BUILD names the build for this machine}
wine=${WINE:-wine}
tmp=$(mktemp -d) || exit 1
trap 'rm -rf "$tmp"' EXIT
top=$(cd "$b" && pwd)
export WINEPREFIX="${CLARUS_WINEPREFIX:-$top/wineprefix}" WINEDEBUG="${WINEDEBUG:--all}" WINEDLLOVERRIDES="mscoree,mshtml="
export WINEPATH="Z:$(printf '%s' "$top" | tr / '\\')"
[ -d "$WINEPREFIX" ] || "$wine" wineboot --init >/dev/null 2>&1

if ! "$host/clarus" -o "$tmp/probe.wav" "Hello." 2>/dev/null; then
    echo "the engine for the build's first language is not implemented yet"
    exit 77
fi
fail=0; n=0
check() {   # check ARGS... : the same arguments to both
    n=$((n + 1))
    "$host/clarus" -o "$tmp/h.wav" "$@" >/dev/null 2>&1; hrc=$?
    "$wine" "$b/clarus.exe" -o "$tmp/w.wav" "$@" >/dev/null 2>&1; wrc=$?
    if [ "$hrc" != "$wrc" ] || ! cmp -s "$tmp/h.wav" "$tmp/w.wav"; then
        fail=$((fail + 1)); echo "differs (status $hrc and $wrc): $*" >&2
    fi
}
check "Hello world, this is a test of the engine."
check "It costs \$12.50 on 3 March 2024, at 10:45 a.m."
check "Dr. Smith lives at 221B Baker St., near the U.S. embassy."
check -v 3 -s 60 "A different voice, speaking slowly."
check -v 5 -p 40 -P 80 -V 90 "Pitch and volume are set."
check -R 1 "Another sample rate."
check -R 22050 "Twenty two thousand and fifty hertz."
check -A "Annotated text with a \`vs50 speed change and more words."
check -r -s 150 "Real world units."
check "Numbers: 1, 22, 333, 4444, 55555, and 1,000,000."
check "One sentence. Another sentence? A third one!"
check "The quick brown fox jumps over the lazy dog while the engine counts samples."
if [ "$fail" -ne 0 ]; then echo "$fail of $n texts differ between the two builds" >&2; exit 1; fi
echo "the Windows build says the same $n texts as this machine's, byte for byte"
