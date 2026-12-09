#!/bin/sh
# A cross-built test as tests/run.sh wants it: an executable that runs NAME.exe, found beside this
# script, under Wine, with the arguments given and the exit status of the program. The library is
# found through the Windows PATH, which gets the build directory (the second directory above this
# script, build/<config>-<target>/); the Wine prefix is made there, once, beside it.
here=$(cd "$(dirname "$0")" && pwd)
exe="$here/$(basename "$0").exe"
top=$(cd "$here/../.." && pwd)
export WINEPREFIX="${CLARUS_WINEPREFIX:-$top/wineprefix}"
export WINEDEBUG="${WINEDEBUG:--all}"
export WINEDLLOVERRIDES="mscoree,mshtml="
export WINEPATH="Z:$(printf '%s' "$top" | tr / '\\')"
if [ ! -d "$WINEPREFIX" ]; then "${WINE:-wine}" wineboot --init >/dev/null 2>&1; fi
exec "${WINE:-wine}" "$exe" "$@"
