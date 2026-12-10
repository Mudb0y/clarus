#!/bin/sh
# clarus-events: validate event line fields, monotonic offsets up to utterance end, and audio match
# against clarus.
. "$(dirname "$0")/lib.sh"
need_engine

parse() {       # parse FILE: every line is one of the kinds, with its fields, offsets never fall
    awk -F'\t' '
    $1 !~ /^[0-9]+$/ { print "line " NR ": offset " $1; bad = 1 }
    $1 + 0 < last { print "line " NR ": offset goes back"; bad = 1 }
    { last = $1 + 0 }
    $2 == "phoneme"  && (NF != 12 || $4 !~ /^0x[0-9a-f]{8}$/) { print "line " NR ": phoneme"; bad = 1 }
    $2 == "index"    && (NF != 3 || $3 !~ /^-?[0-9]+$/)       { print "line " NR ": index"; bad = 1 }
    ($2 == "string" || $2 == "audio" || $2 == "phonemes") && NF != 3 { print "line " NR ": " $2; bad = 1 }
    $2 == "waveform" && (NF != 3 || $3 !~ /^[0-9]+$/)         { print "line " NR ": waveform"; bad = 1 }
    $2 == "end" { ends++; total = $1; if (NF != 4 || $3 != 1 || $4 !~ /^[0-9]+$/) { print "line " NR ": end"; bad = 1 } }
    $2 !~ /^(phoneme|index|string|audio|phonemes|waveform|word|message|end)$/ { print "line " NR ": kind " $2; bad = 1 }
    END { if (ends != 1) { print "end lines: " ends; bad = 1 } exit bad }' "$1" || fail "$1 does not parse"
    [ "$(tail -n 1 "$1" | cut -f2)" = end ] || fail "$1: end is not the last line"
}

"$EVE" -w "$T/e.wav" "Hello there world." > "$T/e.txt" || fail "clarus-events"
parse "$T/e.txt"
"$CLARUS" -o "$T/v.wav" "Hello there world."; cmp "$T/e.wav" "$T/v.wav" || fail "the wave of clarus-events is not clarus's"
total=$(tail -n 1 "$T/e.txt" | cut -f1)
[ "$total" = "$(wav_samples "$T/v.wav")" ] || fail "end offset $total is not the wave's $(wav_samples "$T/v.wav") samples"
if no_low32; then
    grep -q '	phoneme	' "$T/e.txt" && fail "a phoneme line where no record can be lent"
else
    grep -q '	phoneme	' "$T/e.txt" || fail "no phoneme line for a sentence"
fi
[ "$(tail -n 1 "$T/e.txt" | cut -f4)" = 11025 ] || fail "end does not carry the rate"

# -N: no phoneme lines, the same wave
"$EVE" -N "Hello there world." > "$T/n.txt"; parse "$T/n.txt"
grep -q '	phoneme	' "$T/n.txt" && fail "-N left phoneme lines in"
[ "$(tail -n 1 "$T/n.txt")" = "$(tail -n 1 "$T/e.txt")" ] || fail "-N changed the length"

# index marks: where they stand in the text and in the order of the options
"$EVE" -N -i 1 -t "Hello " -i 2 -t "there world." -i 3 > "$T/i.txt"; parse "$T/i.txt"
[ "$(grep '	index	' "$T/i.txt" | cut -f3 | tr '\n' ' ')" = "1 2 3 " ] || fail "index marks out of order"
[ "$(grep '	index	3' "$T/i.txt" | cut -f1)" = "$(tail -n 1 "$T/i.txt" | cut -f1)" ] || fail "the last index is not at the end"
first=$(grep '	index	1' "$T/i.txt" | cut -f1); second=$(grep '	index	2' "$T/i.txt" | cut -f1)
[ "$first" -lt "$second" ] || fail "index 1 is not before index 2"
"$EVE" -N -i -5 hello > "$T/neg.txt" 2>/dev/null && fail "a negative index was accepted by the command line"

# named marks, and -A
"$EVE" -A -N -t 'one `ui"mark" two `aud"sound" three' > "$T/m.txt"; parse "$T/m.txt"
if no_low32; then
    grep -E -q '	(string|audio)	' "$T/m.txt" && fail "a named mark where no name can be lent"
else
    grep -q '	string	mark$' "$T/m.txt" || fail "no string mark"
    grep -q '	audio	sound$' "$T/m.txt" || fail "no audio mark"
fi

# --waveform: the buffers, which add up to the end
"$EVE" --waveform -N "Hello there world." > "$T/wf.txt"; parse "$T/wf.txt"
sum=$(grep '	waveform	' "$T/wf.txt" | cut -f3 | paste -sd+ - | bc 2>/dev/null || true)
[ -z "$sum" ] || [ "$sum" = "$(tail -n 1 "$T/wf.txt" | cut -f1)" ] || fail "waveform buffers sum to $sum"

# -G: the phonemes as text, no samples
"$EVE" -G "Hello there world." > "$T/g.txt"; parse "$T/g.txt"
grep -q '	phonemes	' "$T/g.txt" || fail "-G reported no phonemes"
[ "$(tail -n 1 "$T/g.txt" | cut -f1)" = 0 ] || fail "-G made samples"

# -o: the lines in a file, nothing on standard output
"$EVE" -o "$T/o.txt" "Hello there world." > "$T/o.out"; [ ! -s "$T/o.out" ] || fail "-o left output on stdout"
cmp "$T/o.txt" "$T/e.txt" || fail "-o differs from standard output"

# a text field is escaped: no tab or control byte inside one
"$EVE" -A -N -t 'a `ui"x'"$(printf '\t')"'y" b' > "$T/esc.txt"; parse "$T/esc.txt"
echo ok
