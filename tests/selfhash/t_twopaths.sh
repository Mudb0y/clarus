#!/bin/sh
# t_twopaths.sh BUILD_DIR -- verify every session of tests/corpus produces byte-identical PCM
# samples and events via both the public library driver (`clarus-events`) and the standalone stage
# driver (`clarus-stage --session FILE -o EVENTS -w WAVE`). Any differing session fails and displays the
# first mismatched line.
#
# On a 64-bit Apple host the library sends no phoneme records and no named marks (base/low32.h:
# nothing below 4 GiB there), while the stage driver, which lends no memory, writes them: there
# the library's events are held to the driver's with those lines taken out, and must hold none.
B=${1:?usage: t_twopaths.sh BUILD_DIR}
nolow=
[ "$(uname -s)" = Darwin ] && nolow=1
lib=$B/clarus-events
drv=$B/tools/clarus-stage
if [ ! -x "$lib" ]; then
    echo "t_twopaths: clarus-events is not implemented yet"
    exit 77
fi
if ! "$lib" -h 2>&1 | grep -q -- '--session'; then
    echo "t_twopaths: clarus-events --session is not implemented yet"
    exit 77
fi
if ! "$drv" --help 2>&1 | grep -q -- '--session'; then
    echo "t_twopaths: the free run of clarus-stage is not implemented yet"
    exit 77
fi
tmp=$(mktemp -d "${TMPDIR:-/tmp}/clarus-twopaths.XXXXXX") || exit 1
trap 'rm -rf "$tmp"' EXIT
fail=0
n=0
skipped=0
for f in tests/corpus/*.cls; do
    [ -f "$f" ] || continue
    name=${f##*/}
    "$lib" --session "$f" -o "$tmp/a.ev" -w "$tmp/a.wav" 2> "$tmp/err"
    rc=$?
    [ $rc -eq 77 ] && { echo "t_twopaths: $name: skipped ($(head -n 1 "$tmp/err"))"; skipped=$((skipped + 1)); continue; }
    [ $rc -eq 0 ] || { echo "t_twopaths: $name: clarus-events failed (status $rc)" >&2; fail=1; continue; }
    "$drv" --session "$f" -o "$tmp/b.ev" -w "$tmp/b.wav" 2> "$tmp/err"
    rc=$?
    if [ $rc -eq 77 ]; then       # the driver does not do this item yet (ssml): not a difference
        echo "t_twopaths: $name: skipped by clarus-stage ($(head -n 1 "$tmp/err"))"
        skipped=$((skipped + 1))
        continue
    fi
    [ $rc -eq 0 ] || { echo "t_twopaths: $name: clarus-stage failed: $(head -n 1 "$tmp/err")" >&2; fail=1; continue; }
    n=$((n + 1))
    for w in "$tmp"/a*.wav; do      # utterance k > 1 is a.k.wav
        o=$tmp/b${w#"$tmp"/a}
        cmp -s "$w" "$o" || { echo "t_twopaths: $name: the samples differ (${w##*/})" >&2; fail=1; }
    done
    rm -f "$tmp"/a*.wav "$tmp"/b*.wav
    if [ -n "$nolow" ]; then
        awk -F'\t' '$2 != "phoneme" && $2 != "string" && $2 != "audio"' "$tmp/b.ev" > "$tmp/b.nolow"
        mv "$tmp/b.nolow" "$tmp/b.ev"
    fi
    if ! cmp -s "$tmp/a.ev" "$tmp/b.ev"; then
        echo "t_twopaths: $name: the events differ; first line:" >&2
        diff "$tmp/a.ev" "$tmp/b.ev" | head -n 4 >&2
        fail=1
    fi
done
if [ $n -eq 0 ]; then echo "t_twopaths: no session could run"; exit 77; fi
[ $fail -eq 0 ] && echo "t_twopaths: $n sessions, identical through both paths ($skipped skipped)"
exit $fail
