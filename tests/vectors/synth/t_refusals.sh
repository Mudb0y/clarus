#!/bin/sh
# t_refusals.sh BUILD_DIR -- clarus-synth validates frame files and CLI usage cleanly.
#
# Every case of cases.sh is run through clarus-synth in the specified mode and checked against its
# expected exit status (0 ok, 2 malformed or out-of-domain, 4 --check mismatch). Refused files
# must report their filename and write no output. Also tests CLI flag/path error statuses.
set -u
B=${1:?usage: t_refusals.sh BUILD_DIR}
E=$B/tools/clarus-synth
D=$B/tests/vectors/synth/refusals
[ -x "$E" ] || { echo "t_refusals: $E has not been built" >&2; exit 1; }
rm -rf "$D"
mkdir -p "$D"
. tests/vectors/synth/cases.sh

fail=0
n=0
complain() { echo "t_refusals: $*" >&2; fail=1; }

synth_cases "$D/cases" "$("$E" --gen 1 -n 0 | head -n 1)"
while read -r name mode want; do
    f=$D/cases/$name.frames
    o=$D/out
    rm -f "$o".*
    case $mode in
        play)  "$E" --raw32 "$o.raw" --emit "$o.emit" "$f" 2> "$o.err"; rc=$? ;;
        check) "$E" --check --raw32 "$o.raw" "$f" 2> "$o.err"; rc=$? ;;
        wave)  "$E" -o "$o.wav" "$f" 2> "$o.err"; rc=$? ;;
        split) "$E" -o "$o.wav" --split "$f" 2> "$o.err"; rc=$? ;;
        *)     complain "case $name has no mode"; continue ;;
    esac
    n=$((n + 1))
    if [ "$rc" -ne "$want" ]; then
        complain "$name ($mode): status $rc, expected $want: $(head -n 1 "$o.err")"
        continue
    fi
    if [ "$rc" -ne 0 ]; then
        grep -q "$name.frames" "$o.err" || complain "$name: refused without naming the file: $(head -n 1 "$o.err")"
        for x in raw emit wav 2.wav; do
            [ -e "$o.$x" ] && complain "$name: refused with status $rc, and $x was written all the same"
        done
    else
        case $mode in
            play)  [ -f "$o.raw" ] && [ -f "$o.emit" ] || complain "$name: played, and an output is missing" ;;
            check) [ -f "$o.raw" ] || complain "$name: checked, and the samples are missing" ;;
            *)     [ -f "$o.wav" ] || complain "$name: played, and the wave is missing" ;;
        esac
    fi
done < "$D/cases/cases.list"
[ "$n" -ge 200 ] || complain "only $n cases were run"

# ---- the command line ---------------------------------------------------------------------------
ok=$D/cases/ok-62.frames
status() {      # status WANT WHAT COMMAND...
    want=$1; what=$2; shift 2
    "$@" > "$D/cl.out" 2> "$D/cl.err"; rc=$?
    n=$((n + 1))
    [ "$rc" -eq "$want" ] || complain "$what: status $rc, expected $want: $(head -n 1 "$D/cl.err")"
}
status 2 "no output asked for"            "$E" "$ok"
status 2 "an option that does not exist"  "$E" --bogus --raw32 "$D/x.raw" "$ok"
status 2 "no frame file"                  "$E" --raw32 "$D/x.raw"
status 2 "two frame files"                "$E" --raw32 "$D/x.raw" "$ok" "$ok"
status 2 "an option without its value"    "$E" "$ok" --raw32
status 2 "--split without -o"             "$E" --split --raw32 "$D/x.raw" "$ok"
status 2 "--split to standard output"     "$E" --split -o - "$ok"
status 2 "two outputs to standard output" "$E" --raw32 - --emit - "$ok"
status 2 "-n without --gen"               "$E" -n 5 --raw32 "$D/x.raw" "$ok"
status 2 "--gen with an output"           "$E" --gen 1 --raw32 "$D/x.raw"
status 2 "--gen with a frame file"        "$E" --gen 1 "$ok"
status 2 "--gen without a seed"           "$E" --gen seed
status 2 "--gen with an unknown profile"  "$E" --gen 1:loud
status 2 "--gen with a bad count"         "$E" --gen 1 -n many
status 1 "a frame file that is not there" "$E" --raw32 "$D/x.raw" "$D/no-such-file"
status 1 "an output that cannot be made"  "$E" --raw32 "$D/no-such-directory/x.raw" "$ok"
status 1 "a wave that cannot be made"     "$E" -o "$D/no-such-directory/x.wav" "$ok"
status 1 "an emit that cannot be made"    "$E" --emit "$D/no-such-directory/x.tsv" "$ok"
status 0 "-h"                             "$E" -h
grep -q '^usage: clarus-synth' "$D/cl.out" || complain "-h did not print the usage on standard output"
status 0 "--help among other things"      "$E" --raw32 "$D/x.raw" --help "$ok"
status 0 "options after the file"         "$E" "$ok" --raw32 "$D/after.raw" -v
status 0 "--name=value and -oFILE"        "$E" --raw32="$D/eq.raw" --emit="$D/eq.tsv" -o"$D/eq.wav" --output="$D/eq2.wav" -- "$ok"
cmp -s "$D/after.raw" "$D/eq.raw" || complain "the two spellings of an option gave different samples"
[ -s "$D/eq2.wav" ] || complain "--output=FILE wrote nothing"

if [ $fail -eq 0 ]; then
    echo "t_refusals: $n cases passed"
fi
exit $fail
