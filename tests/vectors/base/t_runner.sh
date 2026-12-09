#!/bin/sh
# t_runner.sh BUILD_DIR -- tests/run.sh reports test outcomes properly: 0 is pass, 77 is skip,
# anything else (including timeouts) is failure, and strict mode rejects skipped tests.
#
# The tests run.sh is given here are small scripts made in a temporary directory, each doing one
# thing a test can do. They are made at run time: a test that must fail could not be a file of
# this tree, where every test must pass.
set -u
top=$(pwd)
runner="$top/tests/run.sh"
work=$(mktemp -d "${TMPDIR:-/tmp}/clarus-runner-test.XXXXXX") || exit 1
trap 'rm -rf "$work"' EXIT
fails=0

mk() {      # mk NAME: makes the fixture test $work/NAME from the lines on standard input
    mkdir -p "$(dirname "$work/$1")"
    { printf '#!/bin/sh\n'; cat; } > "$work/$1"
    chmod +x "$work/$1"
}
run() {     # run [NAME=VALUE ...] -- NAME ...: runs run.sh on those fixtures; sets $out and $rc
    out=$(
        # What this script was itself run with (a strict run, a short limit) is not what the cases
        # are about: each starts from nothing and says what it sets.
        unset CLARUS_NO_SKIP CLARUS_TEST_TIMEOUT
        while [ "$1" != "--" ]; do export "$1"; shift; done
        shift
        n=$#
        while [ "$n" -gt 0 ]; do t=$1; shift; set -- "$@" "$work/$t"; n=$((n - 1)); done
        exec "$runner" the-build "$@" 2>&1
    ); rc=$?
}
bad() { echo "FAIL $1"; printf '%s\n' "$out" | sed 's/^/    /'; fails=$((fails + 1)); }
has() {     # has TEXT: the runner's output holds TEXT
    printf '%s\n' "$out" | grep -q -F -- "$1"
}
want() {    # want WHAT STATUS TEXT...: the runner ended with STATUS and printed every TEXT
    what=$1; status=$2; shift 2
    [ "$rc" -eq "$status" ] || { bad "$what: run.sh ended with status $rc, expected $status"; return; }
    for text in "$@"; do
        has "$text" || { bad "$what: run.sh did not print '$text'"; return; }
    done
}

mk pass <<'END'
echo "all is well"
exit 0
END
mk fail <<'END'
echo "something is wrong, and this line says what"
exit 3
END
mk crash <<'END'
kill -SEGV $$
END
mk skip-stub <<'END'
echo "seam/track.c is not implemented yet"
exit 77
END
mk skip-installed <<'END'
echo "speech-dispatcher is not installed"
exit 77
END
mk skip-own-reason <<'END'
echo "an optional feature is missing here"
exit 77
END
mk skip-reason-not-last <<'END'
echo "seam/track.c is not implemented yet"
echo "so there"
exit 77
END
mk skip-silent <<'END'
exit 77
END
mk hang <<'END'
echo "started"
sleep 300
END
mk api/t_skips <<'END'
echo "engine/engine.c is not implemented yet"
exit 77
END
mk unit/t_skips <<'END'
echo "engine/engine.c is not implemented yet"
exit 77
END

# A pass, and the shape of the report.
run -- pass
want "a test that exits 0" 0 "PASS  $work/pass" "1 passed, 0 skipped, 0 failed"
has "all is well" && bad "a passing test's output was printed"

# A failure: any status that is not 0 or 77. Its output is shown, the run fails, the test is named.
run -- fail
want "a test that exits 3" 1 "FAIL  $work/fail  (status 3)" "    " "something is wrong, and this line says what" \
     "0 passed, 0 skipped, 1 failed" "failed: $work/fail"
run -- crash
want "a test that dies of a signal" 1 "FAIL  $work/crash" "0 passed, 0 skipped, 1 failed"

# A skip, for each of the two reasons there are.
run -- skip-stub
want "a skip for a stub" 0 "SKIP  $work/skip-stub  seam/track.c is not implemented yet" "0 passed, 1 skipped, 0 failed"
run -- skip-installed
want "a skip for a missing system library" 0 "SKIP  $work/skip-installed  speech-dispatcher is not installed" "0 passed, 1 skipped, 0 failed"

# A skip for any other reason is a failure: a test cannot excuse itself.
run -- skip-own-reason
want "a skip for a reason of the test's own" 1 "FAIL  $work/skip-own-reason  (skipped without a reason run.sh accepts)" \
     "0 passed, 0 skipped, 1 failed"
run -- skip-reason-not-last
want "a skip whose reason is not its last line" 1 "FAIL  $work/skip-reason-not-last" "0 passed, 0 skipped, 1 failed"
run -- skip-silent
want "a skip that says nothing" 1 "FAIL  $work/skip-silent" "0 passed, 0 skipped, 1 failed"

# A test that hangs fails when its time is up, and the run goes on to the next test. (Two seconds
# and not one, so that the test after it has time to start on a machine that is busy.)
t0=$(date +%s)
run CLARUS_TEST_TIMEOUT=2 -- hang pass
t1=$(date +%s)
want "a test that hangs" 1 "FAIL  $work/hang  (no result after 2 seconds)" "started" "PASS  $work/pass" \
     "1 passed, 0 skipped, 1 failed" "failed: $work/hang"
[ $((t1 - t0)) -lt 60 ] || bad "a test that hangs: the run took $((t1 - t0)) seconds with a limit of 2"
# The limit is the one given: with time enough, a test that takes longer than those two seconds passes.
mk slow <<'END'
sleep 2.3
exit 0
END
run CLARUS_TEST_TIMEOUT=60 -- slow
want "a test of more than two seconds with a limit of sixty" 0 "PASS  $work/slow"

# A run in which no test may skip, and one in which the tests of one directory may not.
run CLARUS_NO_SKIP=1 -- skip-stub pass
want "a skip in a run that allows none" 1 "FAIL  $work/skip-stub  (skipped, and this run allows it no skip: seam/track.c is not implemented yet)" \
     "PASS  $work/pass" "1 passed, 0 skipped, 1 failed"
run CLARUS_NO_SKIP=1 -- skip-installed
want "a skip for a missing system library in a run that allows none" 1 "FAIL  $work/skip-installed"
run CLARUS_NO_SKIP=/api/ -- api/t_skips unit/t_skips
want "a skip where one directory may not" 1 "FAIL  $work/api/t_skips  (skipped, and this run allows it no skip" \
     "SKIP  $work/unit/t_skips  engine/engine.c is not implemented yet" "0 passed, 1 skipped, 1 failed"
run "CLARUS_NO_SKIP=/nowhere/ /api/" -- api/t_skips
[ "$rc" -eq 1 ] || bad "a skip where the second of two fragments forbids it: status $rc"
run CLARUS_NO_SKIP= -- api/t_skips
want "a skip when nothing forbids it" 0 "SKIP  $work/api/t_skips"

# What a test is run with: the build directory as its one argument, from the directory the runner
# was started in.
cat > "$work/sees" <<END
#!/bin/sh
[ \$# -eq 1 ] && [ "\$1" = the-build ] || { echo "arguments: \$*"; exit 1; }
[ "\$(pwd)" = "$top" ] || { echo "run in \$(pwd)"; exit 1; }
exit 0
END
chmod +x "$work/sees"
run -- sees
want "what a test is run with" 0 "PASS  $work/sees"

# Many at once: each is counted once, in the order given, and one failure fails the run.
run -- pass skip-stub fail pass skip-installed
want "five tests" 1 "2 passed, 2 skipped, 1 failed" "failed: $work/fail"
order=$(printf '%s\n' "$out" | sed -n 's/^\(PASS\|SKIP\|FAIL\)  .*/\1/p' | tr '\n' ' ')
[ "$order" = "PASS SKIP FAIL PASS SKIP " ] || bad "five tests: reported in the order '$order'"
run -- pass skip-stub pass
want "three tests, none failing" 0 "2 passed, 1 skipped, 0 failed"
has "failed:" && bad "three tests, none failing: a list of failures was printed"

# No test at all is no failure; no build directory is a mistake of the caller's.
run --
want "no test" 0 "0 passed, 0 skipped, 0 failed"
out=$("$runner" 2>&1); rc=$?
[ "$rc" -ne 0 ] || bad "run.sh with no argument ended with status 0"

if [ $fails -ne 0 ]; then echo "$fails case(s) failed"; exit 1; fi
echo "run.sh reports passes, the two skips, failures, hangs and forbidden skips as it should"
exit 0
