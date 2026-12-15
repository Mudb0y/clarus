# The Windows library

`clarus.dll` is the Clarus library on Windows: the C interface of `include/clarus.h` (see `docs/api.md`), with its import library `libclarus.dll.a`. `clarus.exe` is the command-line program. Both are built for 64-bit and 32-bit x86 Windows with the mingw-w64 cross compilers, and for ARM64 Windows with `zig cc`, from the same sources as the Linux library. The NVDA add-on (`docs/nvda.md`) carries all three.

With `ECI=1` the build also makes `eci.dll`, the deprecated ECI compatibility library, for programs and screen-reader drivers that expect an ECI-compatible DLL. It is off by default and will be removed; new code uses `clarus.dll`.

## Building

`nix develop .#windows` is the dev shell with the two cross compilers (`x86_64-w64-mingw32-gcc`, `i686-w64-mingw32-gcc`), `windres`, `zig` (for ARM64), `qemu-aarch64`, python.org's embeddable Windows Pythons (for the NVDA driver test), and a wow64 Wine that runs both kinds of x86 program, all from the binary cache. Its plain `gcc`, `ar` and the rest are still the host's. Then, from the top of a checkout:

```
make TARGET=mingw64 -j6 all        build/release-mingw64/clarus.dll, libclarus.dll.a, clarus.exe
make TARGET=mingw32 -j6 all        build/release-mingw32/ the same, for 32 bits
make TARGET=mingw32 check-pe       read the library back (below)
make TARGET=mingw32 check-wine     the interface tests, the port's tests and the samples, under Wine
make TARGET=mingw32 dist-win       build/release-mingw32/dist/ and clarus-mingw32.zip
make TARGET=mingwarm64 -j6 all     build/release-mingwarm64/ the same, for ARM64
make check-arm64                   the ARM64 code under qemu, byte for byte against this machine's

make TARGET=mingw64 ECI=1 all      as well: eci.dll, libeci.dll.a, eci.ini, clarus-events.exe
```

### ARM64

mingw-w64's GCC has no ARM64 Windows target, and nixpkgs' clang-based `aarch64-w64-mingw32` toolchain does not build at the pinned revision, so `TARGET=mingwarm64` compiles with `zig cc -target aarch64-windows-gnu`: clang, with mingw-w64's headers and import libraries, which zig carries. zig compiles the `.rc` version resource itself, links with the same `.def` file, and writes the import library. The result links against the UCRT (`api-ms-win-crt-*.dll`, part of Windows 10 and later) where the x86 builds use `msvcrt.dll`. The ECI library is not built for ARM64.

Wine cannot run ARM64 code here, so `check-wine` refuses `TARGET=mingwarm64`. Instead `make check-arm64` compiles the same sources with the same `zig cc` for ARM64 Linux (`aarch64-linux-musl`, static), runs the `clarus` program under `qemu-aarch64` on the 16 texts of `t_same_samples.sh`, and compares its wave files with the host's byte for byte: the arithmetic of the engine on ARM64 (`-ffp-contract=off`, no fused multiply-add) is the arithmetic on x86. `check-pe` reads the ARM64 DLL back as for the others.

A Windows build goes into `build/<config>-<target>/` and makes its own host tools there with the host's `gcc`. Only `CONFIG=release` and `CONFIG=debug` are for Windows; the sanitisers are not. The developer programs of `tools/` and the unit tests are not built for Windows: they are tools of the machine that builds, and the engine they test is the same source.

## What a caller of clarus.dll sees

- 39 exported names, undecorated, on every architecture: `port/win32/gen-def.sh` writes the `.def` file from `src/api/exports.txt`, and `pecheck.py` holds the exports to that list exactly. Every function and the event handler use the C default calling convention (`__cdecl` on 32 bits), so a program built with any compiler calls them and is called back without help. A mingw program links against `libclarus.dll.a`; one built with another toolchain makes an import library from the `.def` file or loads the library with `LoadLibrary` and `GetProcAddress`.
- `clarus.h` marks the functions `__declspec(dllimport)` for a caller and `__declspec(dllexport)` when the library itself is built (`CLARUS_BUILDING_LIBRARY`).
- A version resource with a translation block (0409/04B0) and the strings `ProductName` `Clarus`, `FileVersion` and `ProductVersion` (the library's own version, `clarus_version_string()` with a fourth part `.0`), `FileDescription`, `InternalName`, `OriginalFilename` `clarus.dll`, `CompanyName`, `LegalCopyright`.
- Imports only `KERNEL32.dll` and `msvcrt.dll` (on ARM64 `KERNEL32.dll` and the UCRT's `api-ms-win-crt-*.dll`): no compiler runtime, no winpthreads, no mcfgthread.
- Synthesis runs on the caller's thread: the library starts no threads of its own and needs no `DllMain`. That thread needs 256 KiB of stack: the Windows default of 1 MiB is enough, and a thread created with a smaller stack size must ask for at least that much.

## The ECI library (`ECI=1`, deprecated)

- 72 exported names, undecorated, on both widths, from `src/eci/exports.txt`; the library is linked with `--kill-at`. On 32 bits every function is `__stdcall`, so a mingw program links against `libeci.dll.a`, whose symbols are the decorated ones (`_eciNew@0`, sizes read from the compiled objects) and which imports the undecorated names; a program that loads the library with `LoadLibrary` and `GetProcAddress`, or links with an import library made from the published `.def`, finds the plain names.
- The callback on 32 bits is called through `port/win32/callback_win32.c` so both a `__cdecl` callback (what callers built against a classic ECI header register) and a `__stdcall` callback return with an intact stack.
- A version resource like that of `clarus.dll`, with `FileVersion` and `ProductVersion` `7.0.0.0` (what `eciVersion` writes) and `OriginalFilename` `eci.dll`.
- `eci.ini` beside the library, two lines: `[LanguageIndependent]` and `Path=.\eci.dll`. The library never opens it.

### The product name

One widely used screen-reader driver reads `ProductName` and, when it is `IBMECI`, switches to behaviour meant for the proprietary engine (its own text corrections, another way of handling pauses, 22 kHz output); a second refuses to load a library with no version information. Both libraries therefore carry a version resource with a translation block and `ProductName` set to `Clarus`, and `check-pe` refuses `IBMECI`.

### Threads and low memory

The ECI layer speaks on worker threads. `src/base/thread.h` and `low32.h` have their Windows half in `port/win32/`: slim reader/writer locks, condition variables with the system's own timeouts, `CreateThread`, `QueryPerformanceCounter` for the clock. A worker thread holds a reference to the DLL for as long as it runs and gives it up with `FreeLibraryAndExitThread`, so unloading the library with an instance alive leaves the code where it is; `DllMain` is not defined. On 64 bits the pool of slots below 4 GiB asks `VirtualAlloc` for chunks at explicit addresses from just under 2 GiB downwards; on 32 bits every address fits.

## What holds it

`check-pe` reads the libraries back with `port/win32/pecheck.py`: machine (i386, x86-64 or ARM64), exports, imports, version resource, ProductName and translation; with `ECI=1`, `eci.dll` and `eci.ini` too.

`check-wine` runs under Wine:

- the 5 interface tests of `tests/api`;
- `t_version`, the version resource of `clarus.dll` read through `GetFileVersionInfo` and held to `clarus_version()`;
- on 32 bits, `t_thunk` (the callback thunk);
- `t_same_samples.sh`, which runs `clarus.exe` under Wine and the host `clarus` binary on the same 16 texts and options (rates, wideband, SSML, annotations, German and Japanese from UTF-8 files) and compares the wave files byte for byte;
- with `ECI=1`, the 15 interface tests of `tests/eci`, `t_eci_version`, and on 32 bits `t_callback_conv` (verifying `__cdecl` and `__stdcall` callbacks through `CLARUS_CALL_CALLBACK`).

The Windows tests are verified under Wine rather than native Windows.

`dist-win` makes the package (`clarus.dll`, `libclarus.dll.a`, `clarus.h`, `clarus.exe`, the notices; `eci.dll` and `eci.ini` with `ECI=1`) and refuses to make one whose notices do not cover what its packs' manifests name.
