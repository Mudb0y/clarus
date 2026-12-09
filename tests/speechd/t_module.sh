#!/bin/sh
# The Speech Dispatcher output module (speechd/), driven over its protocol with no server and no sound
# device, and held against what clarus says for the same text and settings: the handshake and the voice
# list, a message with index marks, STOP and PAUSE in the middle of one, the server's voice type and
# rate, pitch, range and volume, a voice by name, an unknown language, a character and a key, the
# spelling and punctuation modes, the optional configuration file. tests/speechd/driver.c plays the
# server's side. Skipped where Speech Dispatcher's module library is not installed (speechd/build.sh
# says why).
B=${1:?usage: t_module.sh BUILD_DIR}
here=$(cd "$(dirname "$0")" && pwd)
top=$(dirname "$(dirname "$here")")
T=$B/tests/speechd
mkdir -p "$T" || exit 1
trap 'rm -rf "$T"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }

if ! "$B/clarus" -o "$T/probe.wav" "probe" 2>/dev/null || [ "$(wc -c < "$T/probe.wav")" -le 44 ]; then
    echo "clarus: the engine is not implemented yet"
    exit 77
fi
built=$("$top/speechd/build.sh" "$B" 2>&1); rc=$?
if [ $rc -eq 77 ]; then echo "$built" | tail -n 1; exit 77; fi
[ $rc -eq 0 ] || fail "speechd/build.sh: $built"

san=
case $B in
    *asan*) san="-fsanitize=address,undefined -fno-sanitize-recover=undefined" ;;
    *tsan*) san="-fsanitize=thread" ;;
esac
# shellcheck disable=SC2086
${CC:-cc} -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Wpedantic -Wshadow -Wstrict-prototypes \
    -Wmissing-prototypes -Wvla ${WERROR:+-Werror} -O1 -g $san "$here/driver.c" -o "$T/driver" || fail "the driver does not build"
"$T/driver" "$B/sd_clarus" "$B/clarus" "$T" || fail "the module"
