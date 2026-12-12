#!/bin/sh
# check-api-exports.sh BUILD_DIR -- verify libclarus.so.1 exports exactly the names of
# src/api/exports.txt, each in version node CLARUS_1, under the soname libclarus.so.1; and that the
# list is exactly the functions include/clarus.h declares CLARUS_API.
set -eu
B=${1:?usage: check-api-exports.sh BUILD_DIR}
lib=$B/libclarus.so.1
want=src/api/exports.txt
hdr=include/clarus.h
if [ ! -f "$want" ]; then echo "check-api-exports: $want, the list of the exported names, is missing" >&2; exit 1; fi
if [ ! -f "$lib" ]; then echo "check-api-exports: there is no $lib" >&2; exit 1; fi
tmp=${TMPDIR:-/tmp}/clarus-api-exports.$$
trap 'rm -f "$tmp".*' EXIT
sed -e '/^[[:space:]]*$/d' -e '/^#/d' "$want" | LC_ALL=C sort -u > "$tmp.want"
# the header: every name declared after CLARUS_API, a function (a name before an opening parenthesis)
sed -n 's/^CLARUS_API[^(]*[ *]\([A-Za-z_][A-Za-z0-9_]*\)(.*/\1/p' "$hdr" | LC_ALL=C sort -u > "$tmp.hdr"
if ! diff "$tmp.want" "$tmp.hdr" > "$tmp.diff" 2>&1; then
    echo "check-api-exports: $want and the CLARUS_API functions of $hdr differ (< list, > header):" >&2
    cat "$tmp.diff" >&2; exit 1
fi
nm -D --defined-only "$lib" | awk '{ print $NF }' | grep -v '^CLARUS_1$' | LC_ALL=C sort -u > "$tmp.have"
sed 's/$/@@CLARUS_1/' "$tmp.want" > "$tmp.wantv"
if ! diff "$tmp.wantv" "$tmp.have" > "$tmp.diff" 2>&1; then
    echo "check-api-exports: $lib does not export exactly the names of $want in CLARUS_1 (< wanted, > exported):" >&2
    cat "$tmp.diff" >&2; exit 1
fi
if readelf -d "$lib" | grep -q 'SONAME.*\[libclarus\.so\.1\]'; then :; else
    echo "check-api-exports: $lib has no soname libclarus.so.1" >&2; exit 1
fi
echo "check-api-exports: $(wc -l < "$tmp.want" | tr -d ' ') names in CLARUS_1, soname libclarus.so.1"
