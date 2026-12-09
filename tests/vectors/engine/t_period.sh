#!/bin/sh
# t_period.sh BUILD_DIR -- forced runs default to the language's own frame period.
#
# Ten languages use a 5 ms frame period and two scaled-rational languages (Finnish, Brazilian
# Portuguese) use 1 ms. `clarus-stage` must match the language's default period unless overridden
# with --period: for one sentence in each mode, a free run writes its level files, and the run
# forced from those files with no --period must match the free run's samples byte for byte, while
# forcing the other period must produce different samples.
set -u
B=${1:?usage: t_period.sh BUILD_DIR}
stage=$B/tools/clarus-stage
if [ ! -x "$stage" ]; then
    echo "t_period: clarus-stage in this build is not implemented yet"
    exit 77
fi
tmp=$(mktemp -d "${TMPDIR:-/tmp}/clarus-period.XXXXXX") || exit 1
trap 'rm -rf "$tmp"' EXIT
fail=0

# one TAG OTHER-PERIOD TEXT
one() {
    d=$tmp/$1
    mkdir -p "$d"
    if ! "$stage" -L "$1" -w "$d/free.wav" --emit L3="$d/seg" --emit L5="$d/str" \
            --emit L6="$d/frm" --emit LE="$d/ev" -- "$3" 2> "$d/err"; then
        echo "t_period: $1: the free run failed: $(head -n 1 "$d/err")" >&2
        fail=1
        return
    fi
    for lv in L5 L6; do
        f="--force L3=$d/seg --force L5=$d/str"
        [ $lv = L6 ] && f="$f --force L6=$d/frm --force LE=$d/ev"
        # shellcheck disable=SC2086
        if ! "$stage" -L "$1" $f -w "$d/$lv.wav" 2> "$d/err"; then
            echo "t_period: $1: the run forced to $lv failed: $(head -n 1 "$d/err")" >&2
            fail=1
            continue
        fi
        if ! cmp -s "$d/free.wav" "$d/$lv.wav"; then
            echo "t_period: $1: forced to $lv from its own levels, the samples are not the free run's" >&2
            fail=1
        fi
    done
    # shellcheck disable=SC2086
    "$stage" -L "$1" --period "$2" --force L3="$d/seg" --force L5="$d/str" -w "$d/wrong.wav" \
        2> /dev/null
    if cmp -s "$d/free.wav" "$d/wrong.wav"; then
        echo "t_period: $1: at a period of $2 ms the forced run is still the free run's: the test cannot see the period" >&2
        fail=1
    fi
}

one fifi 5 "Kissa istuu talossa."
one ptbr 5 "O gato dorme na casa."
one enus 1 "The cat sleeps in the house."
[ $fail -eq 0 ] && echo "t_period: a forced run is at the language's frame period (fifi, ptbr 1 ms; enus 5 ms)"
exit $fail
