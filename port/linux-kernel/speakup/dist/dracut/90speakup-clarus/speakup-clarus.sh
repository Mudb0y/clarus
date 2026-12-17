#!/bin/sh
# dracut's cmdline hook, the first to run: speech before anything else in the initramfs.
modprobe -q speakup_clarus
