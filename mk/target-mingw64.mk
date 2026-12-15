# TARGET=mingw64: clarus.dll and clarus.exe for 64-bit Windows, cross-compiled with mingw-w64
# (`nix develop .#windows`). Everything is in target-mingw-common.mk.
WIN_PREFIX := x86_64-w64-mingw32
WIN_BITS   := 64
include mk/target-mingw-common.mk
