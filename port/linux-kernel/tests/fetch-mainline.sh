#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only OR MIT
#
# fetch-mainline.sh VERSION DIR: a stock build of upstream Linux VERSION (7.3.9, 7.4-rc7, 5.10.276)
# from Ubuntu's mainline kernel archive (kernel.ubuntu.com/mainline), unpacked into DIR:
#   DIR/vmlinuz       the kernel
#   DIR/modules/      its modules (/lib/modules/RELEASE)
#   DIR/build/        its headers, for building modules against it (KDIR)
# for testing speakup_clarus on that kernel (qemu-run.py). Needs curl, ar (binutils), tar and depmod.
set -eu

version=${1:?usage: fetch-mainline.sh VERSION DIR}
dir=${2:?usage: fetch-mainline.sh VERSION DIR}
base=https://kernel.ubuntu.com/mainline/v$version/amd64

mkdir -p "$dir/debs" "$dir/root"
index=$(curl -fsSL "$base/")
debs=$(printf '%s' "$index" | grep -o 'href="linux-[^"]*\.deb"' | sed 's/href="//; s/"$//' |
	grep -E '^linux-(headers-[^_]*_[^_]*_all|headers-.*-generic_|image-unsigned-.*-generic_|modules-.*-generic_)' | sort -u)
[ -n "$debs" ] || { echo "fetch-mainline: no packages for $version at $base" >&2; exit 1; }
for d in $debs; do
	# to a name of its own first, so that an interrupted download is never taken for a whole one
	[ -f "$dir/debs/$d" ] || { curl -fsSL "$base/$d" -o "$dir/debs/$d.part" && mv "$dir/debs/$d.part" "$dir/debs/$d"; }
	(cd "$dir/debs" && rm -rf x && mkdir x && cd x && ar x "../$d" &&
		tar -xf data.tar* -C "$dir/root")
	rm -rf "$dir/debs/x"
done
# /lib/modules, or /usr/lib/modules in the packages of a merged /usr
mods=lib/modules
[ -d "$dir/root/$mods" ] || mods=usr/lib/modules
release=$(ls "$dir/root/$mods" | head -1)
[ -n "$release" ] || { echo "fetch-mainline: no modules in the packages for $version" >&2; exit 1; }
# the module index a package's installation would make (depmod); kmod looks in lib/modules
[ -e "$dir/root/lib" ] || ln -s usr/lib "$dir/root/lib"
depmod -b "$dir/root" "$release"
ln -sfn "root/boot/vmlinuz-$release" "$dir/vmlinuz"
ln -sfn "root/$mods/$release" "$dir/modules"
ln -sfn "root/usr/src/linux-headers-$release" "$dir/build"
echo "fetch-mainline: Linux $version ($release) in $dir"
