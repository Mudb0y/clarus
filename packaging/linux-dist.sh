#!/bin/sh
# linux-dist.sh BUILD_DIR DATAC "LANGS" ARCH GLIBC
#
# Checks and packages a build of libclarus.so.1, clarus and sd_clarus made for Linux at large rather
# than for the nix shell (`make dist-linux`: zig cc -target ARCH-linux-gnu.GLIBC). What a user is
# given, in BUILD_DIR/dist/ and as BUILD_DIR/clarus-linux-ARCH.tar.gz (one directory, clarus/):
#
#   install.sh                  puts all of it in place (packaging/linux-install.sh; install.sh --help)
#   bin/clarus                  the command-line program; it finds the library in ../lib
#   lib/libclarus.so.1          the library, and the link libclarus.so for -lclarus
#   lib/pkgconfig/clarus.pc     for pkg-config, wherever the tree is put
#   include/clarus.h
#   libexec/speech-dispatcher-modules/sd_clarus
#                               the Speech Dispatcher module (Speech Dispatcher 0.12 or later)
#   etc/speech-dispatcher/modules/clarus.conf
#                               its settings, all commented out (speechd/clarus.conf)
#   LICENSE, NOTICE, notices/   the licences (packaging/notices.sh)
#
# The build is read back first (readelf), and nothing is packaged unless: the three files are ARCH
# code; they ask glibc for nothing newer than GLIBC and for nothing private, and need no library but
# glibc's own, libclarus.so.1 (the program and the module) and libspeechd_module.so.0 (the module);
# none names a directory of this machine to find libraries in; the library exports exactly the
# names of src/api/exports.txt (tools/dev/check-api-exports.sh); the program and the module ask for
# the standard loader of ARCH, and look for the library in $ORIGIN/../lib and $ORIGIN/../../lib.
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
module=$b/sd_clarus
for f in "$lib" "$prog" "$module"; do
    [ -f "$f" ] || fail "there is no $f"
    readelf -h "$f" | grep -q "Machine:[[:space:]]*$machine\$" || fail "$f is not $arch code"
    for n in $(readelf -d "$f" | sed -n 's/.*(NEEDED).*\[\(.*\)\]$/\1/p'); do
        case $n in
        libc.so.6|libm.so.6|libpthread.so.0|libdl.so.2|ld-linux-*) ;;
        libclarus.so.1) [ "$f" != "$lib" ] || fail "$f needs $n" ;;
        libspeechd_module.so.0) [ "$f" = "$module" ] || fail "$f needs $n" ;;
        *) fail "$f needs $n, which is neither part of glibc nor of Clarus or Speech Dispatcher" ;;
        esac
    done
    for p in $(readelf -d "$f" | sed -n 's/.*(R\(UN\)\{0,1\}PATH).*\[\(.*\)\]$/\2/p' | tr ':' ' '); do
        # shellcheck disable=SC2016  # the literal $ORIGIN of the dynamic loader
        case $p in '$ORIGIN'|'$ORIGIN/'*) ;; *) fail "$f looks for libraries in $p, outside its package" ;; esac
    done
    if readelf -V "$f" | grep -q 'Name: GLIBC_PRIVATE'; then fail "$f uses glibc's private interface"; fi
    newest=$(readelf -V "$f" | sed -n 's/.*Name: GLIBC_\([0-9][0-9.]*\).*/\1/p' | vsort | tail -n 1)
    if [ -n "$newest" ] && [ "$(printf '%s\n%s\n' "$newest" "$glibc" | vsort | tail -n 1)" != "$glibc" ]; then
        fail "$f asks for GLIBC_$newest, newer than $glibc"
    fi
done
for f in "$prog" "$module"; do
    [ "$(readelf -l "$f" | sed -n 's/.*Requesting program interpreter: \(.*\)\]$/\1/p')" = "$interp" ] ||
        fail "$f does not ask for the loader $interp"
done
readelf -d "$prog" | grep -E '\((RUNPATH|RPATH)\)' | grep -q '\$ORIGIN/\.\./lib' ||
    fail "$prog does not look for the library in \$ORIGIN/../lib"
readelf -d "$module" | grep -E '\((RUNPATH|RPATH)\)' | grep -q '\$ORIGIN/\.\./\.\./lib' ||
    fail "$module does not look for the library in \$ORIGIN/../../lib"
tools/dev/check-api-exports.sh "$b" >/dev/null || fail "$lib does not export what it should"

d=$b/dist
rm -rf "$d"
mkdir -p "$d/bin" "$d/lib/pkgconfig" "$d/include" "$d/libexec/speech-dispatcher-modules" \
    "$d/etc/speech-dispatcher/modules"
cp "$prog" "$d/bin/"
cp "$lib" "$d/lib/"
ln -s libclarus.so.1 "$d/lib/libclarus.so"
cp include/clarus.h "$d/include/"
cp "$module" "$d/libexec/speech-dispatcher-modules/"
cp speechd/clarus.conf "$d/etc/speech-dispatcher/modules/"
cp LICENSE NOTICE "$d/"
version=$(awk '/^.define CLARUS_VERSION_(MAJOR|MINOR|PATCH) /{printf "%s%s", s, $3; s="."}' include/clarus.h)
sed -e "s/@ARCH@/$arch/g" -e "s/@VERSION@/$version/g" packaging/linux-install.sh > "$d/install.sh"
chmod 755 "$d/install.sh"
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
