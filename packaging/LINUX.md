# The Linux packages

`zig build dist` for a Linux target makes the library, the command-line program and the Speech Dispatcher module for Linux at large: for x86-64 and ARM64, for any distribution with glibc 2.28 (2018) or later.

## Installing one

Unpack the package and run its installer as root:

```sh
tar xzf clarus-linux-x86_64.tar.gz
sudo clarus/install
```

That puts the library, its header and pkg-config file and `clarus` under `/usr/local`, and the module `sd_clarus` where Speech Dispatcher keeps its modules: what `pkg-config --variable=modulebindir speech-dispatcher` says, or else the usual directory that already holds modules such as `sd_espeak-ng`. Speech Dispatcher picks the module up from there by itself the next time it starts; the installer leaves its configuration alone. It then makes sure the dynamic loader finds the library: where the loader does not look in `/usr/local/lib` already (Fedora, for one), it adds `/etc/ld.so.conf.d/clarus.conf`, and runs `ldconfig`. Then `spd-say -o clarus "Hello"`.

```
sudo clarus/install --prefix /usr            elsewhere than /usr/local
clarus/install --prefix ~/.local --no-module  for one user, without the module
sudo clarus/install --uninstall               take it away again (with the options of the install)
clarus/install --dry-run                      say what it would do
DESTDIR=/tmp/stage clarus/install --prefix /usr   stage it for a distribution's package
clarus/install --help                         all of it, and --libdir, --module-dir
```

The module needs Speech Dispatcher 0.12 or later, the first with the module library (`libspeechd_module.so.0`) that out-of-tree modules link against; the installer says so when it is missing.

Without installing anything, `clarus/bin/clarus` runs where it is unpacked.

## What a package holds

One directory, `clarus/`:

```
install                     the installer, a program of the package's architecture (packaging/install.zig)
bin/clarus                  the command-line program; finds the library in ../lib ($ORIGIN/../lib)
lib/libclarus.so.1          the library (soname libclarus.so.1), and the link libclarus.so for -lclarus
lib/pkgconfig/clarus.pc     for pkg-config, wherever the directory is put (${pcfiledir})
include/clarus.h
libexec/speech-dispatcher-modules/sd_clarus
                            the Speech Dispatcher module; finds the library beside it, in ../../lib,
                            and where the system keeps libraries
LICENSE, NOTICE, notices/   the licences of the engine and of the data its languages are made from
```

To build against an unpacked package without installing it:

```sh
export PKG_CONFIG_PATH=/path/to/clarus/lib/pkgconfig
cc hello.c $(pkg-config --cflags --libs clarus) -Wl,-rpath,/path/to/clarus/lib
```

## Building

From the top of a checkout:

```
zig build dist -Doptimize=ReleaseSmall -Dspeechd=/usr -Dtarget=x86_64-linux-gnu.2.28
                         zig-out/dist/clarus-linux-x86_64.tar.gz
zig build test dist -Doptimize=ReleaseSmall -Dspeechd=/usr -Dtarget=x86_64-linux-gnu.2.28
                         the same, and the package's tests on this machine (below)
```

and `-Dtarget=aarch64-linux-gnu.2.28` for ARM64, `clarus-linux-aarch64.tar.gz`. Each architecture is a build of its own: clang, with Zig's stubs of glibc's libraries at the version the target names, so that the result asks for nothing newer. The host tools are the host's. The module is linked against the module library and headers of the Speech Dispatcher installation `-Dspeechd` names, which has to be of that architecture (Debian's `libspeechd-dev` and `libspeechd-module0`; the library may be in `lib/` or `lib/ARCH-linux-gnu/`). Another version in the target chooses another glibc.

## What holds it

`tools/dist` reads the build back (`tools/dist/linux.zig`) before it packages anything, and makes no package unless:

- the library, the program and the module are code for the architecture;
- they need no library but glibc's (`libc.so.6`, `libm.so.6`, `libpthread.so.0`), the library's own (for the program and the module) and Speech Dispatcher's `libspeechd_module.so.0` (for the module);
- they ask glibc for no symbol version newer than 2.28, and for nothing of `GLIBC_PRIVATE` (the x86-64 library in fact asks for nothing newer than 2.14);
- none looks for libraries anywhere but relative to itself (`$ORIGIN`): nothing of the machine that built it;
- the library exports exactly the 39 names of `src/api/exports.txt` in `CLARUS_1`, and that list is exactly the `CLARUS_API` functions of `include/clarus.h`;
- the program and the module ask for the standard loader (`/lib64/ld-linux-x86-64.so.2`, `/lib/ld-linux-aarch64.so.1`), and look for the library in `$ORIGIN/../lib` and `$ORIGIN/../../lib`.

`zig build test` for Linux with `-Dspeechd`, a build that makes the package, then unpacks the package of this machine's architecture and runs what it holds natively, finding its library through its own `$ORIGIN` paths. The nightly build does so on x86-64 and on ARM64 Linux.

- `packaging/t_linux_module.zig`: the package's `sd_clarus`, with Speech Dispatcher's module library, goes through the protocol test of `tests/speechd/driver.c` (handshake and voices, marks, stop, pause, settings, characters and keys, spelling and punctuation, the configuration file) against the build's `clarus`.
- `packaging/t_linux_install.zig`: `install` into directories of the test's own, and what it put where; the installed `clarus` speaking as the build's; `pkg-config` reading the installed `clarus.pc`; nothing written outside `--prefix` and `--module-dir`; `--dry-run`, `--uninstall` and `DESTDIR`.
