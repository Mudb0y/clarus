#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only OR MIT
#
# install.sh [--uninstall]: installs speakup_clarus from the kernel source tree this script is in
# (Clarus's zig build kernel-src), as root:
#   - the DKMS package, built and installed for every kernel installed with its build tree (and, by
#     DKMS, for every kernel installed later); KERNELS="release..." names them instead;
#   - the handover unit for the init system found (systemd, OpenRC, or the plain script);
#   - the initramfs integration for the tool found (dracut, mkinitcpio, initramfs-tools), and a new
#     initramfs, so that speech starts in it.
# NixOS is set up by its module instead (port/linux-kernel/speakup/dist/nixos).
set -eu

root=$(cd "$(dirname "$0")/../../.." && pwd)
dist="$root/port/linux-kernel/speakup/dist"
version=$(sed -n 's/^#define DRV_VERSION "\(.*\)"$/\1/p' "$root/port/linux-kernel/speakup/main.c")
pkg=/usr/src/speakup-clarus-$version
say() { echo "install: $*"; }

[ "$(id -u)" = 0 ] || { echo "install: run as root" >&2; exit 1; }

regenerate() {
	if command -v dracut >/dev/null 2>&1; then
		say "dracut"; dracut -f --regenerate-all
	elif command -v mkinitcpio >/dev/null 2>&1; then
		say "mkinitcpio"; mkinitcpio -P
	elif command -v update-initramfs >/dev/null 2>&1; then
		say "update-initramfs"; update-initramfs -u -k all
	fi
}

if [ "${1:-}" = --uninstall ]; then
	dkms remove "speakup-clarus/$version" --all 2>/dev/null || true
	rm -rf "$pkg" /usr/lib/dracut/modules.d/90speakup-clarus /etc/dracut.conf.d/speakup-clarus.conf \
		/etc/initcpio/install/speakup-clarus /etc/initcpio/hooks/speakup-clarus \
		/etc/mkinitcpio.conf.d/speakup-clarus.conf /etc/initramfs-tools/hooks/speakup-clarus \
		/etc/initramfs-tools/scripts/init-top/speakup-clarus /usr/share/doc/speakup-clarus
	if [ -e /etc/systemd/system/speakup-clarus-handover.service ]; then
		systemctl disable speakup-clarus-handover.service 2>/dev/null || true
		rm -f /etc/systemd/system/speakup-clarus-handover.service
		[ -d /run/systemd/system ] && systemctl daemon-reload
	fi
	[ -e /etc/init.d/speakup-clarus-handover ] && { rc-update del speakup-clarus-handover default || true; rm -f /etc/init.d/speakup-clarus-handover; }
	rm -f /usr/local/sbin/speakup-clarus-handover
	regenerate
	say "speakup-clarus $version removed"
	exit 0
fi

# the module, by DKMS
command -v dkms >/dev/null 2>&1 || { echo "install: DKMS is needed (the dkms package)" >&2; exit 1; }
dkms remove "speakup-clarus/$version" --all >/dev/null 2>&1 || true
sh "$root/port/linux-kernel/tools/make-dkms.sh" "$version" "$pkg"
dkms add "speakup-clarus/$version"
# every kernel that has its build tree (its headers package), not only the one running: a kernel
# just installed is the next one booted, and in a chroot the running one is the host's
kernels=${KERNELS:-$(for b in /lib/modules/*/build; do [ -d "$b" ] && basename "$(dirname "$b")"; done)}
[ -n "$kernels" ] || { echo "install: no kernel has its headers installed (/lib/modules/*/build)" >&2; exit 1; }
for k in $kernels; do
	dkms install "speakup-clarus/$version" -k "$k"
done

# handing over, when the system starts its logins
# systemd: running it, or (in a chroot) installed as the init
if [ -d /run/systemd/system ] || [ "$(readlink -f /sbin/init 2>/dev/null)" = "$(readlink -f /usr/lib/systemd/systemd 2>/dev/null)" ]; then
	install -m 0644 "$dist/systemd/speakup-clarus-handover.service" /etc/systemd/system/
	[ -d /run/systemd/system ] && systemctl daemon-reload
	systemctl enable speakup-clarus-handover.service
	say "systemd unit speakup-clarus-handover.service enabled"
elif command -v rc-update >/dev/null 2>&1; then
	install -m 0755 "$dist/openrc/speakup-clarus-handover" /etc/init.d/
	rc-update add speakup-clarus-handover default
	say "OpenRC service speakup-clarus-handover added"
else
	install -m 0755 "$dist/sh/speakup-clarus-handover" /usr/local/sbin/
	say "run /usr/local/sbin/speakup-clarus-handover where your init system starts its logins"
fi

# speech in the initramfs
if command -v dracut >/dev/null 2>&1; then
	mkdir -p /usr/lib/dracut/modules.d/90speakup-clarus /etc/dracut.conf.d
	install -m 0755 "$dist/dracut/90speakup-clarus/"* /usr/lib/dracut/modules.d/90speakup-clarus/
	echo 'add_dracutmodules+=" speakup-clarus "' > /etc/dracut.conf.d/speakup-clarus.conf
elif command -v mkinitcpio >/dev/null 2>&1; then
	mkdir -p /etc/initcpio/install /etc/initcpio/hooks /etc/mkinitcpio.conf.d
	install -m 0644 "$dist/mkinitcpio/install/speakup-clarus" /etc/initcpio/install/
	install -m 0644 "$dist/mkinitcpio/hooks/speakup-clarus" /etc/initcpio/hooks/
	echo 'HOOKS+=(speakup-clarus)' > /etc/mkinitcpio.conf.d/speakup-clarus.conf
elif command -v update-initramfs >/dev/null 2>&1; then
	install -D -m 0755 "$dist/initramfs-tools/hooks/speakup-clarus" /etc/initramfs-tools/hooks/speakup-clarus
	install -D -m 0755 "$dist/initramfs-tools/scripts/init-top/speakup-clarus" \
		/etc/initramfs-tools/scripts/init-top/speakup-clarus
else
	say "no dracut, mkinitcpio or initramfs-tools: speakup_clarus loads with the system instead of in the initramfs"
fi
mkdir -p /usr/share/doc/speakup-clarus
install -m 0644 "$root/port/linux-kernel/speakup/DESIGN.md" "$root/port/linux-kernel/README" /usr/share/doc/speakup-clarus/
regenerate
say "speakup-clarus $version installed"
