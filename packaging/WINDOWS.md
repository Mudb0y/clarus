# The Windows library

`clarus.dll` is the Clarus library on Windows: the C interface of `include/clarus.h` (see `docs/api.md`), with its import library `clarus.lib`. `clarus.exe` is the command-line program. Both are built for 64-bit and 32-bit x86 Windows and for ARM64 Windows by Zig, from the same sources as the Linux library. The NVDA add-on (`docs/nvda.md`) carries all three.

With `-Deci` the build also makes `eci.dll`, the deprecated ECI compatibility library, for programs and screen-reader drivers that expect an ECI-compatible DLL. It is off by default and will be removed; new code uses `clarus.dll`.

## Building

Zig is all it takes, on Windows or on any other system: it compiles with clang, with mingw-w64's headers and import libraries, which Zig carries, compiles the `.rc` version resource itself, and writes the import library. From the top of a checkout:

```
zig build -Dtarget=x86_64-windows-gnu           zig-out/bin/clarus.dll, clarus.exe, zig-out/lib/clarus.lib
zig build -Dtarget=x86-windows-gnu              the same, for 32 bits
zig build -Dtarget=aarch64-windows-gnu          the same, for ARM64
zig build test -Dtarget=x86-windows-gnu         every test, on Windows (below)
zig build dist -Dtarget=x86-windows-gnu         zig-out/dist/clarus-x86.zip (clarus-x64.zip, clarus-arm64.zip)

zig build -Dtarget=x86_64-windows-gnu -Deci     as well: eci.dll, eci.ini, clarus-events.exe
```

Every architecture links against the UCRT (`api-ms-win-crt-*.dll`, part of Windows 10 and later). The arithmetic of the engine on ARM64 (`-ffp-contract=off`, no fused multiply-add) is the arithmetic on x86, so every architecture is held to the same recorded hashes (`tests/selfhash`).

The host tools (`zig-out/host/`) are built for the machine that builds. The developer programs of `tools/dev` are built for Windows too (`zig-out/tools/`), with `port/win32/clarus_posix_compat.h` for the POSIX functions they use, and so are the unit tests, less those of the POSIX half of `src/base`.

## What a caller of clarus.dll sees

- 39 exported names, undecorated, on every architecture: those of `src/api/exports.txt`, exported by `CLARUS_API`, and `tools/dev/check-exports.zig` holds the exports to that list exactly. Every function and the event handler use the C default calling convention (`__cdecl` on 32 bits), so a program built with any compiler calls them and is called back without help. A program links against the import library `clarus.lib`, or loads the library with `LoadLibrary` and `GetProcAddress`.
- `clarus.h` marks the functions `__declspec(dllimport)` for a caller and `__declspec(dllexport)` when the library itself is built (`CLARUS_BUILDING_LIBRARY`).
- A version resource with a translation block (0409/04B0) and the strings `ProductName` `Clarus`, `FileVersion` and `ProductVersion` (the library's own version, `clarus_version_string()` with a fourth part `.0`), `FileDescription`, `InternalName`, `OriginalFilename` `clarus.dll`, `CompanyName`, `LegalCopyright`.
- Imports only `KERNEL32.dll` and the UCRT's `api-ms-win-crt-*.dll`: no compiler runtime, no winpthreads, no mcfgthread.
- Synthesis runs on the caller's thread: the library starts no threads of its own and needs no `DllMain`. That thread needs 256 KiB of stack: the Windows default of 1 MiB is enough, and a thread created with a smaller stack size must ask for at least that much.

## The ECI library (`-Deci`, deprecated)

- 72 exported names, undecorated, on every architecture, from `src/eci/exports.txt`. On 32 bits every function is `__stdcall`; a program that loads the library with `LoadLibrary` and `GetProcAddress` finds the plain names.
- The callback on 32 bits is called through `port/win32/callback_win32.c` so both a `__cdecl` callback (what callers built against a classic ECI header register) and a `__stdcall` callback return with an intact stack.
- A version resource like that of `clarus.dll`, with `FileVersion` and `ProductVersion` `7.0.0.0` (what `eciVersion` writes) and `OriginalFilename` `eci.dll`.
- `eci.ini` beside the library, two lines: `[LanguageIndependent]` and `Path=.\eci.dll`. The library never opens it.

### The product name

One widely used screen-reader driver reads `ProductName` and, when it is `IBMECI`, switches to behaviour meant for the proprietary engine (its own text corrections, another way of handling pauses, 22 kHz output); a second refuses to load a library with no version information. Both libraries therefore carry a version resource with a translation block and `ProductName` set to `Clarus`, and `tools/dev/check-exports.zig` refuses `IBMECI`.

### Threads and low memory

The ECI layer speaks on worker threads. `src/base/thread.h` and `low32.h` have their Windows half in `port/win32/`: slim reader/writer locks, condition variables with the system's own timeouts, `CreateThread`, `QueryPerformanceCounter` for the clock. A worker thread holds a reference to the DLL for as long as it runs and gives it up with `FreeLibraryAndExitThread`, so unloading the library with an instance alive leaves the code where it is; `DllMain` is not defined. On 64 bits the pool of slots below 4 GiB asks `VirtualAlloc` for chunks at explicit addresses from just under 2 GiB downwards; on 32 bits every address fits.

## What holds it

`zig build test` reads the libraries back with `tools/dev/check-exports.zig`: machine (i386, x86-64 or ARM64), exports, imports, version resource, ProductName and translation; with `-Deci`, `eci.dll` and `eci.ini` too.

It runs on Windows, natively, every test of the tree that is not Linux's (Speech Dispatcher and the Linux package), among them:

- the 5 interface tests of `tests/api`;
- `t_version`, the version resource of `clarus.dll` read through `GetFileVersionInfo` and held to `clarus_version()`;
- on 32 bits, `t_thunk` (the callback thunk);
- the CLI tests and the session checks of `tests/selfhash`, which hold `clarus.exe`'s audio to the same hashes as every other system's;
- with `-Deci`, the 15 interface tests of `tests/eci`, `t_eci_version`, and on 32 bits `t_callback_conv` (verifying `__cdecl` and `__stdcall` callbacks through `CLARUS_CALL_CALLBACK`).

The nightly build runs them on x64 Windows, for both widths, and on ARM64 Windows.

`zig build dist` makes the package (`clarus.dll`, `clarus.lib`, `clarus.h`, `clarus.exe`, the notices; `eci.dll` and `eci.ini` with `-Deci`) and refuses to make one whose notices do not cover what its packs' manifests name.
