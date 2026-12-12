#!/bin/sh
# linux-run.sh PROGRAM [ARGS...]
#
# Runs a program of a package of packaging/linux-dist.sh, built for the architecture
# CLARUS_LINUX_ARCH (x86_64 or aarch64), the way it runs outside the nix shell: started by a
# standard glibc loader (nixpkgs' glibc for that architecture, CLARUS_GLIBC_X86_64 or
# CLARUS_GLIBC_AARCH64, which `nix develop .#windows` sets), with the package's own library found
# through its $ORIGIN/../lib, under qemu-<arch> when the architecture is not this machine's.
# `make check-linux-dist` runs port/win32/t_same_samples.sh with it.
set -eu
arch=${CLARUS_LINUX_ARCH:?linux-run.sh: CLARUS_LINUX_ARCH names the architecture of the package}
case $arch in
x86_64)  glibc=${CLARUS_GLIBC_X86_64:-};  loader=ld-linux-x86-64.so.2 ;;
aarch64) glibc=${CLARUS_GLIBC_AARCH64:-}; loader=ld-linux-aarch64.so.1 ;;
*) echo "linux-run.sh: no way to run $arch programs" >&2; exit 125 ;;
esac
if [ -z "$glibc" ]; then
    echo "linux-run.sh: no glibc for $arch to run the program with (nix develop .#windows has one)" >&2
    exit 125
fi
if [ "$(uname -m)" = "$arch" ]; then
    exec "$glibc/lib/$loader" --library-path "$glibc/lib" "$@"
fi
exec "${QEMU:-qemu-$arch}" "$glibc/lib/$loader" --library-path "$glibc/lib" "$@"
