# tests/cli/lib.sh -- shared helpers for CLI shell tests; sourced, never run directly.
# Tests are run by tests/run.sh from the checkout root with the build directory as $1.

B=${1:?usage: t_*.sh BUILD_DIR}
CLARUS=$B/clarus
EVE=$B/clarus-events
T=$B/tests/cli/$(basename "$0" .sh)
mkdir -p "$T" || exit 1
trap 'rm -rf "$T"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }

# need_engine: skip (status 77) when engine creation or plain-text reading is unimplemented.
# no_low32: true where the library has no memory below 4 GiB, so that phoneme records and named
# marks are never sent (base/low32.h): a 64-bit Apple host, whose bottom 4 GiB is __PAGEZERO.
no_low32() { [ "$(uname -s)" = Darwin ]; }

need_engine() {
    if ! "$CLARUS" -o "$T/probe.wav" "probe" 2>/dev/null; then
        echo "clarus: the engine is not implemented yet"
        exit 77
    fi
    if [ "$(wc -c < "$T/probe.wav")" -le 44 ]; then
        echo "clarus: reading plain text is not implemented yet"
        exit 77
    fi
}

# expect_status N CMD...: runs the command with output discarded and checks its exit status.
expect_status() {
    want=$1; shift
    "$@" >/dev/null 2>&1; got=$?
    [ "$got" = "$want" ] || fail "'$*' exited $got, wanted $want"
}

# wav_ok FILE: the canonical 44-byte header, and a length that matches it.
wav_ok() {
    [ "$(head -c 4 "$1")" = RIFF ] || fail "$1: no RIFF"
    [ "$(head -c 12 "$1" | tail -c 4)" = WAVE ] || fail "$1: no WAVE"
    size=$(wc -c < "$1")
    [ "$size" -ge 44 ] || fail "$1: shorter than a header"
    riff=$(od -An -t u4 -j4 -N4 "$1" | tr -d ' ')
    data=$(od -An -t u4 -j40 -N4 "$1" | tr -d ' ')
    [ "$riff" = $((size - 8)) ] || fail "$1: RIFF length $riff, file is $size"
    [ "$data" = $((size - 44)) ] || fail "$1: data length $data, file is $size"
    fmt=$(od -An -t u2 -j20 -N4 "$1" | tr -s ' ' | sed 's/ $//')   # format 1, one channel
    [ "$fmt" = " 1 1" ] || fail "$1: format and channels '$fmt'"
    bits=$(od -An -t u2 -j34 -N2 "$1" | tr -d ' ')
    [ "$bits" = 16 ] || fail "$1: $bits bits"
}

wav_rate() { od -An -t u4 -j24 -N4 "$1" | tr -d ' '; }
wav_samples() { echo $(( ($(wc -c < "$1") - 44) / 2 )); }


