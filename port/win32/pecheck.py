#!/usr/bin/env python3
"""pecheck.py -- verifies a Windows DLL's exports, machine type, imports, version resource,
and companion eci.ini. Uses only the Python standard library.

    pecheck.py [--exports EXPORTS_TXT] [--machine x86|x64|arm64] [--version] [--forbid-product NAME]
               [--allow-import DLL ...] [--ini PATH] DLL

  --exports   the exported names must be exactly those of the list (src/eci/exports.txt), each
              once, none decorated (no @ and no leading underscore the list does not have)
  --machine   the file is a PE32 for x86, or a PE32+ for x64 or arm64, a DLL
  --version   prints the version resource (fixed numbers, the strings of every table, the
              translation list) and fails when there is none, or no translation block, or no
              ProductName
  --forbid-product NAME   the ProductName must not be NAME (case-insensitive)
  --allow-import DLL      the library may import from these DLLs only (case-insensitive; repeat;
                          a shell pattern such as api-ms-win-crt-*.dll allows a family)
  --ini PATH  verify eci.ini beside the library matches expected content
Exit 0 when every given check holds, 1 otherwise; every failure is printed.
"""
import argparse
import fnmatch
import os
import struct
import sys


class PE:
    def __init__(self, path):
        with open(path, "rb") as f:
            self.d = f.read()
        d = self.d
        if d[:2] != b"MZ":
            raise ValueError("not a PE file (no MZ)")
        pe = struct.unpack_from("<I", d, 0x3C)[0]
        if d[pe:pe + 4] != b"PE\0\0":
            raise ValueError("not a PE file (no PE signature)")
        (self.machine, nsec, _, _, _, optsize, self.chars) = struct.unpack_from("<HHIIIHH", d, pe + 4)
        opt = pe + 24
        self.magic = struct.unpack_from("<H", d, opt)[0]
        ddoff = opt + (96 if self.magic == 0x10B else 112)
        self.dd = [struct.unpack_from("<II", d, ddoff + 8 * i) for i in range(16)]
        sec = opt + optsize
        self.sections = []
        for i in range(nsec):
            name, vsize, va, rsize, raw = struct.unpack_from("<8sIIII", d, sec + 40 * i)
            self.sections.append((va, max(vsize, rsize), raw))

    def off(self, rva):
        for va, size, raw in self.sections:
            if va <= rva < va + size:
                return raw + rva - va
        raise ValueError("rva %#x is in no section" % rva)

    def cstr(self, rva):
        o = self.off(rva)
        e = self.d.index(b"\0", o)
        return self.d[o:e].decode("latin-1")

    def exports(self):
        rva, size = self.dd[0]
        if rva == 0:
            return []
        o = self.off(rva)
        nnames = struct.unpack_from("<I", self.d, o + 24)[0]
        names_rva = struct.unpack_from("<I", self.d, o + 32)[0]
        no = self.off(names_rva)
        return [self.cstr(struct.unpack_from("<I", self.d, no + 4 * i)[0]) for i in range(nnames)]

    def imports(self):
        rva, size = self.dd[1]
        out = []
        if rva == 0:
            return out
        o = self.off(rva)
        while True:
            fields = struct.unpack_from("<IIIII", self.d, o)
            if fields[3] == 0:
                break
            out.append(self.cstr(fields[3]))
            o += 20
        return out

    # ---- resources ----------------------------------------------------------------------------

    def _dir(self, base, rel):
        o = base + rel
        nnamed, nid = struct.unpack_from("<HH", self.d, o + 12)
        ents = []
        for i in range(nnamed + nid):
            name, off = struct.unpack_from("<II", self.d, o + 16 + 8 * i)
            ents.append((name, off))
        return ents

    def version_blob(self):
        """The bytes of the first RT_VERSION resource, or None."""
        rva, size = self.dd[2]
        if rva == 0:
            return None
        base = self.off(rva)
        for name, off in self._dir(base, 0):
            if name != 16 or not off & 0x80000000:
                continue
            for _, off2 in self._dir(base, off & 0x7FFFFFFF):
                if not off2 & 0x80000000:
                    continue
                for _, off3 in self._dir(base, off2 & 0x7FFFFFFF):
                    drva, dsize = struct.unpack_from("<II", self.d, base + off3)
                    o = self.off(drva)
                    return self.d[o:o + dsize]
        return None


def parse_block(b, o):
    """One VS_VERSIONINFO-style block at offset o: (key, value bytes, children, next offset)."""
    length, vlen, typ = struct.unpack_from("<HHH", b, o)
    p = o + 6
    e = p
    while b[e:e + 2] != b"\0\0":
        e += 2
    key = b[p:e].decode("utf-16-le")
    p = (e + 2 + 3) & ~3
    vbytes = vlen * 2 if typ == 1 else vlen
    value = b[p:p + vbytes]
    p = (p + vbytes + 3) & ~3
    kids = []
    end = o + length
    while p < end:
        kid = parse_block(b, p)
        kids.append(kid)
        p = (kid[3] + 3) & ~3
    return key, value, kids, end


def read_version(blob):
    key, value, kids, _ = parse_block(blob, 0)
    if key != "VS_VERSION_INFO":
        raise ValueError("version resource begins with %r" % key)
    fixed = None
    if len(value) >= 52:
        sig, _, fvh, fvl, pvh, pvl = struct.unpack_from("<IIIIII", value, 0)
        if sig == 0xFEEF04BD:
            fixed = ("%d.%d.%d.%d" % (fvh >> 16, fvh & 0xFFFF, fvl >> 16, fvl & 0xFFFF),
                     "%d.%d.%d.%d" % (pvh >> 16, pvh & 0xFFFF, pvl >> 16, pvl & 0xFFFF))
    tables, translations = {}, []
    for k, v, sub, _ in kids:
        if k == "StringFileInfo":
            for tk, _, strs, _ in sub:
                tables[tk] = {sk: sv.decode("utf-16-le").rstrip("\0") for sk, sv, _, _ in strs}
        elif k == "VarFileInfo":
            for vk, vv, _, _ in sub:
                if vk == "Translation":
                    for i in range(0, len(vv), 4):
                        lang, cp = struct.unpack_from("<HH", vv, i)
                        translations.append((lang, cp))
    return fixed, tables, translations


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("dll")
    ap.add_argument("--exports")
    ap.add_argument("--machine", choices=("x86", "x64", "arm64"))
    ap.add_argument("--version", action="store_true")
    ap.add_argument("--forbid-product")
    ap.add_argument("--allow-import", action="append")
    ap.add_argument("--ini")
    a = ap.parse_args()
    bad = []

    def fail(msg):
        bad.append(msg)
        print("FAIL: " + msg)

    pe = PE(a.dll)
    if not pe.chars & 0x2000:
        fail("not a DLL")
    if a.machine:
        want = {"x86": (0x14C, 0x10B), "x64": (0x8664, 0x20B), "arm64": (0xAA64, 0x20B)}[a.machine]
        if (pe.machine, pe.magic) != want:
            fail("machine %#x/%#x, wanted %s" % (pe.machine, pe.magic, a.machine))
    if a.exports:
        listed = [ln.split()[0] for ln in open(a.exports) if ln.strip() and not ln.lstrip().startswith("#")]
        got = pe.exports()
        if len(got) != len(set(got)):
            fail("an exported name is there twice")
        for n in sorted(set(listed) - set(got)):
            fail("not exported: " + n)
        for n in sorted(set(got) - set(listed)):
            fail("exported and not listed (decorated?): " + n)
        print("exports: %d names, %d listed" % (len(got), len(listed)))
    if a.allow_import is not None:
        allowed = {n.lower() for n in a.allow_import}
        imps = pe.imports()
        print("imports: " + " ".join(imps))
        for n in imps:
            if not any(fnmatch.fnmatchcase(n.lower(), pat) for pat in allowed):
                fail("imports a DLL that is not the system's: " + n)
    if a.version or a.forbid_product:
        blob = pe.version_blob()
        if blob is None:
            fail("no version resource")
        else:
            fixed, tables, trans = read_version(blob)
            if a.version:
                print("version: file %s, product %s" % fixed if fixed else "version: no fixed block")
                for t, strs in tables.items():
                    for k, v in strs.items():
                        print("  [%s] %s = %s" % (t, k, v))
                print("  translations: " + ", ".join("%04x/%04x" % t for t in trans))
                if not trans:
                    fail("no translation block")
                if not any("ProductName" in s for s in tables.values()):
                    fail("no ProductName")
                for t, strs in tables.items():
                    want = "%04X%04X" % trans[0] if trans else None
                    if want and t.upper() != want:
                        fail("string table %s does not match the translation %s" % (t, want))
            if a.forbid_product:
                for t, strs in tables.items():
                    if strs.get("ProductName", "").lower() == a.forbid_product.lower():
                        fail("ProductName is " + a.forbid_product)
    if a.ini:
        want = b"[LanguageIndependent]\r\nPath=.\\eci.dll\r\n"
        have = open(a.ini, "rb").read()
        if have.replace(b"\r\n", b"\n") != want.replace(b"\r\n", b"\n"):
            fail("eci.ini does not match expected content: %r" % have)
        elif not os.path.basename(a.ini) == "eci.ini":
            fail("the file is not called eci.ini")
    if bad:
        print("%d failures" % len(bad))
        return 1
    print("ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
