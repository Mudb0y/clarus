# The Linux packages

`make dist-linux` makes the library and the command-line program for Linux at large: for x86-64 and ARM64, for any distribution with glibc 2.28 (2018) or later. A build made in the nix shell would not do: its programs ask for the nix store's loader and libc and run nowhere else.

## Building

In `nix develop .#windows`, from the top of a checkout:

```
make dist-linux          build/release-linux-x86_64/clarus-linux-x86_64.tar.gz, and
                         build/release-linux-aarch64/clarus-linux-aarch64.tar.gz
make check-linux-dist    each package's clarus against this machine's build, byte for byte
```

Each architecture is a build of its own (`build/<config>-linux-<arch>/`) by `zig cc -target <arch>-linux-gnu.2.28`: clang, with zig's stubs of glibc's libraries at that version, so that the result asks for nothing newer. The host tools are the host's (`HOSTCC`). `LINUX_ARCHS` and `LINUX_GLIBC` choose other architectures or another glibc.

## What a package holds

One directory, `clarus/`:

```
bin/clarus                  the command-line program; finds the library in ../lib ($ORIGIN/../lib)
lib/libclarus.so.1          the library (soname libclarus.so.1), and the link libclarus.so for -lclarus
lib/pkgconfig/clarus.pc     for pkg-config, wherever the directory is put (${pcfiledir})
include/clarus.h
LICENSE, NOTICE, notices/   the licences of the engine and of the data its languages are made from
```

Unpack it anywhere and run `clarus/bin/clarus`. To build against it:

```sh
export PKG_CONFIG_PATH=/path/to/clarus/lib/pkgconfig
cc hello.c $(pkg-config --cflags --libs clarus) -Wl,-rpath,/path/to/clarus/lib
```

## What holds it

`packaging/linux-dist.sh` reads the build back with `readelf` before it packages anything, and makes no package unless:

- both files are code for the architecture;
- they need no library but glibc's (`libc.so.6`, `libm.so.6`, `libpthread.so.0`), and the library's own for the program;
- they ask glibc for no symbol version newer than 2.28, and for nothing of `GLIBC_PRIVATE` (the x86-64 library in fact asks for nothing newer than 2.14);
- the library exports exactly the 39 names of `src/api/exports.txt` in `CLARUS_1` (`tools/dev/check-api-exports.sh`);
- the program asks for the standard loader (`/lib64/ld-linux-x86-64.so.2`, `/lib/ld-linux-aarch64.so.1`) and looks for the library in `$ORIGIN/../lib`.

`make check-linux-dist` then runs each package's own `bin/clarus` as it runs outside the nix shell: started by the loader of a glibc that is not the one it was built against (nixpkgs' glibc for that architecture), finding its library through `$ORIGIN/../lib`, and for ARM64 under `qemu-aarch64` (`packaging/linux-run.sh`). It speaks the 16 texts of `port/win32/t_same_samples.sh`, and each wave file has to equal the host build's byte for byte.
