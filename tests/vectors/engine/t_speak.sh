#!/bin/sh
# t_speak.sh BUILD_DIR [--record] -- regression check on unforced annotated speech synthesis:
#
# Runs `clarus-stage --session` on pronunciation-annotated sessions and verifies sample and message
# line hashes against tests/selfhash/<session>.tsv (matching tests/selfhash/t_selfhash.sh format:
# PCM hash skipping the 44-byte WAV header, plus event lines with phoneme indices on), and checks
# that `clarus` produces the same samples. Pass --record to update hashes when intentionally changed.
set -u
B=${1:?usage: t_speak.sh BUILD_DIR [--record]}
mode=${2:-check}
stage=$B/tools/clarus-stage
if [ ! -x "$stage" ] || [ ! -x "$B/clarus" ]; then
    echo "t_speak: clarus-stage or clarus in this build is not implemented yet"
    exit 77
fi
sessions="en-pronunciations"
tmp=$(mktemp -d "${TMPDIR:-/tmp}/clarus-speak.XXXXXX") || exit 1
trap 'rm -rf "$tmp"' EXIT
fail=0
for name in $sessions; do
    f=tests/corpus/$name.cls
    "$stage" --session "$f" -o "$tmp/ev" -w "$tmp/wav" 2> "$tmp/err"
    rc=$?
    if [ $rc -ne 0 ]; then
        if grep -q "NOSYS" "$tmp/err"; then
            echo "t_speak: a module on US English's path is not implemented yet"
            exit 77
        fi
        echo "t_speak: $name: clarus-stage failed (status $rc): $(head -n 1 "$tmp/err")" >&2
        fail=1
        continue
    fi
    [ "$(wc -c < "$tmp/wav")" -gt 44 ] || { echo "t_speak: $name: no samples" >&2; fail=1; continue; }
    wave=$(tail -c +45 "$tmp/wav" | sha256sum | cut -d' ' -f1)
    events=$(sha256sum < "$tmp/ev" | cut -d' ' -f1)
    # the library: the session's one text, annotations on, through eci.h
    text=$(awk '/^text /{ sub(/^text /, ""); print; exit }' "$f")
    "$B/clarus" -L enus -A -o "$tmp/lib.wav" -- "$text" 2> "$tmp/err" ||
        { echo "t_speak: $name: clarus failed: $(head -n 1 "$tmp/err")" >&2; fail=1; }
    cmp -s "$tmp/wav" "$tmp/lib.wav" ||
        { echo "t_speak: $name: the library's samples are not the driver's" >&2; fail=1; }
    rec=tests/selfhash/$name.tsv
    if [ "$mode" = --record ]; then
        {
            echo "#: clarus-data 1"
            echo "#: kind selfhash"
            echo "#: lang -"
            echo "#: origin own-output"
            echo "#: source clarus-stage --session tests/corpus/$name.cls (tests/vectors/engine/t_speak.sh)"
            printf 'wave\t%s\nevents\t%s\n' "$wave" "$events"
        } > "$rec"
        continue
    fi
    if [ ! -f "$rec" ]; then
        echo "t_speak: $name: not recorded (t_speak.sh BUILD --record writes it)" >&2
        fail=1
        continue
    fi
    for level in wave events; do
        want=$(awk -F'\t' -v l=$level '$1 == l { print $2 }' "$rec")
        got=$wave; [ $level = events ] && got=$events
        if [ "$want" != "$got" ]; then
            echo "t_speak: $name: the $level hash moved ($want -> $got); re-record in the commit that says why" >&2
            fail=1
        fi
    done
done
[ $fail -eq 0 ] && echo "t_speak: $(echo $sessions | wc -w) sessions spoken, every hash as recorded, the library equal"
exit $fail
