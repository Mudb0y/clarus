#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only OR MIT
#
# make-dkms.sh VERSION DIR: the DKMS package of speakup_clarus, from the kernel source tree this
# script is in (Clarus's zig build kernel-src), laid out in DIR for /usr/src/speakup-clarus-VERSION.
# `dkms add DIR` then builds it for every installed kernel: before each build Speakup's headers for
# that kernel are fetched from kernel.org if its tree has none (fetch-speakup-headers.sh), and only
# speakup_clarus is built (not the self-test).
set -eu

version=${1:?usage: make-dkms.sh VERSION DIR}
out=${2:?usage: make-dkms.sh VERSION DIR}
root=$(cd "$(dirname "$0")/../../.." && pwd)

[ -f "$root/Kbuild.clarus" ] || { echo "make-dkms: $root is not a Clarus kernel source tree" >&2; exit 1; }
mkdir -p "$out"
out=$(cd "$out" && pwd)
# the tree, without what building it made or what this script makes
(cd "$root" && tar --exclude=./dkms --exclude=./speakup-headers --exclude='*.o' --exclude='*.ko' \
	--exclude='*.mod' --exclude='*.mod.c' --exclude='.*.cmd' --exclude=modules.order \
	--exclude=Module.symvers --exclude='*.log' -cf - .) | tar -C "$out" -xf -
cat > "$out/dkms.conf" <<CONF
# speakup_clarus for DKMS: Clarus's Speakup synthesizer (port/linux-kernel/README).
PACKAGE_NAME="speakup-clarus"
PACKAGE_VERSION="$version"
BUILT_MODULE_NAME[0]="speakup_clarus"
DEST_MODULE_LOCATION[0]="/updates/dkms"
PRE_BUILD="port/linux-kernel/tools/fetch-speakup-headers.sh \${kernel_source_dir}"
MAKE[0]="make -C \${kernel_source_dir} M=\${dkms_tree}/\${PACKAGE_NAME}/\${PACKAGE_VERSION}/build CLARUS_SELFTEST=n modules"
# Only for kernels with Speakup and ALSA's PCM, as Kconfig requires, and not for a kernel that has
# speakup_clarus already (make-kernel-patch.sh), which a module of its own would only shadow.
BUILD_EXCLUSIVE_CONFIG="CONFIG_SPEAKUP CONFIG_SND_PCM !CONFIG_SPEAKUP_SYNTH_CLARUS"
AUTOINSTALL="yes"
CONF
# DKMS runs PRE_BUILD as a program of the package, not through a shell
chmod +x "$out/port/linux-kernel/tools/"*.sh
echo "make-dkms: speakup-clarus $version in $out"
