#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only OR MIT
#
# build-speakup.sh KDIR OUT: Speakup itself (speakup.ko and speakup_soft.ko), built from the source
# of the release KDIR is (fetched from git.kernel.org) as modules outside the kernel's tree, for a
# kernel built without it (Ubuntu's 5.10, for one), so that speakup_clarus can be tried on it.
set -eu

kdir=${1:?usage: build-speakup.sh KDIR OUT}
out=${2:?usage: build-speakup.sh KDIR OUT}
full=$(make -s -C "$kdir" kernelversion)
base=${full%%-*}
case "$base" in *.*.0) tag="v${base%.0}" ;; *) tag="v$base" ;; esac
repo=https://git.kernel.org/pub/scm/linux/kernel/git/stable/linux.git/plain/drivers/accessibility/speakup

mkdir -p "$out"
names=$(curl -fsS "$repo/?h=$tag" | grep -o "speakup/[A-Za-z0-9_.-]*?h=" | sed 's|speakup/||; s|?h=||' |
	grep -E '\.(c|h)$|^Makefile$|^makemapdata\.c$|^genmap\.c$' | sort -u)
for n in $names; do
	curl -fsS "$repo/$n?h=$tag" -o "$out/$n"
done
# the generated maps (mapdata.h, speakupmap.h) come from host programs of its own Makefile
# shellcheck disable=SC2086
make -C "$kdir" M="$out" CONFIG_SPEAKUP=m CONFIG_SPEAKUP_SYNTH_SOFT=m ${CC_FLAGS:-} modules > "$out/build.log" 2>&1 ||
	{ tail -20 "$out/build.log" >&2; exit 1; }
ls "$out"/speakup.ko "$out"/speakup_soft.ko
