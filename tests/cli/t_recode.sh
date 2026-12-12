#!/bin/sh
# UTF-8 to Windows-1252 and passthrough recoding of the ECI programs (cli/eci/claruscommon.h).
. "$(dirname "$0")/lib.sh"
${CC:-cc} -std=c11 -Wall -Wextra -Icli/eci -Iinclude -o "$T/recode" tests/cli/recode_check.c || fail "does not compile"
"$T/recode" || fail "the conversion is wrong"
echo ok
