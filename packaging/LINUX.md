# The Linux packages

`make dist-linux` makes the library, the command-line program and the Speech Dispatcher module for Linux at large: for x86-64 and ARM64, for any distribution with glibc 2.28 (2018) or later. A build made in the nix shell would not do: its programs ask for the nix store's loader and libc and run nowhere else.

## Installing one

Unpack the package and run its installer as root:

```sh
tar xzf clarus-linux-x86_64.tar.gz
sudo clarus/install.sh
```

That puts the library, its header and pkg-config file and `clarus` under `/usr/local`, and the module `sd_clarus` where Speech Dispatcher keeps its modules (what `pkg-config --variable=modulebindir speech-dispatcher` says, or else the usual directory that already holds modules such as `sd_espeak-ng`), with a `clarus.conf` of its settings, all commented out, in `/etc/speech-dispatcher/modules/` (one already there is kept). It then makes sure the dynamic loader finds the library: where the loader does not look in `/usr/local/lib` already (Fedora, for one), it adds `/etc/ld.so.conf.d/clarus.conf`, and runs `ldconfig`. Speech Dispatcher finds the module the next time it starts, unless its `speechd.conf` lists its modules itself, in which case the installer says which line to add. Then `spd-say -o clarus "Hello"`.

```
sudo clarus/install.sh --prefix /usr            elsewhere than /usr/local
clarus/install.sh --prefix ~/.local --no-module  for one user, without the module
sudo clarus/install.sh --uninstall               take it away again (with the options of the install)
clarus/install.sh --dry-run                      say what it would do
DESTDIR=/tmp/stage clarus/install.sh --prefix /usr   stage it for a distribution's package
clarus/install.sh --help                         all of it, and --libdir, --module-dir, --conf-dir
```

`--uninstall` keeps a `clarus.conf` that has been changed. The module needs Speech Dispatcher 0.12 or later, the first with the module library (`libspeechd_module.so.0`) that out-of-tree modules link against; the installer says so when it is missing.

Without installing anything, `clarus/bin/clarus` runs where it is unpacked.

## What a package holds

One directory, `clarus/`:

```
install.sh                  the installer (packaging/linux-install.sh)
bin/clarus                  the command-line program; finds the library in ../lib ($ORIGIN/../lib)
lib/libclarus.so.1          the library (soname libclarus.so.1), and the link libclarus.so for -lclarus
lib/pkgconfig/clarus.pc     for pkg-config, wherever the directory is put (${pcfiledir})
include/clarus.h
libexec/speech-dispatcher-modules/sd_clarus
                            the Speech Dispatcher module; finds the library beside it, in ../../lib,
                            and where the system keeps libraries
etc/speech-dispatcher/modules/clarus.conf
                            the module's settings, all commented out (speechd/clarus.conf)
LICENSE, NOTICE, notices/   the licences of the engine and of the data its languages are made from
```

To build against an unpacked package without installing it:

```sh
export PKG_CONFIG_PATH=/path/to/clarus/lib/pkgconfig
cc hello.c $(pkg-config --cflags --libs clarus) -Wl,-rpath,/path/to/clarus/lib
```

## Building

In `nix develop .#windows`, from the top of a checkout:

```
make dist-linux          build/release-linux-x86_64/clarus-linux-x86_64.tar.gz, and
                         build/release-linux-aarch64/clarus-linux-aarch64.tar.gz
make check-linux-dist    each package against this machine's build (below)
```

Each architecture is a build of its own (`build/<config>-linux-<arch>/`) by `zig cc -target <arch>-linux-gnu.2.28`: clang, with zig's stubs of glibc's libraries at that version, so that the result asks for nothing newer. The host tools are the host's (`HOSTCC`). The module (`speechd/build.sh BUILD_DIR SPEECHD`) is linked against the module library and headers of nixpkgs' `speechd-minimal` for that architecture (`CLARUS_SPEECHD_X86_64`, `CLARUS_SPEECHD_AARCH64`, which the shell sets). `LINUX_ARCHS` and `LINUX_GLIBC` choose other architectures or another glibc.

## What holds it

`packaging/linux-dist.sh` reads the build back with `readelf` before it packages anything, and makes no package unless:

- the library, the program and the module are code for the architecture;
- they need no library but glibc's (`libc.so.6`, `libm.so.6`, `libpthread.so.0`), the library's own (for the program and the module) and Speech Dispatcher's `libspeechd_module.so.0` (for the module);
- they ask glibc for no symbol version newer than 2.28, and for nothing of `GLIBC_PRIVATE` (the x86-64 library in fact asks for nothing newer than 2.14);
- none looks for libraries anywhere but relative to itself (`$ORIGIN`): nothing of the machine that built it;
- the library exports exactly the 39 names of `src/api/exports.txt` in `CLARUS_1` (`tools/dev/check-api-exports.sh`);
- the program and the module ask for the standard loader (`/lib64/ld-linux-x86-64.so.2`, `/lib/ld-linux-aarch64.so.1`), and look for the library in `$ORIGIN/../lib` and `$ORIGIN/../../lib`.

`make check-linux-dist` then runs what each package holds as it runs outside the nix shell: started by the loader of a glibc that is not the one it was built against (nixpkgs' glibc for that architecture), finding its library through its own `$ORIGIN` paths, and for ARM64 under `qemu-aarch64` (`packaging/linux-run.sh`).

- `port/win32/t_same_samples.sh`: the package's `clarus` speaks 16 texts, and each wave file has to equal the host build's byte for byte.
- `packaging/t_linux_module.sh`: the package's `sd_clarus`, with Speech Dispatcher's module library of its architecture, goes through the protocol test of `tests/speechd/driver.c` (handshake and voices, marks, stop, pause, settings, characters and keys, spelling and punctuation, the configuration file) against the host build's `clarus`. Under qemu the driver's time limits are ten times as long (`CLARUS_TEST_TIME_SCALE`).
- `packaging/t_linux_install.sh`, for the package of this machine's architecture: `install.sh` into directories of the test's own, and what it put where; the installed `clarus` speaking as the host build's; `pkg-config` reading the installed `clarus.pc`; a changed `clarus.conf` kept by a second install and by the uninstall; `--dry-run`, `--uninstall` and `DESTDIR`.
