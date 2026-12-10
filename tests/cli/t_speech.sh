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
# a text with nothing to say is not an error (src/eci/api.c).
"$CLARUS" -o "$T/k.wav" -- "." || fail "a text with nothing to say is an error"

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
differs "-s 10" -s 10
differs "-s 200" -s 200
differs "-p 5" -p 5
differs "-P 5" -P 5
differs "-V 10" -V 10
# speed moves the length, and the right way
"$CLARUS" -s 10 -o "$T/slow.wav" "Hello there world."
"$CLARUS" -s 200 -o "$T/fast.wav" "Hello there world."
[ "$(wav_samples "$T/slow.wav")" -gt "$(wav_samples "$T/fast.wav")" ] || fail "slow speech is not longer than fast"

# the rate: an index and the same rate in hertz agree; the header carries hertz
"$CLARUS" -R 2 -o "$T/r2.wav" "Hello there world."; wav_ok "$T/r2.wav"
[ "$(wav_rate "$T/r2.wav")" = 22050 ] || fail "-R 2 is not 22050 Hz in the header"
"$CLARUS" -R 22050 -o "$T/r22.wav" "Hello there world."
cmp "$T/r2.wav" "$T/r22.wav" || fail "-R 2 and -R 22050 differ"
"$CLARUS" -R 0 -o "$T/r0.wav" "Hello there world."
[ "$(wav_rate "$T/r0.wav")" = 8000 ] || fail "-R 0 is not 8000 Hz in the header"
expect_status 1 "$CLARUS" -R 7 -o "$T/r7.wav" hello

# -r: real-world units. 300 is no speed in the engine's own units and is one in words a minute
expect_status 1 "$CLARUS" -s 300 -o "$T/x.wav" hello
expect_status 0 "$CLARUS" -r -s 300 -o "$T/x.wav" hello
wav_ok "$T/x.wav"

# -A: annotations are obeyed (and so not spoken) or spoken as they stand
"$CLARUS" -o "$T/plain.wav" 'one `ui"mark" two'
"$CLARUS" -A -o "$T/annot.wav" 'one `ui"mark" two'
[ "$(wav_samples "$T/plain.wav")" -gt "$(wav_samples "$T/annot.wav")" ] || fail "-A: the annotation was not taken out of the speech"

# -L: the first language of the library by tag, by number and by name is the default
first=$("$CLARUS" -L list | head -n 1 | cut -f1)
"$CLARUS" -L "$first" -o "$T/l1.wav" "Hello there world."
cmp "$T/a.wav" "$T/l1.wav" || fail "-L $first differs from the default"
num=$("$CLARUS" -L list | head -n 1 | cut -f2)
"$CLARUS" -L "$num" -o "$T/l2.wav" "Hello there world."
cmp "$T/a.wav" "$T/l2.wav" || fail "-L by number differs"
expect_status 1 "$CLARUS" -L 0x00ff0000 -o "$T/x.wav" hello

# -l: eight presets, each with a name and the eight numbers
"$CLARUS" -l > "$T/voices" || fail "-l"
[ "$(wc -l < "$T/voices")" -eq 9 ] || fail "-l does not print a header and eight voices"
awk -F'\t' 'NR > 1 && (NF != 10 || $1 != NR - 1 || $2 == "") { exit 1 }' "$T/voices" || fail "-l: a line is not voice, name, eight numbers"
echo ok
