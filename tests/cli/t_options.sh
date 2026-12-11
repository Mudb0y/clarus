#!/bin/sh
# Validate CLI option parsing, help text, and exit status 2 on invalid arguments.
. "$(dirname "$0")/lib.sh"

"$CLARUS" -h > "$T/h" 2>&1 || fail "-h did not exit 0"
for o in -o -f -v -s -p -P -V -R -C -A -r -L -l -h; do
    grep -q -- "^  $o " "$T/h" || fail "-h does not describe $o"
done
"$EVE" -h > "$T/he" 2>&1 || fail "clarus-events -h did not exit 0"
grep -q -- '-G' "$T/he" || fail "clarus-events -h does not describe -G"

expect_status 2 "$CLARUS" -Q hello
expect_status 2 "$CLARUS" -s
expect_status 2 "$CLARUS" -s fast hello
expect_status 2 "$CLARUS" -s -5 hello
expect_status 2 "$CLARUS" -v 0 hello
expect_status 2 "$CLARUS" -v 9 hello
expect_status 2 "$CLARUS" -R 1.5 hello
expect_status 2 "$CLARUS" -C 3 hello
expect_status 2 "$CLARUS" -C x hello
expect_status 2 "$CLARUS" -L nowhere hello
expect_status 2 "$CLARUS" -o
expect_status 2 "$EVE" -Q hello
expect_status 2 "$EVE" -i x
expect_status 2 "$EVE" -G -w "$T/w.wav" hello
expect_status 2 "$EVE" -G -R 2 hello

# -L list: tab separated, tag, number, constant, name, in the library's order, the first first
"$CLARUS" -L list > "$T/l" || fail "-L list did not exit 0"
[ -s "$T/l" ] || fail "-L list printed nothing"
awk -F'\t' 'NF != 4 || $2 !~ /^0x[0-9a-f]{8}$/ { exit 1 }' "$T/l" || fail "-L list: a line is not tag, number, constant, name"
"$EVE" -L list | cmp -s - "$T/l" || fail "clarus-events -L list differs from clarus's"
head -n 1 "$T/l" | grep -q '^enus	0x00010000	eciGeneralAmericanEnglish	' || fail "-L list does not begin with US English"

# an option stands anywhere among the words, and -- ends them: a word that begins with a dash
# is text then, which the engine refuses only if the engine does
expect_status 2 "$CLARUS" hello -Q world
"$EVE" -L enus -G -C 1 "Look at him button." | grep -q '\[\.1bH\.0tXn\]' || fail "-C 1 did not suppress ?N"
"$EVE" -L enus -G -C 1 "Look at him button." | grep -q '\[\.0hXm\]' || fail "-C 1 did not preserve /h/"
"$EVE" -L enus -G -C 2 "quality water" | grep -q '\[\.1wc\.0tR\]' || fail "-C 2 did not suppress internal flap"
echo ok
