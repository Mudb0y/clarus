#!/bin/sh
# notices.sh DATAC "LANGS" WORK_DIR DEST_DIR
#
# Copies into DEST_DIR what a binary package of these languages must carry beside LICENSE and
# NOTICE: notices/LICENCES, and the file of every data set that the packs of the languages name in
# their manifests. Each pack is made in WORK_DIR from the language's data files and read with
# `clarus-datac --dump`, so the list is read from the packs themselves and kept nowhere. A notice a
# manifest names and notices/ does not have is an error: the caller makes no package.
# Run from the top of the checkout (packaging/win-dist.sh, packaging/linux-dist.sh).
set -eu
datac=${1:?usage: notices.sh DATAC "LANGS" WORK_DIR DEST_DIR}
langs=${2:?}
work=${3:?}
dest=${4:?}
mkdir -p "$dest"
needed=
for l in $langs; do
    files=$(ls lang/"$l"/data/*.tsv lang/"$l"/data/*.clm lang/"$l"/data/*.dict 2>/dev/null || true)
    [ -n "$files" ] || continue
    # shellcheck disable=SC2086
    "$datac" -o "$work/notices-$l.pack" $files
    needed="$needed $("$datac" --dump "$work/notices-$l.pack" | sed -n 's/^notice //p')"
    rm -f "$work/notices-$l.pack"
done
# shellcheck disable=SC2086  # $needed is a list of words
for n in $(printf '%s\n' $needed | sort -u); do
    if [ ! -f "notices/$n.txt" ]; then
        echo "notices.sh: a pack names the notice $n and notices/$n.txt does not exist; no package" >&2
        exit 1
    fi
    cp "notices/$n.txt" "$dest/"
done
cp notices/LICENCES "$dest/"
