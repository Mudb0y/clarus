#!/bin/sh
# t_preset_volume.sh BUILD_DIR -- forced runs honour the requested preset voice's full settings
# (including volume across shared-family dialects and CLARUS_LF_LATER_LINEAGE languages).
#
# In each of the five affected dialects/languages (British English, Latin American Spanish,
# Canadian French, Finnish, Brazilian Portuguese), at two preset voices, `clarus` speaks a sentence,
# `clarus-stage` writes free-run plan/points, and forcing from those files with the same preset
# voice must match `clarus`'s samples byte for byte, while forcing preset voice 1 differs.
set -u
B=${1:?usage: t_preset_volume.sh BUILD_DIR}
stage=$B/tools/clarus-stage
if [ ! -x "$stage" ] || [ ! -x "$B/clarus" ]; then
    echo "t_preset_volume: clarus-stage or clarus in this build is not implemented yet"
    exit 77
fi
tmp=$(mktemp -d "${TMPDIR:-/tmp}/clarus-presetvol.XXXXXX") || exit 1
trap 'rm -rf "$tmp"' EXIT
fail=0
bad() { echo "t_preset_volume: $*" >&2; fail=1; }

# one TAG VOICE TEXT
one() {
    d=$tmp/$1-$2
    mkdir -p "$d"
    "$B/clarus" -L "$1" -v "$2" -o "$d/lib.wav" -- "$3" 2> "$d/err" ||
        { bad "$1 voice $2: the library failed: $(head -n 1 "$d/err")"; return; }
    "$stage" -L "$1" -v "$2" -w "$d/free.wav" --emit L3="$d/seg" --emit L5="$d/str" -- "$3" 2> "$d/err" ||
        { bad "$1 voice $2: the free run failed: $(head -n 1 "$d/err")"; return; }
    cmp -s "$d/lib.wav" "$d/free.wav" || bad "$1 voice $2: the driver's free run is not the library's"
    "$stage" -L "$1" -v "$2" --force L3="$d/seg" --force L5="$d/str" -w "$d/forced.wav" 2> "$d/err" ||
        { bad "$1 voice $2: the forced run failed: $(head -n 1 "$d/err")"; return; }
    cmp -s "$d/lib.wav" "$d/forced.wav" ||
        bad "$1 voice $2: forced from its own plan and points, the samples are not the library's"
    "$stage" -L "$1" -v 1 --force L3="$d/seg" --force L5="$d/str" -w "$d/v1.wav" 2> /dev/null
    if cmp -s "$d/lib.wav" "$d/v1.wav"; then
        bad "$1 voice $2: forced at voice 1 the samples are still voice $2's: the test cannot see the preset"
    fi
}

for v in 2 3; do
    one engb "$v" "The cat sleeps in the house."
    one esus "$v" "El gato duerme en la casa."
    one frca "$v" "Le chat dort dans la maison."
    one fifi "$v" "Kissa istuu talossa."
    one ptbr "$v" "O gato dorme na casa."
done
[ $fail -eq 0 ] && echo "t_preset_volume: a forced run at voices 2 and 3 is the library's (engb esus frca fifi ptbr)"
exit $fail
