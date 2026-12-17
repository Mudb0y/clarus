#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only OR MIT
#
# run-matrix.sh SRC OUT KERNEL...: for each KERNEL, a directory as fetch-mainline.sh lays it out
# (vmlinuz, modules/, build/), builds speakup_clarus.ko and clarus_selftest.ko from SRC (a Clarus
# kernel source tree) against it with every warning an error, then boots it in QEMU (qemu-run.py)
# with the self-test, the feature scenario, the torture battery and the two panics. Each run's
# console and recording are kept in OUT/<kernel>/. Prints one line a run and exits non-zero if any
# failed. MATRIX_SCENARIOS="features torture" runs only those after the self-test ("" none).
set -u

src=${1:?usage: run-matrix.sh SRC OUT KERNEL...}
out=${2:?usage: run-matrix.sh SRC OUT KERNEL...}
shift 2
here=$(cd "$(dirname "$0")" && pwd)
failed=0

result() { printf '%-12s %-16s %s\n' "$1" "$2" "$3"; [ "$3" = ok ] || failed=1; }

# The compiler a kernel was built with: the one its Makefile names (gcc-15), or, where it names plain
# gcc, gcc-<the major version its configuration records> if there is one, else $MATRIX_CC (default
# gcc) with a warning.
compiler() {
	kd=$1
	grep -Eq '^CC[[:space:]]*=.*gcc-[0-9]+' "$kd/Makefile" && return 0
	major=$(sed -n 's/^CONFIG_GCC_VERSION=\([0-9]*\)[0-9][0-9][0-9][0-9]$/\1/p' "$kd/.config")
	if [ -n "$major" ] && command -v "gcc-$major" >/dev/null 2>&1; then
		echo "CC=gcc-$major"
	else
		echo "run-matrix: no gcc-$major for $kd; building with ${MATRIX_CC:-gcc}" >&2
		echo "CC=${MATRIX_CC:-gcc}"
	fi
}

for k in "$@"; do
	name=$(basename "$k")
	o="$out/$name"
	kd=$(readlink -f "$k/build")
	mkdir -p "$o"
	rm -rf "$o/src"
	cp -R "$src" "$o/src"
	cc=$(compiler "$kd")
	# a kernel built without Speakup: Speakup from its own source, as modules of their own, which
	# speakup_clarus is then linked against (KBUILD_EXTRA_SYMBOLS)
	preload=""
	extra=""
	if ! find -L "$k/modules" -name 'speakup.ko*' | grep -q .; then
		# shellcheck disable=SC2086
		if CC_FLAGS="$cc" sh "$here/build-speakup.sh" "$kd" "$o/speakup" > "$o/speakup-build.log" 2>&1; then
			preload="--preload $o/speakup/speakup.ko --preload $o/speakup/speakup_soft.ko"
			extra="KBUILD_EXTRA_SYMBOLS=$o/speakup/Module.symvers"
			result "$name" speakup "ok (built from its source)"
		else
			result "$name" speakup "FAILED to build Speakup (see $o/speakup-build.log)"
		fi
	fi
	# shellcheck disable=SC2086
	if ! make -C "$o/src" KDIR="$kd" KCFLAGS=-Werror $cc $extra -j"$(nproc)" > "$o/build.log" 2>&1 ||
	   [ ! -f "$o/src/clarus_selftest.ko" ]; then
		result "$name" build "FAILED (see $o/build.log)"
		continue
	fi
	result "$name" build "ok"
	have_speakup=$([ -f "$o/src/speakup_clarus.ko" ] && { find -L "$k/modules" -name 'speakup.ko*' | grep -q . || [ -n "$preload" ]; } && echo y || echo n)
	run() {	# run NAME SCRIPT [qemu-run options]
		n=$1; script=$2; shift 2
		if python3 "$here/qemu-run.py" --kernel "$k/vmlinuz" --modules "$(readlink -f "$k/modules")" \
		    --ko "$o/src/speakup_clarus.ko" --ko "$o/src/clarus_selftest.ko" --script "$here/scenarios/$script" \
		    --wav "$o/$n.wav" --log "$o/$n.log" $preload "$@" > "$o/$n.out" 2>&1; then
			echo ok
		else
			echo "FAILED (see $o/$n.log)"
		fi
	}
	r=$(run selftest selftest.script)
	if [ "$r" = ok ]; then
		grep -oE '[a-z]{2,3}-[A-Z][A-Za-z]+: [0-9]+ samples at [0-9]+ Hz, hash [0-9a-f]+' "$o/selftest.log" > "$o/selftest.txt"
		cmp -s "$o/selftest.txt" "$here/expected-selftest.txt" || r="FAILED (hashes differ: $o/selftest.txt)"
	fi
	result "$name" selftest "$r"
	if [ "$have_speakup" = n ]; then
		result "$name" speakup "skipped: this kernel has no Speakup"
		continue
	fi
	for sc in ${MATRIX_SCENARIOS-features torture panic-idle panic-speaking}; do
		case $sc in
		torture) result "$name" torture "$(run torture torture.script)" ;;
		*) result "$name" "$sc" "$(run "$sc" "$sc.script" --expect-panic --append panic_on_oops=1)" ;;
		esac
	done
done
exit $failed
