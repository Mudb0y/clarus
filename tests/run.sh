#!/bin/sh
# run.sh BUILD_DIR TEST... -- runs every test and prints one line each.
#
# A test is an executable; it is run with BUILD_DIR as its one argument, from the top of the
# checkout. Exit status 0 is a pass, 77 a skip, anything else a failure. `make check` fails if any
# test fails.
# A skip has to say why, and only two reasons exist. The last line a skipping test prints must
# end in one of
#     ... is not implemented yet        the module under test, or one beneath it, is still a stub
#     ... is not installed              the test needs a library of the system that is not there
#                                       (Speech Dispatcher's module library)
# (tests/unit/test.h prints the first). A status of 77 with any other last line is a failure.
#
# CLARUS_NO_SKIP names the tests that may not skip at all (the Makefile's STRICT): 1 for every test,
# which is how a release is checked, or a list of path fragments, a test whose path holds one of
# them being held to it. For such a test a skip, whatever its reason, is a failure.
#
# Every test has a time limit, CLARUS_TEST_TIMEOUT seconds (120 unless set): a test that hangs is a
# failure, not a hung `make check`.
set -u
B=${1:?usage: run.sh BUILD_DIR TEST...}; shift
noskip=${CLARUS_NO_SKIP:-}
may_skip() {    # may_skip TEST: false when CLARUS_NO_SKIP covers it
    [ -n "$noskip" ] || return 0
    [ "$noskip" = 1 ] && return 1
    for frag in $noskip; do case $1 in *"$frag"*) return 1 ;; esac; done
    return 0
}
limit=${CLARUS_TEST_TIMEOUT:-120}
if command -v timeout >/dev/null 2>&1; then guard="timeout -k 5 $limit"; else guard=; fi
unset said last   # never exported (nix develop exports $out): a test's output would ride in every later child's environment
pass=0; skip=0; fail=0; failed=
for t in "$@"; do
    said=$($guard "$t" "$B" 2>&1); rc=$?
    last=$(printf '%s' "$said" | tail -n 1)
    case $rc in
        0)  pass=$((pass + 1)); printf 'PASS  %s\n' "$t" ;;
        77) case $last in
                *"is not implemented yet"|*"is not installed")
                    if may_skip "$t"; then
                        skip=$((skip + 1)); printf 'SKIP  %s  %s\n' "$t" "$last"
                    else
                        fail=$((fail + 1)); failed="$failed $t"
                        printf 'FAIL  %s  (skipped, and this run allows it no skip: %s)\n' "$t" "$last"
                    fi ;;
                *)  fail=$((fail + 1)); failed="$failed $t"
                    printf 'FAIL  %s  (skipped without a reason run.sh accepts)\n' "$t"
                    printf '%s\n' "$said" | sed 's/^/      /' ;;
            esac ;;
        124|137)
            fail=$((fail + 1)); failed="$failed $t"
            printf 'FAIL  %s  (no result after %s seconds)\n' "$t" "$limit"
            printf '%s\n' "$said" | sed 's/^/      /' ;;
        *)  fail=$((fail + 1)); failed="$failed $t"; printf 'FAIL  %s  (status %d)\n' "$t" "$rc"
            printf '%s\n' "$said" | sed 's/^/      /' ;;
    esac
done
printf '\n%d passed, %d skipped, %d failed\n' "$pass" "$skip" "$fail"
if [ "$fail" -ne 0 ]; then printf 'failed:%s\n' "$failed"; exit 1; fi
exit 0
