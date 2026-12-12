#!/bin/sh
# linux-dist.sh BUILD_DIR DATAC "LANGS" ARCH GLIBC
#
# Checks and packages a build of libclarus.so.1 and clarus made for Linux at large rather than for
# the nix shell (`make dist-linux`: zig cc -target ARCH-linux-gnu.GLIBC). What a user is given, in
# BUILD_DIR/dist/ and as BUILD_DIR/clarus-linux-ARCH.tar.gz (one directory, clarus/):
#
#   bin/clarus                  the command-line program; it finds the library in ../lib
#   lib/libclarus.so.1          the library, and the link libclarus.so for -lclarus
#   lib/pkgconfig/clarus.pc     for pkg-config, wherever the tree is put
#   include/clarus.h
#   LICENSE, NOTICE, notices/   the licences (packaging/notices.sh)
#
# The build is read back first (readelf), and nothing is packaged unless: both files are ARCH code;
# they ask glibc for nothing newer than GLIBC and for nothing private, and need no library but
# glibc's own (and libclarus.so.1, for the program); the library exports exactly the names of
# src/api/exports.txt (tools/dev/check-api-exports.sh); the program asks for the standard loader of
# ARCH and looks for the library in $ORIGIN/../lib.
set -eu
b=${1:?usage: linux-dist.sh BUILD_DIR DATAC "LANGS" ARCH GLIBC}
datac=${2:?}
langs=${3:?}
arch=${4:?}
glibc=${5:?}
case $arch in
x86_64)  machine='Advanced Micro Devices X86-64'; interp=/lib64/ld-linux-x86-64.so.2 ;;
aarch64) machine='AArch64';                       interp=/lib/ld-linux-aarch64.so.1 ;;
*) echo "linux-dist.sh: there is no Linux package for $arch" >&2; exit 1 ;;
esac
fail() { echo "linux-dist.sh: $*; no package" >&2; exit 1; }
vsort() { sort -t. -k1,1n -k2,2n -k3,3n; }

lib=$b/libclarus.so.1
prog=$b/clarus
for f in "$lib" "$prog"; do
    [ -f "$f" ] || fail "there is no $f"
    readelf -h "$f" | grep -q "Machine:[[:space:]]*$machine\$" || fail "$f is not $arch code"
    for n in $(readelf -d "$f" | sed -n 's/.*(NEEDED).*\[\(.*\)\]$/\1/p'); do
        case $n in
        libc.so.6|libm.so.6|libpthread.so.0|libdl.so.2|ld-linux-*) ;;
        libclarus.so.1) [ "$f" = "$prog" ] || fail "$f needs $n" ;;
        *) fail "$f needs $n, which is not part of glibc" ;;
        esac
    done
    if readelf -V "$f" | grep -q 'Name: GLIBC_PRIVATE'; then fail "$f uses glibc's private interface"; fi
    newest=$(readelf -V "$f" | sed -n 's/.*Name: GLIBC_\([0-9][0-9.]*\).*/\1/p' | vsort | tail -n 1)
    if [ -n "$newest" ] && [ "$(printf '%s\n%s\n' "$newest" "$glibc" | vsort | tail -n 1)" != "$glibc" ]; then
        fail "$f asks for GLIBC_$newest, newer than $glibc"
    fi
done
[ "$(readelf -l "$prog" | sed -n 's/.*Requesting program interpreter: \(.*\)\]$/\1/p')" = "$interp" ] ||
    fail "$prog does not ask for the loader $interp"
readelf -d "$prog" | grep -E '\((RUNPATH|RPATH)\)' | grep -q '\$ORIGIN/\.\./lib' ||
    fail "$prog does not look for the library in \$ORIGIN/../lib"
tools/dev/check-api-exports.sh "$b" >/dev/null || fail "$lib does not export what it should"

d=$b/dist
rm -rf "$d"
mkdir -p "$d/bin" "$d/lib/pkgconfig" "$d/include"
cp "$prog" "$d/bin/"
cp "$lib" "$d/lib/"
ln -s libclarus.so.1 "$d/lib/libclarus.so"
cp include/clarus.h "$d/include/"
cp LICENSE NOTICE "$d/"
version=$(awk '/^.define CLARUS_VERSION_(MAJOR|MINOR|PATCH) /{printf "%s%s", s, $3; s="."}' include/clarus.h)
cat > "$d/lib/pkgconfig/clarus.pc" <<EOF
prefix=\${pcfiledir}/../..
includedir=\${prefix}/include
libdir=\${prefix}/lib

Name: clarus
Description: Clarus formant text-to-speech engine
Version: $version
Libs: -L\${libdir} -lclarus
Cflags: -I\${includedir}
EOF
packaging/notices.sh "$datac" "$langs" "$b" "$d/notices" || { rm -rf "$d"; exit 1; }

stage=$b/.dist-stage
out=$(cd "$b" && pwd)/clarus-linux-$arch.tar.gz
rm -rf "$stage" "$out"
mkdir -p "$stage"
cp -R "$d" "$stage/clarus"
(cd "$stage" && tar --sort=name --owner=0 --group=0 --numeric-owner -cf - clarus) | gzip -n -9 > "$out"
rm -rf "$stage"
echo "package: $d ($arch, glibc $glibc or later, $(ls "$d/notices" | wc -l) notices) and $out"
