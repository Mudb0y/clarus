#!/bin/sh
# win-dist.sh BUILD_DIR DATAC "LANGS" TARGET [ECI]
#
# Assembles what a Windows user is given from a finished cross build: clarus.dll, its header
# (include/clarus.h) and import library (libclarus.dll.a), clarus.exe, LICENSE and NOTICE (and, when
# ECI is not empty, the deprecated eci.dll with eci.ini beside it), and under notices/ the file of
# every data set the packs of the build's
# languages name in their manifests (each pack is made here from the language's data files and
# read with `clarus-datac --dump`, so the list is read from the packs themselves and kept nowhere).
# A notice a manifest names and notices/ does not have stops the package: it is not made.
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
needed=
for l in $langs; do
    files=$(ls lang/"$l"/data/*.tsv lang/"$l"/data/*.clm lang/"$l"/data/*.dict 2>/dev/null || true)
    [ -n "$files" ] || continue
    # shellcheck disable=SC2086
    "$datac" -o "$b/dist-$l.pack" $files
    needed="$needed $("$datac" --dump "$b/dist-$l.pack" | sed -n 's/^notice //p')"
    rm -f "$b/dist-$l.pack"
done
for n in $(printf '%s\n' $needed | sort -u); do
    if [ ! -f "notices/$n.txt" ]; then
        echo "win-dist.sh: a pack names the notice $n and notices/$n.txt does not exist; no package" >&2
        rm -rf "$d"
        exit 1
    fi
    cp "notices/$n.txt" "$d/notices/"
done
cp notices/LICENCES "$d/notices/"
stage=$b/.dist-stage
out=$(cd "$b" && pwd)/clarus-$target.zip
rm -rf "$stage" "$out"
mkdir -p "$stage"
cp -R "$d" "$stage/clarus"
(cd "$stage" && find clarus -type f | LC_ALL=C sort | zip -q -@ "$out")
rm -rf "$stage"
echo "package: $d ($(ls "$d/notices" | wc -l) notices) and $b/clarus-$target.zip"
