#!/bin/bash
# dracut module: speech in the initramfs. Speakup, speakup_clarus and the sound drivers (with their
# firmware) go into the image, and speakup_clarus is loaded as the initramfs starts. Enabled by /etc/dracut.conf.d/speakup-clarus.conf
# (add_dracutmodules+=" speakup-clarus ").

check() {
	return 0
}

depends() {
	return 0
}

installkernel() {
	local fw dir

	instmods speakup speakup_clarus
	# Every sound driver, as dracut's own modules take a class of drivers: in hostonly mode the host's,
	# otherwise all of them (a generic image). instmods brings the firmware each module declares.
	instmods "=sound"
	# Sound Open Firmware's drivers load their DSP firmware and topologies without declaring them; a
	# probe without them would leave the card unbound for the whole session. Where SOF drivers are in
	# the image, its firmware goes in too, from wherever each vendor keeps it (intel/sof*, amd/sof*).
	if [[ -d "$initdir/lib/modules/$kernel/kernel/sound/soc/sof" || -d "$initdir/usr/lib/modules/$kernel/kernel/sound/soc/sof" ]]; then
		for fw in $fw_dir; do
			for dir in "$fw"/*/sof*; do
				if [[ -d "$dir" ]]; then
					inst_multiple $(find "$dir" -type f)
				fi
			done
		done
	fi
}

install() {
	inst_hook cmdline 01 "$moddir/speakup-clarus.sh"
	mkdir -p "$initdir/etc/modules-load.d"
	echo speakup_clarus > "$initdir/etc/modules-load.d/speakup-clarus.conf"
}
