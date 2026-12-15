#!/bin/sh
# build.sh BUILD_DIR [SPEECHD] -- build the Speech Dispatcher output module, BUILD_DIR/sd_clarus.
#
# It links libclarus (BUILD_DIR/libclarus.so.1, which `make` has built) and the module library that
# Speech Dispatcher's own package installs; nothing of Speech Dispatcher is copied into the tree.
#
# With SPEECHD, the prefix of a Speech Dispatcher installation (include/speech-dispatcher/ and
# lib/libspeechd_module.so), the module is made for use elsewhere, as packaging/linux-dist.sh
# packages it: against that installation rather than the one pkg-config knows, stripped, with no
# directory of this machine in it, and looking for libclarus.so.1 beside it, in ../../lib (the
# package's lib/ from its libexec/speech-dispatcher-modules/), and where the system keeps libraries.
# The installed header spd_module_main.h includes <spd_audio.h>, which the package does not
# install; a one-line stand-in for it, naming the installed spd_audio_plugin.h that holds the two
# types it is needed for, is written under BUILD_DIR/speechd/include.
#
# Exit status: 0 built, 77 Speech Dispatcher's module library or header is not installed (the reason
# is printed), anything else a failure. Where the installed package has no module library,
# docs/speech-dispatcher.md says what is left.
set -eu
B=${1:?usage: build.sh BUILD_DIR [SPEECHD]}
speechd=${2:-}
here=$(cd "$(dirname "$0")" && pwd)
top=$(dirname "$here")
CC=${CC:-cc}
if [ -n "$speechd" ]; then
    inc=$speechd/include/speech-dispatcher
    lib=$speechd/lib
    if [ ! -f "$inc/spd_module_main.h" ] || ! ls "$lib"/libspeechd_module.so* >/dev/null 2>&1; then
        echo "build.sh: $speechd has no module library (lib/libspeechd_module.so) and header" >&2
        exit 1
    fi
    opt="-O2 -s"
    rpath='-Wl,-rpath,$ORIGIN:$ORIGIN/../../lib'
else
    if ! command -v pkg-config >/dev/null 2>&1 || ! pkg-config --exists speech-dispatcher 2>/dev/null; then
        echo "pkg-config does not know speech-dispatcher: speech-dispatcher is not installed"
        exit 77
    fi
    inc=$(pkg-config --variable=includedir speech-dispatcher)
    lib=$(pkg-config --variable=libdir speech-dispatcher)
    if [ ! -f "$inc/spd_module_main.h" ] || ! ls "$lib"/libspeechd_module.so* >/dev/null 2>&1; then
        echo "speech-dispatcher's module library is not installed"
        exit 77
    fi
    opt="-O2 -g"
    rpath="-Wl,-rpath,\$ORIGIN:$lib"
fi
[ -e "$B/libclarus.so.1" ] || { echo "build.sh: $B/libclarus.so.1 is not built; run make first" >&2; exit 1; }

# The sanitiser the library was built with has to be in the program too.
san=
case $B in
    *asan*) san="-fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer" ;;
    *tsan*) san="-fsanitize=thread" ;;
esac
shim=$B/speechd/include
mkdir -p "$shim"
printf '#include <spd_audio_plugin.h>\n' > "$shim/spd_audio.h"
# shellcheck disable=SC2086
$CC -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Wpedantic -Wshadow -Wstrict-prototypes \
    -Wmissing-prototypes -Wvla ${WERROR:+-Werror} $opt $san -I"$top/include" -I"$shim" -I"$inc" \
    "$here/sd_clarus.c" -o "$B/sd_clarus" "$B/libclarus.so.1" -L"$lib" -lspeechd_module "$rpath"
echo "built $B/sd_clarus"
