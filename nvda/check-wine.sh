#!/bin/sh
# nvda/check-wine.sh BUILD_DIR -- the NVDA add-on's driver run under Wine in Windows Python, as NVDA
# runs it: 3.11 32-bit (NVDA up to 2025) and 3.13 64-bit (NVDA 2026 and later), each loading the
# add-on's own clarus.dll for its architecture. tests/nvda/t_driver.py does the checking, against
# clarus.exe of the build of the same architecture, with tests/nvda/layout.c compiled for it.
#
# From `make check-nvda`, which says where the unpacked add-on is (CLARUS_NVDA_ADDON) and the two
# Windows builds (CLARUS_WIN_BUILDS: the mingw32 one, then the mingw64 one); the Pythons are
# CLARUS_WINPYTHON32 and CLARUS_WINPYTHON64 (`nix develop .#windows` has them). The ARM64 library
# is not run here: Wine on this machine runs x86 code only.
set -u
addon=${CLARUS_NVDA_ADDON:?run by make check-nvda}
builds=${CLARUS_WIN_BUILDS:?run by make check-nvda}
wine=${WINE:-wine}
top=$(cd "$(dirname "$0")/.." && pwd)
if [ -z "${CLARUS_WINPYTHON32:-}" ] || [ -z "${CLARUS_WINPYTHON64:-}" ]; then
    echo "Windows Python (CLARUS_WINPYTHON32, CLARUS_WINPYTHON64) is not installed"
    exit 77
fi
command -v "$wine" >/dev/null 2>&1 || { echo "wine is not installed"; exit 77; }
set -- $builds
b32=$1 b64=$2
tmp=$(mktemp -d) || exit 1
trap 'rm -rf "$tmp"' EXIT
fail=0
for run in "x86 $b32 i686-w64-mingw32-gcc $CLARUS_WINPYTHON32" "x64 $b64 x86_64-w64-mingw32-gcc $CLARUS_WINPYTHON64"; do
    set -- $run
    arch=$1 b=$(cd "$2" && pwd) cc=$3 py=$4
    export WINEPREFIX="${CLARUS_WINEPREFIX:-$b/wineprefix}" WINEDEBUG="${WINEDEBUG:--all}" WINEDLLOVERRIDES="mscoree,mshtml="
    [ -d "$WINEPREFIX" ] || "$wine" wineboot --init >/dev/null 2>&1
    "$cc" -I"$top/include" "$top/tests/nvda/layout.c" -o "$tmp/layout-$arch.exe" || { fail=1; continue; }
    if ! "$wine" "$py/python.exe" -B "$top/tests/nvda/t_driver.py" "$b" "$tmp/layout-$arch.exe" "$addon"; then
        echo "FAIL: the driver in $arch Windows Python" >&2
        fail=1
    fi
done
exit $fail
