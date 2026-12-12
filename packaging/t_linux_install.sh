#!/bin/sh
# t_linux_install.sh BUILD_DIR -- the installer of a Linux package: BUILD_DIR/clarus-linux-ARCH.tar.gz
# unpacked, and its install.sh run as a user runs it, into directories of the test's own. It checks
# that --dry-run changes nothing; what an install puts where; that the installed clarus finds the
# installed library and speaks as this machine's ($CLARUS_HOST_BUILD); that pkg-config reads the
# installed clarus.pc; that a second install and the uninstall keep a changed clarus.conf, and the
# uninstall takes an unchanged one; that --uninstall takes away the rest; and that DESTDIR puts it all
# under DESTDIR with the paths of the real places. Run as root, every install goes under a DESTDIR, so
# that the test never changes this machine's loader. `make check-linux-dist` runs it for the package
# of this machine's architecture ($CLARUS_LINUX_ARCH).
set -u
b=${1:?usage: t_linux_install.sh BUILD_DIR}
host=${CLARUS_HOST_BUILD:?CLARUS_HOST_BUILD names the build for this machine}
arch=${CLARUS_LINUX_ARCH:?CLARUS_LINUX_ARCH names the architecture of the package}
fail() { echo "FAIL: $*" >&2; exit 1; }
B=$(cd "$b" && pwd)
T=$B/tests/install
rm -rf "$T"
mkdir -p "$T" || exit 1
trap 'rm -rf "$T"' EXIT
tar xzf "$B/clarus-linux-$arch.tar.gz" -C "$T" || fail "the package does not unpack"
pkg=$T/clarus
R=
if [ "$(id -u)" = 0 ]; then R=$T/root; export DESTDIR="$R"; fi
P=$T/prefix
M=$T/modules
C=$T/conf
conf=$R$C/modules/clarus.conf
inst() { "$pkg/install.sh" --prefix "$P" --module-dir "$M" --conf-dir "$C" "$@" > "$T/out" 2>&1 ||
    fail "install.sh $*: $(cat "$T/out")"; }

inst --dry-run
[ ! -e "$R$P" ] && [ ! -e "$R$M" ] && [ ! -e "$R$C" ] || fail "install.sh --dry-run changed something"

inst
for f in bin/clarus lib/libclarus.so.1 lib/pkgconfig/clarus.pc include/clarus.h share/doc/clarus/LICENSE \
         share/doc/clarus/NOTICE share/doc/clarus/notices/LICENCES; do
    [ -f "$R$P/$f" ] || fail "install.sh did not install $P/$f"
done
[ "$(readlink "$R$P/lib/libclarus.so")" = libclarus.so.1 ] || fail "$P/lib/libclarus.so is not a link to libclarus.so.1"
cmp -s "$R$P/lib/libclarus.so.1" "$pkg/lib/libclarus.so.1" || fail "the installed library is not the package's"
[ -x "$R$M/sd_clarus" ] || fail "install.sh did not install the module in $M"
cmp -s "$conf" "$pkg/etc/speech-dispatcher/modules/clarus.conf" || fail "install.sh did not install clarus.conf"
[ "$(PKG_CONFIG_PATH=$R$P/lib/pkgconfig pkg-config --variable=libdir clarus)" = "$P/lib" ] &&
    [ "$(PKG_CONFIG_PATH=$R$P/lib/pkgconfig pkg-config --variable=includedir clarus)" = "$P/include" ] ||
    fail "pkg-config does not read the installed clarus.pc as $P"
if [ -z "$R" ]; then
    CLARUS_LINUX_ARCH=$arch packaging/linux-run.sh "$P/bin/clarus" -o "$T/i.wav" "Installed where it should be." ||
        fail "the installed clarus does not run"
    "$host/clarus" -o "$T/h.wav" "Installed where it should be." || fail "this machine's clarus does not run"
    cmp -s "$T/i.wav" "$T/h.wav" || fail "the installed clarus does not speak as this machine's"
fi

echo "SampleRate 22050" >> "$conf"
inst
grep -q '^SampleRate 22050$' "$conf" || fail "a second install replaced a changed clarus.conf"
inst --uninstall
for f in bin/clarus lib/libclarus.so.1 lib/libclarus.so lib/pkgconfig/clarus.pc include/clarus.h share/doc/clarus; do
    [ ! -e "$R$P/$f" ] && [ ! -L "$R$P/$f" ] || fail "install.sh --uninstall left $P/$f"
done
[ ! -e "$R$M/sd_clarus" ] || fail "install.sh --uninstall left the module"
grep -q '^SampleRate 22050$' "$conf" || fail "install.sh --uninstall took away a changed clarus.conf"
rm -f "$conf"
inst
inst --uninstall
[ ! -e "$conf" ] || fail "install.sh --uninstall left an unchanged clarus.conf"

D=$T/dest
DESTDIR=$D "$pkg/install.sh" --prefix /usr --module-dir /usr/lib/speech-dispatcher-modules \
    --conf-dir /etc/speech-dispatcher > "$T/out" 2>&1 || fail "DESTDIR=... install.sh: $(cat "$T/out")"
[ -f "$D/usr/lib/libclarus.so.1" ] && [ -x "$D/usr/lib/speech-dispatcher-modules/sd_clarus" ] &&
    [ -f "$D/etc/speech-dispatcher/modules/clarus.conf" ] || fail "DESTDIR=... install.sh put things elsewhere"
grep -q '^prefix=/usr$' "$D/usr/lib/pkgconfig/clarus.pc" || fail "DESTDIR found its way into clarus.pc"
echo "install.sh of the $arch package installs, keeps a changed clarus.conf, and uninstalls"
