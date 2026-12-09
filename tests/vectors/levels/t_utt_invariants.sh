#!/bin/sh
# t_utt_invariants.sh BUILD_DIR -- the invariants of a stretch are one list in three places.
#
# src/utt/utt.h lists every invariant clarus_stretch_check holds, by the words the check answers
# with; src/utt/utt.c is the check; tests/unit/t_utt_check.c has, for each, a stretch that breaks
# it and nothing before it. This holds the three to each other by those words, so that an
# invariant cannot be added to the check without being listed, or listed without a fixture that
# shows the check refusing it.
set -eu
tmp=${TMPDIR:-/tmp}/clarus-inv.$$
trap 'rm -f "$tmp".h "$tmp".c "$tmp".t' EXIT
grep -o '^ \*   "[^"]*"' src/utt/utt.h | sed 's/^ \*   //' | sort -u > "$tmp.h"
grep -o 'FAIL("[^"]*")' src/utt/utt.c | sed 's/^FAIL(//; s/)$//' | sort -u > "$tmp.c"
grep -o '^    { CLARUS_CHK_[A-Z]*, *b_[a-z0-9_]*, *"[^"]*"' tests/unit/t_utt_check.c |
    grep -o '"[^"]*"' | sort -u > "$tmp.t"
n=$(wc -l < "$tmp.c" | tr -d ' ')
rc=0
[ "$n" -ge 30 ] || { echo "only $n invariants found in src/utt/utt.c: the patterns of this test no longer fit" >&2; rc=1; }
if ! diff "$tmp.h" "$tmp.c" > /dev/null; then
    echo "src/utt/utt.h and src/utt/utt.c do not list the same invariants (< listed, > checked):" >&2
    diff "$tmp.h" "$tmp.c" >&2 || true
    rc=1
fi
if ! diff "$tmp.c" "$tmp.t" > /dev/null; then
    echo "an invariant has no fixture in tests/unit/t_utt_check.c, or a fixture names none (< checked, > fixtures):" >&2
    diff "$tmp.c" "$tmp.t" >&2 || true
    rc=1
fi
[ $rc -eq 0 ] && echo "$n invariants: listed, checked and each broken by a fixture"
exit $rc
