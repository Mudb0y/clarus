#!/bin/sh
# nvda/build.sh OUT_DIR VERSION X86_DIST X64_DIST ARM64_DIST
#
# Assembles the NVDA add-on from three finished Windows packages (`make TARGET=... dist-win`, which
# leaves BUILD_DIR/dist): the driver (nvda/addon), manifest.ini with VERSION, the clarus.dll of each
# architecture under synthDrivers/clarus/{x86,x64,arm64}/, LICENSE, NOTICE and the notices of the
# packages, which must be the same three times. The result is OUT_DIR/clarus-VERSION.nvda-addon (a
# zip with manifest.ini at its top) and OUT_DIR/addon/, the same unpacked.
set -eu
out=${1:?usage: build.sh OUT_DIR VERSION X86_DIST X64_DIST ARM64_DIST}
version=${2:?}
x86=${3:?}
x64=${4:?}
arm64=${5:?}
here=$(cd "$(dirname "$0")" && pwd)
command -v zip >/dev/null 2>&1 || { echo "nvda/build.sh: zip is not installed" >&2; exit 1; }
case $version in
    *[!0-9.]*|.*|*.|*..*) echo "nvda/build.sh: version $version is not numbers and dots" >&2; exit 1 ;;
esac
for d in "$x86" "$x64" "$arm64"; do
    [ -f "$d/clarus.dll" ] || { echo "nvda/build.sh: no $d/clarus.dll" >&2; exit 1; }
done
want=$(cd "$x64/notices" && ls | LC_ALL=C sort)
for d in "$x86" "$arm64"; do
    [ "$(cd "$d/notices" && ls | LC_ALL=C sort)" = "$want" ] || {
        echo "nvda/build.sh: $d has other notices than $x64" >&2; exit 1; }
done

mkdir -p "$out"
out=$(cd "$out" && pwd)
a=$out/addon
rm -rf "$a"
mkdir -p "$a"
(cd "$here/addon" && find . -type f ! -name '*.pyc' ! -path '*/__pycache__/*') | while read -r f; do
    mkdir -p "$a/$(dirname "$f")"
    cp "$here/addon/$f" "$a/$f"
done
sed "s/@VERSION@/$version/" "$here/manifest.ini.in" > "$a/manifest.ini"
for pair in "x86 $x86" "x64 $x64" "arm64 $arm64"; do
    arch=${pair%% *}; d=${pair#* }
    mkdir -p "$a/synthDrivers/clarus/$arch"
    cp "$d/clarus.dll" "$a/synthDrivers/clarus/$arch/"
done
cp "$x64/LICENSE" "$x64/NOTICE" "$a/"
cp -R "$x64/notices" "$a/"

pkg=$out/clarus-$version.nvda-addon
rm -f "$pkg"
(cd "$a" && find . -type f | sed 's|^\./||' | LC_ALL=C sort | zip -q -X -@ "$pkg")
echo "add-on: $pkg ($(du -k "$pkg" | cut -f1) KiB)"
