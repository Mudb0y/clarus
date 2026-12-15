#!/bin/sh
# win-dist.sh BUILD_DIR DATAC "LANGS" TARGET [ECI]
#
# Assembles what a Windows user is given from a finished cross build: clarus.dll, its header
# (include/clarus.h) and import library (libclarus.dll.a), clarus.exe, LICENSE and NOTICE (and, when
# ECI is not empty, the deprecated eci.dll with eci.ini beside it), and under notices/ the notices
# of the data the build's languages are made from (packaging/notices.sh); a notice missing from
# notices/ stops the package.
# The result is BUILD_DIR/dist/ and BUILD_DIR/clarus-TARGET.zip.
set -eu
b=${1:?usage: win-dist.sh BUILD_DIR DATAC "LANGS" TARGET [ECI]}
datac=${2:?}
langs=${3:?}
target=${4:?}
eci=${5:-}
command -v zip >/dev/null 2>&1 || {
    echo "win-dist.sh: zip command is required but not found in PATH" >&2
    exit 1
}
d=$b/dist
rm -rf "$d"
mkdir -p "$d/notices"
cp "$b/clarus.dll" "$b/libclarus.dll.a" include/clarus.h "$b/clarus.exe" LICENSE NOTICE "$d/"
if [ -n "$eci" ]; then cp "$b/eci.dll" "$b/eci.ini" "$d/"; fi
packaging/notices.sh "$datac" "$langs" "$b" "$d/notices" || { rm -rf "$d"; exit 1; }
stage=$b/.dist-stage
out=$(cd "$b" && pwd)/clarus-$target.zip
rm -rf "$stage" "$out"
mkdir -p "$stage"
cp -R "$d" "$stage/clarus"
(cd "$stage" && find clarus -type f | LC_ALL=C sort | zip -q -@ "$out")
rm -rf "$stage"
echo "package: $d ($(ls "$d/notices" | wc -l) notices) and $b/clarus-$target.zip"
