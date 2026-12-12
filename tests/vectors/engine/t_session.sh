#!/bin/sh
# t_session.sh BUILD_DIR -- `clarus-stage` plays a full session using synthetic pronunciation
# annotations, verifying parity with the public `clarus` CLI:
#
#   - settings made once give the samples the clarus command (libclarus) gives for them;
#   - setting voice parameters in both engine and real-world units produces identical samples;
#   - session files and equivalent CLI options produce identical samples and event lines;
#   - 200 wpm maps to engine speed 58, sample for sample;
#   - defaults match fresh instance initial settings;
#   - reset + reapplying settings matches a fresh instance byte for byte;
#   - absolute speed annotations persist across utterances and stop, reset on preset copy, and
#     respond to setting the getter's speed via `vset`;
#   - `vset` between chunks changes only the second utterance;
#   - dictionaries and index marks are handled cleanly.
set -u
B=${1:?usage: t_session.sh BUILD_DIR}
stage=$B/tools/clarus-stage
if [ ! -x "$stage" ] || [ ! -x "$B/clarus" ]; then
    echo "t_session: clarus-stage or clarus in this build is not implemented yet"
    exit 77
fi
tmp=$(mktemp -d "${TMPDIR:-/tmp}/clarus-session.XXXXXX") || exit 1
trap 'rm -rf "$tmp"' EXIT
fail=0
A='`[.1hE.0lo] `[.1Der], `[.2mi.1stR] `[.1tAt.0R].'
P='`[.1tIb] `[.1gHn].'
F='`vs150 `[.1tIb] `[.1gHn].'

bad() { echo "t_session: $*" >&2; fail=1; }

# run NAME ARGS...: clarus-stage free, its waves NAME.wav, NAME.2.wav ... and lines NAME.ev
run() {
    n=$1; shift
    "$stage" -L enus -o "$tmp/$n.ev" -w "$tmp/$n.wav" "$@" 2> "$tmp/err" || {
        if grep -q "NOSYS" "$tmp/err"; then
            echo "t_session: a module on US English's path is not implemented yet"
            exit 77
        fi
        bad "$n: clarus-stage failed: $(head -n 1 "$tmp/err")"
    }
}
pcm() { tail -c +45 "$tmp/$1" | sha256sum | cut -d' ' -f1; }
len() { echo $(( $(wc -c < "$tmp/$1") - 44 )); }
same() { [ "$(pcm "$1")" = "$(pcm "$2")" ] || bad "$3: $1 and $2 differ"; }
differ() { [ "$(pcm "$1")" != "$(pcm "$2")" ] || bad "$3: $1 and $2 are the same"; }

run plain -A -- "$A"
[ "$(len plain.wav)" -gt 0 ] || bad "nothing was spoken"

# the settings made once, against the library: the driver's options (ECI's rate codes), then the
# same settings as the clarus command takes them (rates in hertz)
for pair in "-v 3|-v 3" "-s 70|-s 70" "-v 2 -s 120 -p 30 -P 70|-v 2 -s 120 -p 30 -P 70" \
            "-V 60 -R 2|-V 60 -R 22050" "-R 0|-R 8000" "-R 5 -W|-R 44100 -W"; do
    o=${pair%%|*}; c=${pair#*|}
    k=$(echo "$o" | tr -c 'a-zA-Z0-9\n' _)
    # shellcheck disable=SC2086
    run "f$k" -A $o -- "$A"
    # shellcheck disable=SC2086
    "$B/clarus" -L en-US -A $c -o "$tmp/l$k.wav" -- "$A" 2> "$tmp/err" || bad "clarus $c: $(head -n 1 "$tmp/err")"
    cmp -s "$tmp/f$k.wav" "$tmp/l$k.wav" || bad "$o: the library's samples are not the driver's"
done
differ plain.wav f_v_3.wav "voice 3"

# real-world units: 200 words a minute is speed 58
run wpm -A -r -s 200 -- "$P"
run s58 -A -s 58 -- "$P"
same wpm.wav s58.wav "-r -s 200 against -s 58"
run vwpm -A -r -t "$P" --vset speed=200 -t "$P"
run v58 -A -t "$P" --vset speed=58 -t "$P"
same vwpm.wav v58.wav "--vset speed=200 with -r against speed=58"

# a session file and the same session as options
cat > "$tmp/s.cls" <<EOF
lang enus
annotations
voice 2
vparam speed 80
text $A
index 7
set pause-mode 0
vset pitch-baseline 40
text $P
then
copy-voice 4
text $P
index 8
then
EOF
"$stage" --session "$tmp/s.cls" -o "$tmp/file.ev" -w "$tmp/file.wav" 2> "$tmp/err" || bad "session file: $(head -n 1 "$tmp/err")"
run opts -A -v 2 -s 80 -t "$A" -i 7 -S pause-mode=0 --vset pitch-baseline=40 -t "$P" -n --copy-voice 4 -t "$P" -i 8
same file.wav opts.wav "the session file against its options, utterance 1"
same file.2.wav opts.2.wav "the session file against its options, utterance 2"
cmp -s "$tmp/file.ev" "$tmp/opts.ev" || bad "the session file against its options: the lines differ"
[ "$(grep -c "index" "$tmp/file.ev")" -eq 2 ] || bad "the session file: two marks expected"

# a default is what the instance starts with
run d -D sample-rate=2 -D pause-mode=0 -A -- "$A"
run s -A -S rate=2 -S pause-mode=0 -t "$A"
same d.wav s.wav "-D sample-rate=2 against -S rate=2"
[ "$(len d.wav)" -gt "$(len plain.wav)" ] || bad "a default rate of 22,050 Hz was not taken"

# a reset, then the settings again: a new instance's first utterance
run r -A -v 3 -t "$A" -n --reset -S annotations=1 --copy-voice 3 -t "$A"
same r.wav r.2.wav "a reset and the settings again"
run rn -A -v 3 -t "$A" -n -t "$A"
differ rn.wav rn.2.wav "a second utterance"

# an absolute annotation outlives its utterance and a stop; a copy of preset 1 ends it; and a vset
# to the speed the getter showed before it takes effect
run drift -A -t "$P" -n -t "$F" -n -t "$P" -n --stop -t "$P" -n --copy-voice 1 -t "$P" -n -t "$F" --vset speed=50 -t "$P"
[ "$(len drift.3.wav)" -lt "$(len drift.wav)" ] || bad "the annotation did not outlive its utterance"
[ "$(len drift.4.wav)" -eq "$(len drift.3.wav)" ] || bad "a stop undid a mirrored annotation"
[ "$(len drift.5.wav)" -eq "$(len drift.wav)" ] || bad "a copy of preset 1 did not restore the voice"
run nodrift -A -t "$P" -n -t "$P" -n -t "$P" -n -t "$P" -n -t "$P" -n -t "$P" -t "$P"
run nodriftf -A -t "$P" -n -t "$P" -n -t "$P" -n -t "$P" -n -t "$P" -n -t "$F" -t "$P"
[ "$(len drift.6.wav)" -gt "$(len nodriftf.6.wav)" ] || bad "a vset to the speed shown before an absolute annotation was not sent"

# a vset between two pieces: the first piece as it was
run v1 -A -t "$A" -t "$P"
run v2 -A -t "$A" --vset speed=150 -t "$P"
[ "$(len v2.wav)" -lt "$(len v1.wav)" ] || bad "--vset speed=150 between pieces changed nothing"

# a dictionary entry and a mark are taken
run dict -A --dict-entry main=hello=goodbye -t "$A" -i 3
grep -q "index" "$tmp/dict.ev" || bad "the mark after a dictionary entry was not reported"

[ $fail -eq 0 ] || exit 1
echo "t_session: the settings made once give the library's samples; the sequenced items hold"
