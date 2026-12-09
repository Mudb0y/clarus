#!/bin/sh
# clarus-events --session: verify multi-utterance session playback produces one combined events file
# and one WAV per utterance with per-utterance resetting offsets and numbered end markers.
. "$(dirname "$0")/lib.sh"
need_engine

"$EVE" -h 2>&1 | grep -q -- '--session' || fail "clarus-events -h does not describe --session"
S=$T/s.cls
printf 'lang enus\ntext One two.\nthen\ntext Three four.\nthen\n' > "$S"
"$EVE" --session "$S" -o "$T/e.txt" -w "$T/w.wav" || fail "a session of two utterances"
[ "$(grep -c '	end	' "$T/e.txt")" = 2 ] || fail "two utterances do not give two end lines"
grep '	end	' "$T/e.txt" | cut -f3 | tr '\n' ' ' | grep -q '^1 2 $' || fail "the end lines are not numbered 1, 2"
[ -s "$T/w.wav" ] && [ -s "$T/w.2.wav" ] || fail "the second utterance's wave is not w.2.wav"
[ ! -e "$T/w.3.wav" ] || fail "a third wave from two utterances"
# the first utterance alone is what clarus makes of the same text
"$CLARUS" -o "$T/v.wav" "One two." || fail "clarus"
cmp "$T/w.wav" "$T/v.wav" || fail "the first utterance of a session is not clarus's wave"
# offsets restart at nought: the first line of the second utterance is not past the first's end
first_end=$(grep '	end	' "$T/e.txt" | head -n 1 | cut -f1)
second=$(awk -F'\t' -v e="$first_end" '$2 == "end" { n++ } n == 1 && $2 != "end" { print $1; exit }' "$T/e.txt")
[ "${second:-0}" -le "$(grep '	end	' "$T/e.txt" | tail -n 1 | cut -f1)" ] || fail "offsets of the second utterance do not restart"

# a session with one-shot settings before synthesis and a reset between utterances
printf 'lang enus\nreal-world\nvparam speed 200\ntext One two.\nthen\nreset\ntext One two.\nthen\n' > "$S"
"$EVE" --session "$S" -w "$T/r.wav" > "$T/r.txt" || fail "a session with a reset"
cmp -s "$T/r.wav" "$T/r.2.wav" && fail "a reset kept the settings made once (real-world, speed 200)"
# stop and reset stand only where the instance is idle: texts are added and not committed
printf 'lang enus\ntext One two.\nstop\ntext Three.\nthen\n' > "$S"
expect_status 2 "$EVE" --session "$S" -o "$T/x.txt"

# status: 77 for a language the build lacks, 2 for text beside a session, 1 for a file that is not there
printf 'lang jajp\ntext x\nthen\n' > "$S"
"$EVE" -L list | grep -q '^jajp' || expect_status 77 "$EVE" --session "$S" -o "$T/x.txt"
expect_status 2 "$EVE" --session "$S" -G
expect_status 2 "$EVE" --session "$S" hello
expect_status 1 "$EVE" --session "$T/none.cls"
