#!/bin/sh
# t_linux_module.sh BUILD_DIR -- the Speech Dispatcher module of a Linux package (packaging/linux-dist.sh),
# BUILD_DIR/dist/libexec/speech-dispatcher-modules/sd_clarus, driven over its protocol by
# tests/speechd/driver.c as tests/speechd/t_module.sh drives the module of this machine's build, and
# held against this machine's clarus ($CLARUS_HOST_BUILD). The module runs as it would on another
# system: started by a standard glibc loader through packaging/linux-run.sh (under qemu when the
# package is for another architecture, $CLARUS_LINUX_ARCH), with Speech Dispatcher's module library
# of that architecture ($CLARUS_LINUX_SPEECHD) and its own libclarus.so.1 found through
# $ORIGIN/../../lib. `make check-linux-dist` runs it.
set -u
b=${1:?usage: t_linux_module.sh BUILD_DIR}
host=${CLARUS_HOST_BUILD:?CLARUS_HOST_BUILD names the build for this machine}
arch=${CLARUS_LINUX_ARCH:?CLARUS_LINUX_ARCH names the architecture of the package}
speechd=${CLARUS_LINUX_SPEECHD:?CLARUS_LINUX_SPEECHD names a Speech Dispatcher of that architecture}
fail() { echo "FAIL: $*" >&2; exit 1; }
top=$(pwd)
B=$(cd "$b" && pwd)
mod=$B/dist/libexec/speech-dispatcher-modules/sd_clarus
[ -x "$mod" ] || fail "there is no $mod"
T=$B/tests/module
rm -rf "$T"
mkdir -p "$T" || exit 1
trap 'rm -rf "$T"' EXIT
${CC:-cc} -std=c11 -D_POSIX_C_SOURCE=200809L -O1 tests/speechd/driver.c -o "$T/driver" || fail "the driver does not build"
# What the driver starts: the packaged module, the way linux-run.sh runs it.
cat > "$T/sd_clarus" <<EOF
#!/bin/sh
CLARUS_LINUX_ARCH='$arch' CLARUS_LINUX_LIBRARY_PATH='$speechd/lib' exec '$top/packaging/linux-run.sh' '$mod' "\$@"
EOF
chmod +x "$T/sd_clarus"
# Under qemu the module is many times slower than a native one, and so are its answers: the driver's
# time limits are made ten times as long.
scale=1
[ "$(uname -m)" = "$arch" ] || scale=10
CLARUS_TEST_TIME_SCALE=$scale "$T/driver" "$T/sd_clarus" "$host/clarus" "$T" || fail "the module of the $arch package"
echo "the module of the $arch package speaks as this machine's clarus"
