# The Windows library

`eci.dll` implements the ECI C interface on Windows: programs and screen-reader drivers expecting an ECI-compatible DLL can load `eci.dll` directly. `clarus.exe` is the command-line program. Both are built for 64-bit and 32-bit Windows from the same sources as the Linux library, with the mingw-w64 cross compilers.

## Building

`nix develop .#windows` is the dev shell with the two cross compilers (`x86_64-w64-mingw32-gcc`, `i686-w64-mingw32-gcc`), `windres`, and a wow64 Wine that runs both kinds of program, all from the binary cache. Its plain `gcc`, `ar` and the rest are still the host's. Then, from the top of a checkout:

```
make TARGET=mingw64 -j6 all        build/release-mingw64/eci.dll, libeci.dll.a, eci.ini, clarus.exe
make TARGET=mingw32 -j6 all        build/release-mingw32/ the same, for 32 bits
make TARGET=mingw32 check-pe       read the library back (below)
make TARGET=mingw32 check-wine     the interface tests, the port's tests and the samples, under Wine
make TARGET=mingw32 dist-win       build/release-mingw32/dist/ and clarus-mingw32.zip
```

A Windows build goes into `build/<config>-<target>/` and makes its own host tools there with the host's `gcc`. Only `CONFIG=release` and `CONFIG=debug` are for Windows; the sanitisers are not. The developer programs of `tools/` and the unit tests are not built for Windows: they are tools of the machine that builds, and the engine they test is the same source.

## What a caller sees

- 72 exported names, undecorated, on both widths: `port/win32/gen-def.sh` writes the `.def` file from `src/eci/exports.txt`, the library is linked with `--kill-at`, and `pecheck.py` holds the exports to that list exactly. On 32 bits every function is `__stdcall`, so a mingw program links against `libeci.dll.a`, whose symbols are the decorated ones (`_eciNew@0`, sizes read from the compiled objects) and which imports the undecorated names; a program that loads the library with `LoadLibrary` and `GetProcAddress`, or links with an import library made from the published `.def`, finds the plain names.
- The callback on 32 bits is called through `port/win32/callback_win32.c` so both a `__cdecl` callback (what callers built against a classic ECI header register) and a `__stdcall` callback return with an intact stack.
- A version resource with a translation block (0409/04B0) and the strings `ProductName` `Clarus`, `FileVersion` and `ProductVersion` `7.0.0.0` (what `eciVersion` writes), `FileDescription`, `InternalName`, `OriginalFilename`, `CompanyName`, `LegalCopyright`.
- `eci.ini` beside the library, two lines: `[LanguageIndependent]` and `Path=.\eci.dll`. The library never opens it.
- Imports only `KERNEL32.dll` and `msvcrt.dll`: no compiler runtime, no winpthreads, no mcfgthread.

## The product name

One widely used screen-reader driver reads `ProductName` and, when it is `IBMECI`, switches to behaviour meant for the proprietary engine (its own text corrections, another way of handling pauses, 22 kHz output); a second refuses to load a library with no version information. The library therefore carries a version resource with a translation block and `ProductName` set to `Clarus`.

## Threads and low memory

`src/base/thread.h` and `low32.h` have their Windows half in `port/win32/`: slim reader/writer locks, condition variables with the system's own timeouts, `CreateThread`, `QueryPerformanceCounter` for the clock. A worker thread holds a reference to the DLL for as long as it runs and gives it up with `FreeLibraryAndExitThread`, so unloading the library with an instance alive leaves the code where it is; `DllMain` is not defined. On 64 bits the pool of slots below 4 GiB asks `VirtualAlloc` for chunks at explicit addresses from just under 2 GiB downwards; on 32 bits every address fits.

## What holds it

`check-pe` reads the DLL back with `port/win32/pecheck.py` (machine; exports; imports; version resource, ProductName, translation; `eci.ini`). `check-wine` runs under Wine the 14 interface tests of `tests/api`, `t_version` (the version resource read through `GetFileVersionInfo`), on 32 bits `t_thunk` (the callback thunk) and `t_callback_conv` (verifying `__cdecl` and `__stdcall` callbacks through `CLARUS_CALL_CALLBACK`), and `t_same_samples.sh`, which runs `clarus.exe` under Wine and the host `clarus` binary on the same twelve texts and options and compares the wave files byte for byte. Note: Windows tests are verified under Wine rather than native Windows.

`dist-win` makes the package and refuses to make one whose notices do not cover what its packs' manifests name.
