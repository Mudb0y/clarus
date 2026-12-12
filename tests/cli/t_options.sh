#!/bin/sh
# Validate CLI option parsing, help text, and exit status 2 on invalid arguments.
. "$(dirname "$0")/lib.sh"

"$CLARUS" -h > "$T/h" 2>&1 || fail "-h did not exit 0"
for o in -o -f -L -v -s -p -P -V -R -W -C -A -S -e -t -l -h; do
    grep -q -- "^  $o " "$T/h" || fail "-h does not describe $o"
done
"$CLARUS" --version | grep -q '^clarus [0-9]*\.[0-9]*\.[0-9]*$' || fail "--version"

expect_status 2 "$CLARUS" -Q hello
expect_status 2 "$CLARUS" -s
expect_status 2 "$CLARUS" -s fast hello
expect_status 2 "$CLARUS" -s -5 hello
expect_status 2 "$CLARUS" -s 251 hello
expect_status 2 "$CLARUS" -p 101 hello
expect_status 2 "$CLARUS" -v 0 hello
expect_status 2 "$CLARUS" -v 9 hello
expect_status 2 "$CLARUS" -v nobody hello
expect_status 2 "$CLARUS" -R 1.5 hello
expect_status 2 "$CLARUS" -R 2 hello
expect_status 2 "$CLARUS" -R 9000 hello
expect_status 2 "$CLARUS" -R 48001 hello
expect_status 2 "$CLARUS" -C 3 hello
expect_status 2 "$CLARUS" -C x hello
expect_status 2 "$CLARUS" -L nowhere hello
expect_status 2 "$CLARUS" -A -S hello
expect_status 2 "$CLARUS" -o
expect_status 2 "$CLARUS" -ox hello

# -L list: tab separated, tag, name, own name, voices, in the library's order, the first first
"$CLARUS" -L list > "$T/l" || fail "-L list did not exit 0"
[ -s "$T/l" ] || fail "-L list printed nothing"
awk -F'\t' 'NF != 4 || $1 !~ /^[a-z][a-z]-[A-Z][A-Z]$/ || $4 !~ /^[1-9][0-9]*$/ { exit 1 }' "$T/l" ||
    fail "-L list: a line is not tag, name, own name, voices"
head -n 1 "$T/l" | grep -q '^en-US	English (United States)	' || fail "-L list does not begin with US English"

# an option stands anywhere among the words, and -- ends them
expect_status 2 "$CLARUS" hello -Q world

# -t prints the transcription; -C moves it
"$CLARUS" -L en-US -t -C 1 "Look at him button." | grep -q '\[\.1bH\.0tXn\]' || fail "-C 1 did not suppress ?N"
"$CLARUS" -L en-US -t -C 1 "Look at him button." | grep -q '\[\.0hXm\]' || fail "-C 1 did not preserve /h/"
"$CLARUS" -L en-US -t -C 2 "quality water" | grep -q '\[\.1wc\.0tR\]' || fail "-C 2 did not suppress internal flap"
echo ok
