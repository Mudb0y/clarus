#!/bin/sh
# clarus speaks: where the text comes from, where the wave goes, and what each setting does to it.
# The settings are checked by what they change in the output.
. "$(dirname "$0")/lib.sh"
need_engine

# the header, and the same wave from every way of giving the text and taking the wave
"$CLARUS" -o "$T/a.wav" "Hello there world." || fail "clarus -o failed"
wav_ok "$T/a.wav"
[ "$(wav_rate "$T/a.wav")" = 11025 ] || fail "default rate is not 11025"
[ "$(wav_samples "$T/a.wav")" -gt 0 ] || fail "no samples for a sentence"
"$CLARUS" Hello there world. > "$T/b.wav" || fail "words, wave to a pipe"
cmp "$T/a.wav" "$T/b.wav" || fail "words joined by single spaces differ from the one argument"
"$CLARUS" -o - "Hello there world." | cmp - "$T/a.wav" || fail "-o - differs from -o FILE"
printf 'Hello there world.' > "$T/in.txt"
"$CLARUS" -f "$T/in.txt" -o "$T/c.wav" || fail "-f"
cmp "$T/a.wav" "$T/c.wav" || fail "-f differs"
"$CLARUS" -f - -o "$T/d.wav" < "$T/in.txt" || fail "-f -"
cmp "$T/a.wav" "$T/d.wav" || fail "-f - differs"
"$CLARUS" -o "$T/e.wav" < "$T/in.txt" || fail "text on standard input"
cmp "$T/a.wav" "$T/e.wav" || fail "standard input differs"
"$CLARUS" -o "$T/f.wav" -- "Hello there world." || fail "--"
cmp "$T/a.wav" "$T/f.wav" || fail "-- differs"
"$CLARUS" Hello -o "$T/g.wav" there world. || fail "option among the words"
cmp "$T/a.wav" "$T/g.wav" || fail "an option among the words changed the text"
expect_status 1 "$CLARUS" -f "$T/none.txt" -o "$T/h.wav"
: > "$T/empty"
"$CLARUS" -f "$T/empty" -o "$T/i.wav" || fail "empty text is not an error"
wav_ok "$T/i.wav"
# a text with nothing to say is not an error
"$CLARUS" -o "$T/k.wav" -- "." || fail "a text with nothing to say is an error"
# text that is not UTF-8 is read as Windows-1252
printf 'caf\351' > "$T/latin.txt"
printf 'caf\303\251' > "$T/utf8.txt"
"$CLARUS" -f "$T/latin.txt" -o "$T/l1.wav" || fail "Windows-1252 text"
"$CLARUS" -f "$T/utf8.txt" -o "$T/l2.wav" || fail "UTF-8 text"
cmp "$T/l1.wav" "$T/l2.wav" || fail "Windows-1252 text does not read as its UTF-8"

# every setting changes the wave: the same text under the setting and without it.
differs() {      # differs NAME OPTION...: the wave under the options is not the default one
    name=$1; shift
    "$CLARUS" "$@" -o "$T/x.wav" "Hello there world." || fail "$name: exit status"
    wav_ok "$T/x.wav"
    cmp -s "$T/a.wav" "$T/x.wav" && fail "$name changed nothing"
    return 0
}
differs "-v 2" -v 2
differs "-v 8" -v 8
differs "-v adult-female-1" -v adult-female-1
differs "-s 10" -s 10
differs "-s 200" -s 200
differs "-p 5" -p 5
differs "-P 5" -P 5
differs "-V 10" -V 10
# speed moves the length, and the right way
"$CLARUS" -s 10 -o "$T/slow.wav" "Hello there world."
"$CLARUS" -s 200 -o "$T/fast.wav" "Hello there world."
[ "$(wav_samples "$T/slow.wav")" -gt "$(wav_samples "$T/fast.wav")" ] || fail "slow speech is not longer than fast"

# the rate, in hertz, in the header
"$CLARUS" -R 22050 -o "$T/r22.wav" "Hello there world."; wav_ok "$T/r22.wav"
[ "$(wav_rate "$T/r22.wav")" = 22050 ] || fail "-R 22050 is not 22050 Hz in the header"
"$CLARUS" -R 8000 -o "$T/r8.wav" "Hello there world."
[ "$(wav_rate "$T/r8.wav")" = 8000 ] || fail "-R 8000 is not 8000 Hz in the header"
[ "$(wav_samples "$T/r22.wav")" -gt "$(wav_samples "$T/a.wav")" ] || fail "22050 Hz has no more samples than 11025"
# -W adds the high band above 11025 Hz (tests/vectors/engine/t_session.sh holds its samples to the
# driver's); at 11025 Hz there is no band to add
"$CLARUS" -R 44100 -o "$T/r44.wav" "Hello there world."; wav_ok "$T/r44.wav"
"$CLARUS" -R 44100 -W -o "$T/r44w.wav" "Hello there world."; wav_ok "$T/r44w.wav"
[ "$(wav_rate "$T/r44w.wav")" = 44100 ] || fail "-R 44100 -W is not 44100 Hz in the header"
cmp -s "$T/r44.wav" "$T/r44w.wav" && fail "-W changed nothing at 44100 Hz"
"$CLARUS" -W -o "$T/w11.wav" "Hello there world."
cmp -s "$T/a.wav" "$T/w11.wav" || fail "-W changed the samples at 11025 Hz"

# -S: an SSML document
"$CLARUS" -S -o "$T/ssml.wav" '<speak>Hello there world.</speak>' || fail "-S"
cmp "$T/a.wav" "$T/ssml.wav" || fail "an SSML document of the plain text differs from it"

# -e: the events, the last the end, whose offset is the wave's length
"$CLARUS" -e "$T/ev.txt" -A -o "$T/ev.wav" 'one `ui"mark" two' || fail "-e"
grep -q '	mark	mark$' "$T/ev.txt" || fail "-e: no named mark"
grep -q '	phoneme	' "$T/ev.txt" || fail "-e: no phoneme"
[ "$(tail -n 1 "$T/ev.txt" | cut -f2,3)" = "end	11025" ] || fail "-e: the last line is not the end"
[ "$(tail -n 1 "$T/ev.txt" | cut -f1)" = "$(wav_samples "$T/ev.wav")" ] || fail "-e: the end is not at the wave's length"

# -A: annotations are obeyed (and so not spoken) or spoken as they stand
"$CLARUS" -o "$T/plain.wav" 'one `ui"mark" two'
"$CLARUS" -A -o "$T/annot.wav" 'one `ui"mark" two'
[ "$(wav_samples "$T/plain.wav")" -gt "$(wav_samples "$T/annot.wav")" ] || fail "-A: the annotation was not taken out of the speech"

# -L: the first language of the library is the default; a regional tag finds its language
first=$("$CLARUS" -L list | head -n 1 | cut -f1)
"$CLARUS" -L "$first" -o "$T/l1.wav" "Hello there world."
cmp "$T/a.wav" "$T/l1.wav" || fail "-L $first differs from the default"
"$CLARUS" -L en_US.UTF-8 -o "$T/l2.wav" "Hello there world."
cmp "$T/a.wav" "$T/l2.wav" || fail "-L en_US.UTF-8 differs"
"$CLARUS" -L en-CA -o "$T/l3.wav" "Hello there world."
cmp "$T/a.wav" "$T/l3.wav" || fail "-L en-CA is not US English"

# -l: eight voices, each with an id, a name and the eight numbers
"$CLARUS" -l > "$T/voices" || fail "-l"
[ "$(wc -l < "$T/voices")" = 9 ] || fail "-l does not print a header and eight voices"
awk -F'\t' 'NR > 1 && (NF != 11 || $1 != NR - 1 || $2 !~ /^[a-z0-9-]+$/ || $3 == "") { exit 1 }' "$T/voices" ||
    fail "-l: a line is not voice, id, name, eight numbers"
echo ok
