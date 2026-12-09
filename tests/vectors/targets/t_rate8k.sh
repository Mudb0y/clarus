#!/bin/sh
# t_rate8k.sh BUILD_DIR -- clarus-targets handles an 8,000 Hz scaled-rational session cleanly.
#
# A fresh Finnish or Brazilian Portuguese instance starts at its default internal pitch until an
# explicit baseline change is applied, so neither stage F nor voice setup depends on overwriting
# that initial pitch value during 8,000 Hz runs. This verifies that forcing `clarus-targets` at
# 8,000 Hz on a Finnish L3 segment file produces identical track points whether or not the file's
# pitch column is modified.
set -u
B=${1:?usage: t_rate8k.sh BUILD_DIR}
stage=$B/tools/clarus-stage
run=$B/tools/clarus-targets
if [ ! -x "$stage" ] || [ ! -x "$run" ]; then
    echo "t_rate8k: clarus-stage or clarus-targets in this build is not implemented yet"
    exit 77
fi
tmp=$(mktemp -d "${TMPDIR:-/tmp}/clarus-rate8k.XXXXXX") || exit 1
trap 'rm -rf "$tmp"' EXIT

if ! "$stage" -L fifi -R 0 --emit L3="$tmp/seg" -- "Kissa istuu talossa." 2> "$tmp/err"; then
    echo "t_rate8k: the free run failed: $(head -n 1 "$tmp/err")" >&2
    exit 1
fi
# The same file with every v_pitch a tenth of a hertz higher.
awk -F'\t' -v OFS='\t' '
    /^#/ { print; next }
    !c { for (i = 1; i <= NF; i++) if ($i == "v_pitch") c = i; print; next }
    { if ($c != "-") $c = $c + 0.1; print }' "$tmp/seg" > "$tmp/seg2"
if cmp -s "$tmp/seg" "$tmp/seg2"; then
    echo "t_rate8k: the pitch column was not changed" >&2
    exit 1
fi

# speak FILE OUT: clarus-targets eval at 8,000 Hz; fails if the session or a segment was refused
speak() {
    { echo "@@ 1 $(wc -c < "$1") 8000"; cat "$1"; } | "$run" eval -L fifi > "$2" 2> "$tmp/err" || return 1
    # the records after the head are six int32 each; a refusal has -1 as its second value
    head=$(grep -a -b '^@@data$' "$2" | cut -d: -f1)
    [ -n "$head" ] || return 1
    tail -c +$((head + 8)) "$2" | od -An -v -td4 -w24 | awk '$2 == -1 { bad = 1 } END { exit bad }'
}
fail=0
speak "$tmp/seg" "$tmp/a" || { echo "t_rate8k: our own segment file was refused at 8,000 Hz" >&2; fail=1; }
speak "$tmp/seg2" "$tmp/b" || { echo "t_rate8k: the file with another pitch was refused at 8,000 Hz" >&2; fail=1; }
if [ $fail -eq 0 ] && ! cmp -s "$tmp/a" "$tmp/b"; then
    echo "t_rate8k: the pitch column changed the points" >&2
    fail=1
fi
[ $fail -eq 0 ] && echo "t_rate8k: a later-lineage session at 8,000 Hz is spoken whatever its starting pitch"
exit $fail
