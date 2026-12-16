#!/bin/bash
# dracut module: speech in the initramfs. Speakup, speakup_clarus and the sound drivers this
# machine uses (with their firmware, which instmods brings) go into the image, and speakup_clarus
# is loaded as the initramfs starts. Enabled by /etc/dracut.conf.d/speakup-clarus.conf
# (add_dracutmodules+=" speakup-clarus ").

check() {
	return 0
}

depends() {
	return 0
}

# the driver of every sound card present, and every sound module loaded (codecs, SOF, SoundWire)
sound_modules() {
	for m in /sys/class/sound/card*/device/driver/module; do
		[ -e "$m" ] && basename "$(readlink -f "$m")"
	done
	[ -r /proc/modules ] && awk '$1 ~ /^(snd|soundwire|soundcore)/ { print $1 }' /proc/modules
}

installkernel() {
	instmods speakup speakup_clarus
	# shellcheck disable=SC2046
	instmods $(sound_modules | sort -u)
}

install() {
	inst_hook cmdline 01 "$moddir/speakup-clarus.sh"
	mkdir -p "$initdir/etc/modules-load.d"
	echo speakup_clarus > "$initdir/etc/modules-load.d/speakup-clarus.conf"
}
