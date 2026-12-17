#!/bin/bash
# dracut module: speech in the initramfs. Speakup, speakup_clarus and the sound drivers (with their
# firmware) go into the image, and speakup_clarus is loaded as the initramfs starts. Enabled by
# /etc/dracut.conf.d/speakup-clarus.conf (add_dracutmodules+=" speakup-clarus ").

check() {
	return 0
}

depends() {
	return 0
}

# The firmware of every driver built into the kernel under the given paths of its tree, one name a
# line. instmods takes a module's firmware from its file, which a built-in driver does not have; the
# kernel keeps what each declares in modules.builtin.modinfo (NUL-separated module.field=value)
# instead, and lists where each comes from in modules.builtin.
speakup_clarus_builtin_firmware() {
	local path
	[[ -r "$srcmods/modules.builtin" && -r "$srcmods/modules.builtin.modinfo" ]] || return 0
	tr '\0' '\n' < "$srcmods/modules.builtin.modinfo" |
		awk -F'=' 'NR == FNR { want[$0] = 1; next }
			{ split($1, k, "."); if (k[2] == "firmware" && (k[1] in want)) print substr($0, length($1) + 2) }' \
			<(for path; do grep "^kernel/$path" "$srcmods/modules.builtin"; done |
				sed 's|.*/||; s|\.ko$||; s|-|_|g' | sort -u) -
}

# Whether the kernel has a driver under the given path of its tree built in.
speakup_clarus_builtin_has() {
	[[ -r "$srcmods/modules.builtin" ]] && grep -q "^kernel/$1" "$srcmods/modules.builtin"
}

# Installs one firmware file from the first firmware directory that has it, compressed or not.
speakup_clarus_firmware() {
	local dir file
	for dir in $fw_dir; do
		for file in "$dir/$1" "$dir/$1.zst" "$dir/$1.xz"; do
			if [[ -f "$file" ]]; then
				inst_simple "$file"
				return 0
			fi
		done
	done
	return 0
}

installkernel() {
	local fw dir sof=0
	local -a files

	instmods speakup speakup_clarus
	# Every sound driver, as dracut's own modules take a class of drivers: in hostonly mode the host's,
	# otherwise all of them (a generic image). instmods brings the firmware each module declares.
	instmods "=sound"
	# What audio codecs sit on: a laptop's codec is often on an I2C or SPI controller (Intel's
	# LPSS, AMD's) or on SoundWire, with its reset and jack lines on the pin controller, and some
	# codecs are one function of a multi-function device whose core makes their device (Cirrus,
	# Wolfson, Intel's LPSS itself). No codec driver depends on these by symbol, so instmods never
	# brings them, and without them the card is not bound until the root file system's modules load.
	instmods "=drivers/i2c/busses" "=drivers/spi" "=drivers/soundwire" "=drivers/pinctrl" "=drivers/mfd"

	# The firmware of those drivers where the kernel has them built in.
	while read -r fw; do
		if [[ -n "$fw" ]]; then
			speakup_clarus_firmware "$fw"
		fi
	done < <(speakup_clarus_builtin_firmware sound/ drivers/i2c/busses/ drivers/spi/ drivers/soundwire/ drivers/pinctrl/ drivers/mfd/)

	# Sound Open Firmware's drivers load their DSP firmware and topologies without declaring them; a
	# probe without them would leave the card unbound for the whole session. Where SOF drivers are in
	# the image or built in, its firmware goes in too, from wherever each vendor keeps it (intel/sof*,
	# amd/sof*).
	if [[ -d "$initdir/lib/modules/$kernel/kernel/sound/soc/sof" || -d "$initdir/usr/lib/modules/$kernel/kernel/sound/soc/sof" ]]; then
		sof=1
	fi
	if speakup_clarus_builtin_has sound/soc/sof/; then
		sof=1
	fi
	if ((sof)); then
		for fw in $fw_dir; do
			for dir in "$fw"/*/sof*; do
				if [[ -d "$dir" ]]; then
					# files and the links SOF names many of them by
					mapfile -t files < <(find "$dir" -type f -o -type l)
					if ((${#files[@]})); then
						inst_multiple "${files[@]}"
					fi
				fi
			done
		done
	fi
	return 0
}

install() {
	inst_hook cmdline 01 "$moddir/speakup-clarus.sh"
	mkdir -p "$initdir/etc/modules-load.d"
	echo speakup_clarus > "$initdir/etc/modules-load.d/speakup-clarus.conf"
}
