#!/bin/sh
# t_selfhash.sh BUILD_DIR [--record] -- verify recorded output hashes (`tests/selfhash/<session>.tsv`)
# for every session in tests/corpus.
#
# Runs each session through `BUILD_DIR/clarus-events --session FILE -o EVENTS -w WAVE` (the ECI
# layer's driver, in a build made with ECI=1), or else through the standalone stage driver
# `BUILD_DIR/tools/clarus-stage --session`, which t_twopaths.sh holds to the same output; hashing PCM
# payload bytes (after the 44-byte header) and formatted event lines. A mismatch fails and identifies
# the session and stream (`--record` regenerates `.tsv` files after intentional output changes).
# Missing `.tsv` files fail so no corpus session goes uncovered.
#
# Languages unavailable in a partial build (exiting 77) are skipped rather than recorded, as are
# sessions the stage driver does not play (SSML) when it is the driver.
B=${1:?usage: t_selfhash.sh BUILD_DIR [--record]}
mode=${2:-check}
ev=$B/clarus-events
[ -x "$ev" ] || ev=$B/tools/clarus-stage
if ! "$ev" --help 2>&1 | grep -q -- '--session'; then
    echo "t_selfhash: ${ev##*/} --session is not implemented yet"
    exit 77
fi
tmp=$(mktemp -d "${TMPDIR:-/tmp}/clarus-selfhash.XXXXXX") || exit 1
trap 'rm -rf "$tmp"' EXIT
fail=0
n=0
skipped=0
for f in tests/corpus/*.cls; do
    [ -f "$f" ] || continue
    name=${f##*/}; name=${name%.cls}
    "$ev" --session "$f" -o "$tmp/ev" -w "$tmp/wav" 2> "$tmp/err"
    rc=$?
    if [ $rc -eq 77 ]; then       # a language this build lacks: that session waits, the others run
        echo "t_selfhash: $name: skipped ($(head -n 1 "$tmp/err"))"
        skipped=$((skipped + 1))
        continue
    fi
    if [ $rc -ne 0 ]; then
        echo "t_selfhash: $name: ${ev##*/} failed (status $rc): $(head -n 1 "$tmp/err")" >&2
        fail=1
        continue
    fi
    n=$((n + 1))
    wave=$(tail -c +45 "$tmp/wav" | sha256sum | cut -d' ' -f1)
    events=$(sha256sum < "$tmp/ev" | cut -d' ' -f1)
    rec=tests/selfhash/$name.tsv
    if [ "$mode" = --record ]; then
        {
            echo "#: clarus-data 1"
            echo "#: kind selfhash"
            echo "#: lang -"
            echo "#: origin own-output"
            echo "#: source clarus-events --session tests/corpus/$name.cls"
            printf 'wave\t%s\nevents\t%s\n' "$wave" "$events"
        } > "$rec"
        continue
    fi
    if [ ! -f "$rec" ]; then
        echo "t_selfhash: $name: not recorded (t_selfhash.sh BUILD --record writes it)" >&2
        fail=1
        continue
    fi
    for level in wave events; do
        want=$(awk -F'\t' -v l=$level '$1 == l { print $2 }' "$rec")
        got=$wave; [ $level = events ] && got=$events
        if [ "$want" != "$got" ]; then
            echo "t_selfhash: $name: the $level hash moved ($want -> $got): a number of tests/baselines may be stale; re-record in the commit that explains why" >&2
            fail=1
        fi
    done
done
if [ $n -eq 0 ]; then echo "t_selfhash: no session could run"; exit 77; fi
[ $fail -eq 0 ] && echo "t_selfhash: $n sessions, every hash as recorded ($skipped skipped)"
exit $fail
