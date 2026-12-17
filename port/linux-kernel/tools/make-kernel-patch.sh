#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only OR MIT
#
# make-kernel-patch.sh LINUX_TREE: puts speakup_clarus into a Linux source tree, beside Speakup's
# other synthesizers, from the kernel source tree this script is in (Clarus's zig build kernel-src).
# Set CONFIG_SPEAKUP_SYNTH_CLARUS to y, with Speakup, ALSA's PCM and the sound card's driver built
# in too, and speech starts with Speakup, before any initramfs; m builds it as a module.
#
# make-kernel-patch.sh --remove LINUX_TREE: takes it out again, leaving the tree as it was.
# make-kernel-patch.sh --diff LINUX_TREE [PATCH]: writes the change as a patch for that tree (to
#   PATCH, or standard output) without changing the tree: apply it with patch -p1 in the tree.
# make-kernel-patch.sh --check CONFIG: says what a kernel configuration (a .config) lacks.
# make-kernel-patch.sh --builtin LINUX_TREE: sets the tree's .config to start speech with Speakup:
#   speakup_clarus, Speakup, ALSA and every sound driver on a bus the kernel enumerates built in
#   (PCI, USB, HD Audio, ASoC's platforms and codecs, virtio), with what their codecs sit on (I2C,
#   SPI and pin controllers, SoundWire, multi-function cores): the drivers speakup_clarus's
#   initramfs integrations take, built in instead. ISA drivers stay as they are, since built in
#   they probe I/O ports at every boot. Run make olddefconfig after it (with the build's own flags,
#   LLVM=1 for Clang), which keeps as a module whatever depends on a module outside these, such as
#   a GPU's HDMI audio.
#
# Any kernel from 5.10 on (Speakup has been in drivers/accessibility/speakup since then). The tree
# gains a directory and two lines, each found by what it says, not by where it is:
#   drivers/accessibility/speakup/clarus/   the sources, their Kbuild and their Kconfig entry
#                                           (SPEAKUP_SYNTH_CLARUS, depending on SPEAKUP itself)
#   drivers/accessibility/speakup/Kconfig   one line sourcing that Kconfig: before Speakup's
#                                           "endif # SPEAKUP" where it has one, else before its
#                                           endmenu, else at its end; since the entry depends on
#                                           SPEAKUP, any of those places is right
#   drivers/accessibility/speakup/Makefile  one line, obj-$(CONFIG_SPEAKUP_SYNTH_CLARUS) += clarus/
# Each line is marked, so running it again changes nothing but the sources, and --remove finds
# exactly what it added. What differs between kernel versions in the C itself is handled there, by
# LINUX_VERSION_CODE.
set -eu

marker='# speakup_clarus: Clarus port/linux-kernel/tools/make-kernel-patch.sh'
source_line='source "drivers/accessibility/speakup/clarus/Kconfig"'
obj_line='obj-$(CONFIG_SPEAKUP_SYNTH_CLARUS) += clarus/'
root=$(cd "$(dirname "$0")/../../.." && pwd)

usage() {
	echo "usage: make-kernel-patch.sh LINUX_TREE | --remove LINUX_TREE | --diff LINUX_TREE [PATCH] | --check CONFIG | --builtin LINUX_TREE" >&2
	exit 2
}

check_config() {
	config=$1
	value() { sed -n "s/^CONFIG_$1=\(.*\)$/\1/p" "$config"; }
	missing=0
	for opt in SPEAKUP SND SND_PCM SPEAKUP_SYNTH_CLARUS; do
		v=$(value $opt)
		case "$v" in
		y) echo "CONFIG_$opt=y" ;;
		m) echo "CONFIG_$opt=m: speech starts only once the initramfs loads it (y for the first moments)"; missing=1 ;;
		*) echo "CONFIG_$opt is not set: it must be y (or m, from the initramfs on)"; missing=1 ;;
		esac
	done
	drivers=$(grep -E '^CONFIG_SND_(HDA_INTEL|SOC_SOF_PCI|USB_AUDIO|HDA_CODEC_[A-Z0-9_]+)=' "$config" || true)
	if [ -z "$drivers" ]; then
		echo "no sound card driver is set: the card's (CONFIG_SND_HDA_INTEL, CONFIG_SND_SOC_SOF_PCI, ...) must be y"
		missing=1
	else
		echo "$drivers" | sed 's/^/  sound driver: /'
		echo "$drivers" | grep -q '=m$' && { echo "  (a sound driver that is m speaks only once the initramfs loads it)"; missing=1; }
	fi
	grep -q '^CONFIG_EXTRA_FIRMWARE=""' "$config" &&
		echo "CONFIG_EXTRA_FIRMWARE is empty: a built-in driver that needs firmware (SOF, some codecs) takes it from the initramfs, which speakup_clarus's initramfs integrations fill; a kernel booted without an initramfs needs it there"
	return $missing
}

# remove_from SPEAKUP_DIR: what add_to added, and the inline entry earlier versions of this script
# wrote into Speakup's Kconfig, so that a tree they patched is brought up to date too
remove_from() {
	sp=$1
	rm -rf "$sp/clarus"
	awk -v marker="$marker" -v src="$source_line" '
		$0 == marker { skip = 1; next }
		skip && $0 == src { skip = 0; next }
		{ skip = 0 }
		/^config SPEAKUP_SYNTH_CLARUS$/ { old = 1; next }
		old && /^(config|menuconfig|endif|endmenu|if|source|menu|choice|comment)/ { old = 0 }
		old { next }
		{ print }' "$sp/Kconfig" > "$sp/Kconfig.clarus-new"
	mv "$sp/Kconfig.clarus-new" "$sp/Kconfig"
	awk -v marker="$marker" -v obj="$obj_line" '
		$0 == marker { skip = 1; next }
		skip && $0 == obj { skip = 0; next }
		{ skip = 0 }
		$0 == obj { next }
		{ print }' "$sp/Makefile" > "$sp/Makefile.clarus-new"
	mv "$sp/Makefile.clarus-new" "$sp/Makefile"
}

# add_to SPEAKUP_DIR: the sources and the two lines
add_to() {
	sp=$1
	remove_from "$sp"
	mkdir -p "$sp/clarus"
	(cd "$root" && tar --exclude=./dkms --exclude=./speakup-headers --exclude='*.o' --exclude='*.ko' \
		--exclude='*.mod' --exclude='*.mod.c' --exclude='.*.cmd' --exclude=modules.order \
		--exclude=Module.symvers --exclude='*.log' --exclude=./Makefile --exclude=./Kbuild -cf - .) |
		tar -C "$sp/clarus" -xf -

	cat > "$sp/clarus/Kbuild" <<'KBUILD'
# SPDX-License-Identifier: GPL-2.0-only OR MIT
# speakup_clarus in the kernel's tree (port/linux-kernel/tools/make-kernel-patch.sh of Clarus):
# the engine (Kbuild.clarus) and the synthesizer (port/linux-kernel/speakup/Kbuild.speakup).
# $(src) is this directory's path from the tree's top before Linux 6.10, an absolute path since.
CLARUS_DIR := $(if $(filter /%,$(src)),$(src),$(srctree)/$(src))
CLARUS_PREFIX :=
include $(CLARUS_DIR)/Kbuild.clarus
ccflags-y += $(CLARUS_CFLAGS)
SPEAKUP_SRC := $(srctree)/drivers/accessibility/speakup
SPEAKUP_CLARUS_BUILD := $(CONFIG_SPEAKUP_SYNTH_CLARUS)
include $(CLARUS_DIR)/port/linux-kernel/speakup/Kbuild.speakup
KBUILD

	cat > "$sp/clarus/Kconfig" <<'KCONFIG'
# SPDX-License-Identifier: GPL-2.0-only OR MIT
# speakup_clarus (port/linux-kernel/tools/make-kernel-patch.sh of Clarus)
config SPEAKUP_SYNTH_CLARUS
	tristate "Clarus, through the sound card"
	depends on SPEAKUP && SND_PCM && !CPU_BIG_ENDIAN
	help
	  Speaks with Clarus, a text-to-speech engine compiled into the
	  driver, through the first sound card ALSA can play on. Built in,
	  with Speakup, SND_PCM and the card's driver built in too, it
	  speaks from the moment Speakup starts, before any initramfs, and
	  a kernel panic too. It hands the card to userspace when Speakup
	  chooses another synthesizer or 1 is written to
	  /sys/module/speakup_clarus/parameters/handover.

	  To compile it as a module, choose M: it is then speakup_clarus.
KCONFIG

	awk -v marker="$marker" -v src="$source_line" '
		{ line[++n] = $0 }
		/^endif[ \t]*#[ \t]*SPEAKUP[ \t]*$/ && !at { at = n }
		/^endmenu/ { menu = n }
		END {
			if (!at) at = menu
			for (i = 1; i <= n; i++) {
				if (i == at) { print marker; print src }
				print line[i]
			}
			if (!at) { print marker; print src }
		}' "$sp/Kconfig" > "$sp/Kconfig.clarus-new"
	mv "$sp/Kconfig.clarus-new" "$sp/Kconfig"
	printf '%s\n%s\n' "$marker" "$obj_line" >> "$sp/Makefile"
}

# builtin_config LINUX_TREE: what --builtin does
builtin_config() {
	tree=$1
	[ -f "$tree/.config" ] && [ -x "$tree/scripts/config" ] ||
		{ echo "make-kernel-patch: $tree has no .config or scripts/config" >&2; exit 1; }
	grep -q '^CONFIG_SPEAKUP_SYNTH_CLARUS=' "$tree/.config" || grep -q '^# CONFIG_SPEAKUP_SYNTH_CLARUS is not set' "$tree/.config" ||
		[ -f "$tree/drivers/accessibility/speakup/clarus/Kconfig" ] ||
		{ echo "make-kernel-patch: $tree has no speakup_clarus: run make-kernel-patch.sh $tree first" >&2; exit 1; }
	# the symbols the directories' Kconfig files define (sound/pci held HD Audio before Linux 6.17)
	syms=$(for d in sound/pci sound/hda sound/usb sound/soc sound/virtio sound/x86 \
			drivers/i2c/busses drivers/spi drivers/soundwire drivers/pinctrl drivers/mfd; do
		[ -d "$tree/$d" ] && find "$tree/$d" -name 'Kconfig*' -exec \
			sed -n 's/^[[:space:]]*\(menu\)\{0,1\}config[[:space:]]\{1,\}\([A-Za-z0-9_]\{1,\}\).*/\2/p' {} +
	done | sort -u)
	set -- -e SOUND -e SND -e SND_PCM -e SPEAKUP -e SPEAKUP_SYNTH_CLARUS
	n=0
	for s in $syms; do
		if grep -q "^CONFIG_$s=m\$" "$tree/.config"; then
			set -- "$@" -e "$s"
			n=$((n + 1))
		fi
	done
	# --keep-case: scripts/config upper-cases names otherwise, and some are mixed (SND_SOC_AMD_ACP6x)
	(cd "$tree" && ./scripts/config --file .config --keep-case "$@")
	echo "make-kernel-patch: $n modules of sound and what codecs sit on set to y in $tree/.config, with Speakup, ALSA and speakup_clarus; run make olddefconfig next"
}

speakup_of() {
	sp="$1/drivers/accessibility/speakup"
	[ -f "$sp/spk_priv.h" ] && [ -f "$sp/Kconfig" ] && [ -f "$sp/Makefile" ] ||
		{ echo "make-kernel-patch: $1 has no drivers/accessibility/speakup (Linux 5.10 or later)" >&2; exit 1; }
	echo "$sp"
}

case "${1:-}" in
--check)
	[ $# -eq 2 ] || usage
	check_config "$2"
	;;
--builtin)
	[ $# -eq 2 ] || usage
	builtin_config "$2"
	;;
--remove)
	[ $# -eq 2 ] || usage
	sp=$(speakup_of "$2")
	remove_from "$sp"
	echo "make-kernel-patch: speakup_clarus removed from $2"
	;;
--diff)
	[ $# -eq 2 ] || [ $# -eq 3 ] || usage
	sp=$(speakup_of "$2")
	[ -f "$root/Kbuild.clarus" ] || { echo "make-kernel-patch: $root is not a Clarus kernel source tree" >&2; exit 1; }
	tmp=$(mktemp -d)
	trap 'rm -rf "$tmp"' EXIT
	rel=drivers/accessibility/speakup
	mkdir -p "$tmp/a/$rel" "$tmp/b/$rel"
	cp -R "$sp/." "$tmp/a/$rel/"
	remove_from "$tmp/a/$rel"          # the tree as it would be without speakup_clarus
	cp -R "$tmp/a/$rel/." "$tmp/b/$rel/"
	add_to "$tmp/b/$rel"
	out=${3:-/dev/stdout}
	(cd "$tmp" && diff -ruN a b) > "$out" || [ $? -eq 1 ]
	[ "$out" = /dev/stdout ] || echo "make-kernel-patch: $out (patch -p1 in $2)" >&2
	;;
-*)
	usage
	;;
?*)
	[ $# -eq 1 ] || usage
	sp=$(speakup_of "$1")
	[ -f "$root/Kbuild.clarus" ] || { echo "make-kernel-patch: $root is not a Clarus kernel source tree" >&2; exit 1; }
	add_to "$sp"
	echo "make-kernel-patch: speakup_clarus in $sp/clarus; set CONFIG_SPEAKUP_SYNTH_CLARUS (make menuconfig: Device Drivers, Accessibility, Speakup)"
	;;
*)
	usage
	;;
esac
