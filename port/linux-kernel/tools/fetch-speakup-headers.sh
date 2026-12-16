#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only OR MIT
#
# fetch-speakup-headers.sh KDIR [DIR]: Speakup's headers for the kernel KDIR builds for, which
# speakup_clarus needs (its drivers/accessibility/speakup/*.h) and a distribution's headers package
# does not carry. Run by the kernel source tree's Makefile (Clarus's zig build kernel-src) and by DKMS.
#
# A kernel source tree has them already, and then nothing is done. Otherwise they are taken from
# kernel.org, from the release KDIR is (`make kernelversion`: 7.3.8 for 7.3.8-arch1-1), over HTTPS
# from git.kernel.org's stable tree, into DIR/<version>/ (DIR is the tree's speakup-headers/ by
# default), where port/linux-kernel/speakup/Kbuild.speakup
# looks for them, under the release's number (7.3.8, or 7.4.0-rc2). Each release's headers are
# fetched once.
set -eu

kdir=${1:?usage: fetch-speakup-headers.sh KDIR [DIR]}
root=$(cd "$(dirname "$0")/../../.." && pwd)	# the tree: port/linux-kernel/tools/ is in it
into=${2:-$root/speakup-headers}

if [ -f "$kdir/drivers/accessibility/speakup/spk_priv.h" ]; then
	exit 0		# the kernel's own source tree
fi

full=$(make -s -C "$kdir" kernelversion 2>/dev/null) ||
	{ echo "fetch-speakup-headers: $kdir does not say which kernel it is (make kernelversion)" >&2; exit 1; }
# The upstream release: VERSION.PATCHLEVEL.SUBLEVEL, and -rcN for a release candidate. Anything else
# after it (EXTRAVERSION: -arch1, a distribution's) is the distribution's, not kernel.org's.
base=${full%%-*}
case "$full" in
*-rc[0-9]*) rc=-$(printf '%s' "${full#*-}" | sed 's/^\(rc[0-9]*\).*/\1/') ;;
*) rc= ;;
esac
version="$base$rc"
dest="$into/$version"
[ -f "$dest/spk_priv.h" ] && exit 0

# the release's tag: v7.3.8, v7.3 for 7.3.0, v7.4-rc2
case "$base" in
*.*.0) tag="v${base%.0}$rc" ;;
*) tag="v$base$rc" ;;
esac
repo=https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/plain/drivers/accessibility/speakup

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
curl -fsS "$repo/?h=$tag" -o "$tmp/list" ||
	{ echo "fetch-speakup-headers: cannot list Speakup's sources for $tag at kernel.org" >&2; exit 1; }
names=$(grep -o "speakup/[A-Za-z0-9_]*\.h?h=" "$tmp/list" | sed 's|speakup/||; s|?h=||' | sort -u)
[ -n "$names" ] || { echo "fetch-speakup-headers: no headers listed for $tag" >&2; exit 1; }
for name in $names; do
	curl -fsS "$repo/$name?h=$tag" -o "$tmp/$name" ||
		{ echo "fetch-speakup-headers: cannot fetch $name for $tag" >&2; exit 1; }
done
[ -f "$tmp/spk_priv.h" ] || { echo "fetch-speakup-headers: $tag has no spk_priv.h" >&2; exit 1; }
mkdir -p "$dest"
mv "$tmp"/*.h "$dest"/
echo "fetch-speakup-headers: Speakup's headers of Linux $tag in $dest"
