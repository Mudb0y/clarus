#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only OR MIT
"""wav-speech.py FILE [OFFSET]: where the recording QEMU made (qemu-run.py --wav) has sound, as
intervals in seconds since the recording began (OFFSET added, to put them on the console's clock),
with each one's peak. QEMU may not finish the file's header, so the data is found by hand."""
import struct, sys

def samples(path):
    b = open(path, "rb").read()
    i = b.find(b"fmt ")
    _, channels, rate = struct.unpack("<HHI", b[i + 8:i + 16])
    d = b.find(b"data") + 8
    pcm = b[d:len(b) - (len(b) - d) % (2 * channels)]
    s = struct.unpack("<%dh" % (len(pcm) // 2), pcm)
    return s[0::channels], rate

def intervals(path, offset=0.0, threshold=200, gap=0.25):
    left, rate = samples(path)
    win = rate // 50
    out, start, peak, quiet = [], None, 0, 0
    for k in range(0, len(left) - win, win):
        seg = left[k:k + win]
        loud = max(abs(x) for x in seg) > threshold
        t = k / rate
        if loud:
            if start is None:
                start, peak = t, 0
            peak = max(peak, max(abs(x) for x in seg))
            quiet = 0
        elif start is not None:
            quiet += win / rate
            if quiet >= gap:
                out.append((start + offset, t - quiet + offset, peak))
                start = None
    if start is not None:
        out.append((start + offset, len(left) / rate + offset, peak))
    return out, len(left) / rate

if __name__ == "__main__":
    iv, total = intervals(sys.argv[1], float(sys.argv[2]) if len(sys.argv) > 2 else 0.0)
    print("%.2f s recorded" % total)
    for a, b, p in iv:
        print("  sound %7.2f .. %7.2f s  (%.2f s, peak %d)" % (a, b, b - a, p))
