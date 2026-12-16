#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only OR MIT
"""qemu-run.py: boots a kernel in QEMU with speakup_clarus (and the self-test module) and a test
script, recording the sound card, and reports what happened.

    qemu-run.py --kernel VMLINUZ --modules /lib/modules/VERSION --ko speakup_clarus.ko
                [--ko clarus_selftest.ko] --script scenarios/features.script
                [--wav out.wav] [--log out.log] [--append "..."] [--kvm]

The initramfs holds init (init.c, built with `zig cc` or any C compiler for static Linux), the
script, the sound stack (snd-hda-intel and the generic codec, with what they need, from the
kernel's modules.dep), Speakup and speakup_soft, and the modules given. QEMU plays into an Intel HD
Audio controller whose output is written to --wav. The log is the serial console. Exit status 1 if
the kernel oopsed, warned, or reported a KASAN, UBSAN, KFENCE or lockdep problem, or a BUG.
"""
import argparse, os, re, shutil, struct, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
WANT = ["snd_hda_codec_generic", "snd_hda_intel", "speakup", "speakup_soft"]
TROUBLE = re.compile(r"(BUG:|WARNING:|Oops|KASAN|UBSAN|KFENCE|kernel BUG|general protection|unreferenced object|"
                     r"possible circular locking|suspicious RCU|sleeping function called from invalid|"
                     r"scheduling while atomic|Call Trace|INFO: task .* blocked)")

def cpio(entries):
    out = b""
    def entry(name, data, mode):
        hdr = "070701%08X%08X%08X%08X%08X%08X%08X%08X%08X%08X%08X%08X%08X" % (
            0, mode, 0, 0, 1, 0, len(data), 0, 0, 0, 0, len(name) + 1, 0)
        b = hdr.encode() + name.encode() + b"\0"
        return b + b"\0" * (-len(b) % 4) + data + b"\0" * (-len(data) % 4)
    for d in ("dev", "sys", "proc"):
        out += entry(d, b"", 0o40755)
    for name, data, mode in entries:
        out += entry(name, data, mode)
    return out + entry("TRAILER!!!", b"", 0)

def module_order(moddir):
    dep = {}
    for line in open(os.path.join(moddir, "modules.dep")):
        k, v = line.split(":", 1)
        dep[k.strip()] = v.split()
    by_name = {os.path.basename(k).split(".")[0].replace("-", "_"): k for k in dep}
    order, seen = [], set()
    def visit(k):
        if k in seen:
            return
        seen.add(k)
        for d in dep[k]:
            visit(d)
        order.append(k)
    # the codec before the controller, so that the controller finds it when it probes
    for w in WANT:
        if w in by_name:
            visit(by_name[w])
    return order

def build_init():
    out = os.path.join(tempfile.gettempdir(), "speakup_clarus_init")
    src = os.path.join(HERE, "init.c")
    if not os.path.exists(out) or os.path.getmtime(out) < os.path.getmtime(src):
        cc = shutil.which("zig")
        cmd = [cc, "cc", "-target", "x86_64-linux-musl"] if cc else ["cc"]
        subprocess.run(cmd + ["-static", "-O2", "-o", out, src], check=True)
    return open(out, "rb").read()

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--kernel")
    ap.add_argument("--modules", required=True)
    ap.add_argument("--ko", action="append", default=[])
    ap.add_argument("--preload", action="append", default=[],
                    help="a module loaded before the script, after the kernel's own (Speakup built "
                         "for a kernel without it)")
    ap.add_argument("--script", required=True)
    ap.add_argument("--wav", default="speech.wav")
    ap.add_argument("--log", default="console.log")
    ap.add_argument("--append", default="")
    ap.add_argument("--kvm", action="store_true")
    ap.add_argument("--initrd-only", metavar="FILE",
                    help="write the initramfs to FILE and stop, for a boot of another's making (efi-boot.sh)")
    ap.add_argument("--timeout", type=int, default=1800)
    ap.add_argument("--expect-panic", action="store_true",
                    help="the script panics the kernel on purpose (sysrq c): trouble before it counts, "
                         "and the panic must happen")
    a = ap.parse_args()

    entries = [("init", build_init(), 0o100755)]
    script = []
    for m in module_order(a.modules):
        name = os.path.basename(m)
        entries.append((name, open(os.path.join(a.modules, m), "rb").read(), 0o100644))
        script.append("load /%s" % name)
    for ko in a.preload:
        entries.append((os.path.basename(ko), open(ko, "rb").read(), 0o100644))
        script.append("load /%s" % os.path.basename(ko))
    for ko in a.ko:
        entries.append((os.path.basename(ko), open(ko, "rb").read(), 0o100644))
    # the script loads the modules given itself (with what parameters it wants); KO names it /NAME
    script += open(a.script).read().splitlines()
    entries.append(("script", ("\n".join(script) + "\n").encode(), 0o100644))
    if a.initrd_only:
        open(a.initrd_only, "wb").write(cpio(entries))
        return
    with tempfile.NamedTemporaryFile(suffix=".cpio", delete=False) as f:
        f.write(cpio(entries))
        initrd = f.name
    if os.path.exists(a.wav):
        os.unlink(a.wav)
    cmd = ["qemu-system-x86_64", "-m", "2048", "-smp", "2", "-cpu", "max", "-display", "none",
           "-vga", "std", "-serial", "stdio", "-no-reboot", "-kernel", a.kernel, "-initrd", initrd,
           "-append", "console=ttyS0 loglevel=7 panic=-1 rdinit=/init " + a.append,
           "-audiodev", "wav,id=snd0,path=" + a.wav, "-device", "intel-hda",
           "-device", "hda-output,audiodev=snd0"]
    if a.kvm:
        cmd[1:1] = ["-enable-kvm"]
    try:
        out = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                             timeout=a.timeout).stdout.decode(errors="replace").replace("\r", "")
    except subprocess.TimeoutExpired as e:
        out = (e.stdout or b"").decode(errors="replace").replace("\r", "") + "\nqemu-run: TIMEOUT\n"
    os.unlink(initrd)
    open(a.log, "w").write(out)
    lines = out.splitlines()
    before = lines
    if a.expect_panic:
        # from the crash on (the write to /proc/sysrq-trigger never returns to say it was made)
        cut = next((i for i, l in enumerate(lines) if "sysrq: Trigger a crash" in l), None)
        before = lines if cut is None else lines[:cut]
        if not any("Kernel panic" in l for l in lines):
            print("TROUBLE: the kernel did not panic")
            before = before + ["BUG: no panic"]
    trouble = [l for l in before if TROUBLE.search(l)]
    for l in trouble[:40]:
        print("TROUBLE:", l)
    for l in out.splitlines():
        if l.startswith("init:") or "speakup_clarus" in l or "clarus_selftest" in l or "Kernel panic" in l:
            print(l)
    sys.exit(1 if trouble or "qemu-run: TIMEOUT" in out else 0)

if __name__ == "__main__":
    main()
