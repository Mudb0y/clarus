#!/bin/sh
# check-exports.sh BUILD_DIR -- verify libeci exports the 72 ECI symbols under its SONAME (on an
# Apple host: libeci.1.dylib under the install name @rpath/libeci.1.dylib).
# CLARUS_CHECK_ROOT, if set, names another directory to read src/eci/exports.txt from, BUILD_DIR
# being relative to it or absolute (used by negative fixture tests in tests/vectors/base/t_exports.sh).
set -eu
B=${1:?usage: check-exports.sh BUILD_DIR}
[ -z "${CLARUS_CHECK_ROOT:-}" ] || cd "$CLARUS_CHECK_ROOT"
if [ "$(uname -s)" = Darwin ]; then lib=$B/libeci.1.dylib; else lib=$B/libeci.so.1; fi
want=src/eci/exports.txt
if [ ! -f "$want" ]; then echo "check-exports: $want, the list of the exported names, is missing" >&2; exit 1; fi
if [ ! -f "$lib" ]; then echo "check-exports: there is no $lib" >&2; exit 1; fi
tmp=${TMPDIR:-/tmp}/clarus-exports.$$
trap 'rm -f "$tmp.have" "$tmp.want" "$tmp.diff"' EXIT
if [ "$(uname -s)" = Darwin ]; then
    nm -gU "$lib" | awk '{ print $NF }' | sed 's/^_//' | LC_ALL=C sort -u > "$tmp.have"
else
    nm -D --defined-only "$lib" | awk '{ print $NF }' | sed 's/@.*//' | LC_ALL=C sort -u > "$tmp.have"
fi
sed -e '/^[[:space:]]*$/d' -e '/^#/d' "$want" | LC_ALL=C sort -u > "$tmp.want"
n=$(wc -l < "$tmp.want" | tr -d ' ')
if [ "$n" -ne 72 ]; then echo "check-exports: $want lists $n names, not 72" >&2; exit 1; fi
if ! diff "$tmp.want" "$tmp.have" > "$tmp.diff" 2>&1; then
    echo "check-exports: $lib does not export exactly the names of $want (< wanted, > exported):" >&2
    cat "$tmp.diff" >&2; exit 1
fi
if [ "$(uname -s)" = Darwin ]; then
    if [ "$(otool -D "$lib" | sed -n 2p)" = @rpath/libeci.1.dylib ]; then :; else
        echo "check-exports: $lib has no install name @rpath/libeci.1.dylib" >&2; exit 1
    fi
    echo "check-exports: 72 names, install name @rpath/libeci.1.dylib"; exit 0
fi
if readelf -d "$lib" | grep -q 'SONAME.*\[libeci\.so\.1\]'; then :; else
    echo "check-exports: $lib has no soname libeci.so.1" >&2; exit 1
fi
echo "check-exports: 72 names, soname libeci.so.1"
