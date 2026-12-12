# TARGET=mingwarm64: clarus.dll and clarus.exe for Windows on ARM64, cross-compiled with `zig cc`
# (`nix develop .#windows`): mingw-w64's GCC has no ARM64 Windows target, and zig carries clang
# with mingw-w64's runtime for it. Wine here runs x86 and x64 programs only, so check-wine refuses
# and check-pe reads the library back. Everything else is in target-mingw-common.mk.
WIN_PREFIX     := aarch64-w64-mingw32
WIN_BITS       := 64
WIN_ARCH       := arm64
WIN_ZIG        := 1
WIN_ZIG_TARGET := aarch64-windows-gnu
include mk/target-mingw-common.mk
