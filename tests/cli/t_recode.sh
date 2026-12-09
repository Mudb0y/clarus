#!/bin/sh
# UTF-8 to Windows-1252 and passthrough recoding tests (requires no engine build).
. "$(dirname "$0")/lib.sh"
${CC:-cc} -std=c11 -Wall -Wextra -Icli -Iinclude -o "$T/recode" tests/cli/recode_check.c || fail "does not compile"
"$T/recode" || fail "the conversion is wrong"
echo ok
