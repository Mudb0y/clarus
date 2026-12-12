#!/bin/sh
# install.sh -- installs this package of Clarus @VERSION@ (@ARCH@ Linux): the library with its header and
# pkg-config file, the clarus program, and sd_clarus, the module of Speech Dispatcher.
#
#   sudo ./install.sh                  under /usr/local, the module where Speech Dispatcher keeps its own
#   sudo ./install.sh --prefix /usr
#   ./install.sh --prefix ~/.local --no-module
#   sudo ./install.sh --uninstall      takes away what an install with the same options put in place
#
# Where things go:
#   PREFIX/bin/clarus
#   LIBDIR/libclarus.so.1, libclarus.so   LIBDIR is PREFIX/lib unless --libdir says otherwise
#   LIBDIR/pkgconfig/clarus.pc
#   PREFIX/include/clarus.h
#   PREFIX/share/doc/clarus/              LICENSE, NOTICE, notices/
#   MODULEDIR/sd_clarus                   MODULEDIR is --module-dir, else what
#                                         `pkg-config --variable=modulebindir speech-dispatcher` says,
#                                         else the usual directory that holds Speech Dispatcher's modules
#   CONFDIR/modules/clarus.conf           the module's settings, all commented out; one already there
#                                         is kept. CONFDIR is --conf-dir, else /etc/speech-dispatcher
#
# Run as root, it then makes sure the dynamic loader finds LIBDIR, adding /etc/ld.so.conf.d/clarus.conf
# if it does not look there already, so that the module and other programs find the library. With
# DESTDIR set, everything goes under DESTDIR instead (to make a distribution's package) and the loader
# is left alone.
#
# Options:
#   --prefix DIR      default /usr/local
#   --libdir DIR      default PREFIX/lib
#   --module-dir DIR  where the module goes
#   --conf-dir DIR    Speech Dispatcher's configuration directory, default /etc/speech-dispatcher
#   --no-module       leave out the module and its settings
#   --uninstall       remove what an install with the same options put in place
#   -n, --dry-run     say what would be done, and do nothing
#   -h, --help        this text
set -eu
arch=@ARCH@
here=$(cd "$(dirname "$0")" && pwd)
prefix=/usr/local
libdir=
moddir=
confdir=/etc/speech-dispatcher
module=1
uninstall=
dry=
D=${DESTDIR:-}

say() { printf '%s\n' "$*"; }
die() { printf 'install.sh: %s\n' "$*" >&2; exit 1; }
usage() { sed -n '2,/^set -eu$/p' "$0" | sed -e '$d' -e 's/^# \{0,1\}//'; }
absolute() {   # a directory given as an option, made absolute (and ~ expanded, as in --prefix=~/.local)
    # shellcheck disable=SC2088  # a literal ~, which the shell left unexpanded
    case $1 in
    "~") printf '%s\n' "$HOME" ;;
    "~/"*) printf '%s/%s\n' "$HOME" "${1#"~/"}" ;;
    /*) printf '%s\n' "$1" ;;
    *) printf '%s/%s\n' "$(pwd)" "$1" ;;
    esac
}

while [ $# -gt 0 ]; do
    case $1 in
    --prefix|--libdir|--module-dir|--conf-dir)
        [ $# -ge 2 ] || die "$1 needs a directory"
        v=$(absolute "$2")
        case $1 in
        --prefix) prefix=$v ;; --libdir) libdir=$v ;; --module-dir) moddir=$v ;; --conf-dir) confdir=$v ;;
        esac
        shift 2 ;;
    --prefix=*) prefix=$(absolute "${1#*=}"); shift ;;
    --libdir=*) libdir=$(absolute "${1#*=}"); shift ;;
    --module-dir=*) moddir=$(absolute "${1#*=}"); shift ;;
    --conf-dir=*) confdir=$(absolute "${1#*=}"); shift ;;
    --no-module) module=; shift ;;
    --uninstall) uninstall=1; shift ;;
    -n|--dry-run) dry=1; shift ;;
    -h|--help) usage; exit 0 ;;
    *) die "unknown option $1 (install.sh --help lists them)" ;;
    esac
done
libdir=${libdir:-$prefix/lib}
docdir=$prefix/share/doc/clarus

[ "$(uname -m)" = "$arch" ] || die "this package is for $arch Linux, and this machine is $(uname -m)"
for f in bin/clarus lib/libclarus.so.1 include/clarus.h libexec/speech-dispatcher-modules/sd_clarus \
         etc/speech-dispatcher/modules/clarus.conf LICENSE NOTICE; do
    [ -e "$here/$f" ] || die "$here/$f is missing: install.sh runs from the unpacked package"
done

ldconfig=$(command -v ldconfig 2>/dev/null || echo /sbin/ldconfig)
root=
[ "$(id -u)" = 0 ] && root=1

# Where Speech Dispatcher looks for its modules.
find_module_dir() {
    if command -v pkg-config >/dev/null 2>&1 && d=$(pkg-config --variable=modulebindir speech-dispatcher 2>/dev/null) &&
        [ -n "$d" ]; then
        printf '%s\n' "$d"; return 0
    fi
    for d in "/usr/lib/$arch-linux-gnu/speech-dispatcher-modules" /usr/lib/speech-dispatcher-modules \
             /usr/lib64/speech-dispatcher-modules /usr/libexec/speech-dispatcher-modules \
             /usr/local/lib/speech-dispatcher-modules /usr/local/libexec/speech-dispatcher-modules; do
        if [ -d "$d" ] && ls "$d"/sd_* >/dev/null 2>&1; then printf '%s\n' "$d"; return 0; fi
    done
    return 1
}
if [ -n "$module" ] && [ -z "$moddir" ]; then
    if ! moddir=$(find_module_dir); then
        say "Speech Dispatcher's module directory was not found (pkg-config does not know speech-dispatcher,"
        say "and none of the usual directories holds modules), so the module is left out; --module-dir names it."
        module=
    fi
fi

# The nearest directory that exists, of DIR or its parents, has to be writable.
check_writable() {
    [ -z "$dry" ] || return 0
    d=$D$1
    while [ ! -d "$d" ]; do d=$(dirname "$d"); done
    [ -w "$d" ] || die "$d is not writable: run install.sh as root (sudo ./install.sh), or give --prefix"
}

run() { if [ -n "$dry" ]; then say "  would run: $*"; else "$@"; fi; }
put() {   # put MODE FILE DEST
    say "  $3"
    [ -n "$dry" ] || install -D -m "$1" "$2" "$D$3"
}
take() {  # take PATH...
    for p in "$@"; do
        if [ -e "$D$p" ] || [ -L "$D$p" ]; then say "  $p"; [ -n "$dry" ] || rm -rf "$D$p"; fi
    done
}
doing() { if [ -n "$dry" ]; then say "Would $1"; else say "$2"; fi; }
loader_finds() { "$ldconfig" -p 2>/dev/null | grep -F -q "=> $libdir/libclarus.so.1"; }
pc_file() {
    cat <<EOF
prefix=$prefix
includedir=$prefix/include
libdir=$libdir

Name: clarus
Description: Clarus formant text-to-speech engine
Version: @VERSION@
Libs: -L\${libdir} -lclarus
Cflags: -I\${includedir}
EOF
}
ldconf=/etc/ld.so.conf.d/clarus.conf

if [ -n "$uninstall" ]; then
    doing "remove Clarus from $prefix${D:+ (under $D)}:" "Removing Clarus from $prefix${D:+ (under $D)}:"
    for p in "$prefix/bin/clarus" "$libdir/libclarus.so.1" "$libdir/libclarus.so" "$libdir/pkgconfig/clarus.pc" \
             "$prefix/include/clarus.h" "$docdir"; do
        [ ! -e "$D$p" ] && [ ! -L "$D$p" ] || check_writable "$(dirname "$p")"
    done
    take "$prefix/bin/clarus" "$libdir/libclarus.so.1" "$libdir/libclarus.so" "$libdir/pkgconfig/clarus.pc" \
         "$prefix/include/clarus.h" "$docdir"
    if [ -n "$module" ]; then
        take "$moddir/sd_clarus"
        conf=$confdir/modules/clarus.conf
        if [ -e "$D$conf" ]; then
            if cmp -s "$D$conf" "$here/etc/speech-dispatcher/modules/clarus.conf"; then
                take "$conf"
            else
                say "  (kept $conf, which has been changed)"
            fi
        fi
    fi
    if [ -z "$D" ] && [ -n "$root" ]; then
        if [ -f "$ldconf" ] && [ "$(cat "$ldconf")" = "$libdir" ]; then take "$ldconf"; fi
        run "$ldconfig"
    fi
    exit 0
fi

check_writable "$prefix"
check_writable "$libdir"
[ -z "$module" ] || { check_writable "$moddir"; check_writable "$confdir"; }

doing "install Clarus @VERSION@ into $prefix${D:+ (under $D)}:" "Installing Clarus @VERSION@ into $prefix${D:+ (under $D)}:"
put 755 "$here/bin/clarus" "$prefix/bin/clarus"
put 755 "$here/lib/libclarus.so.1" "$libdir/libclarus.so.1"
say "  $libdir/libclarus.so"
[ -n "$dry" ] || ln -sfn libclarus.so.1 "$D$libdir/libclarus.so"
say "  $libdir/pkgconfig/clarus.pc"
if [ -z "$dry" ]; then
    mkdir -p "$D$libdir/pkgconfig"
    pc_file > "$D$libdir/pkgconfig/clarus.pc"
    chmod 644 "$D$libdir/pkgconfig/clarus.pc"
fi
put 644 "$here/include/clarus.h" "$prefix/include/clarus.h"
put 644 "$here/LICENSE" "$docdir/LICENSE"
put 644 "$here/NOTICE" "$docdir/NOTICE"
for n in "$here"/notices/*; do
    put 644 "$n" "$docdir/notices/$(basename "$n")"
done
if [ -n "$module" ]; then
    put 755 "$here/libexec/speech-dispatcher-modules/sd_clarus" "$moddir/sd_clarus"
    conf=$confdir/modules/clarus.conf
    if [ -e "$D$conf" ]; then
        say "  (kept $conf, which is already there)"
    else
        put 644 "$here/etc/speech-dispatcher/modules/clarus.conf" "$conf"
    fi
fi

# The loader: as root, make sure it finds the library (the module needs it to).
if [ -z "$D" ] && [ -z "$dry" ]; then
    if [ -n "$root" ]; then
        "$ldconfig"
        if ! loader_finds; then
            say "  $ldconf, so that the loader looks in $libdir"
            printf '%s\n' "$libdir" > "$ldconf"
            "$ldconfig"
        fi
    elif ! loader_finds; then
        say "The loader does not look in $libdir: clarus finds the library by itself, but other programs"
        say "need LD_LIBRARY_PATH=$libdir (an install as root sets the loader up)."
    fi
fi

if [ -z "$D" ] && [ -z "$dry" ] && command -v pkg-config >/dev/null 2>&1 &&
    [ "$(pkg-config --variable=libdir clarus 2>/dev/null || true)" != "$libdir" ]; then
    say "pkg-config does not look in $libdir/pkgconfig: PKG_CONFIG_PATH=$libdir/pkgconfig makes it."
fi

if [ -n "$module" ] && [ -z "$D" ] && [ -z "$dry" ]; then
    if ! "$ldconfig" -p 2>/dev/null | grep -q 'libspeechd_module\.so\.0 '; then
        say "Speech Dispatcher's module library (libspeechd_module.so.0, from Speech Dispatcher 0.12 or"
        say "later) was not found: the module cannot run until it is installed."
    fi
    if [ -f "$confdir/speechd.conf" ] && grep -q '^[[:space:]]*AddModule' "$confdir/speechd.conf" &&
        ! grep -q '^[[:space:]]*AddModule[[:space:]]*"clarus"' "$confdir/speechd.conf"; then
        say "$confdir/speechd.conf lists its modules itself; add this line to it to use Clarus:"
        say '  AddModule "clarus" "sd_clarus" "clarus.conf"'
    else
        say "Speech Dispatcher finds the module when it next starts; spd-say -o clarus \"Hello\" tries it."
    fi
fi
