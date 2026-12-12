# TARGET=mingw32: clarus.dll and clarus.exe for 32-bit Windows, cross-compiled with mingw-w64
# (`nix develop .#windows`). Everything is in target-mingw-common.mk.
WIN_PREFIX := i686-w64-mingw32
WIN_BITS   := 32
include mk/target-mingw-common.mk
