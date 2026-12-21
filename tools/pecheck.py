#!/usr/bin/env python3
"""Post-link step and Windows 98 compatibility check for a plain Win32 program.

  pecheck.py fixup FILE   gives write permission to the section holding the import address
                          table (the Win9x loader writes to it; GNU ld may make it read-only)
  pecheck.py check FILE   checks the Windows 98 requirements; exit code 1 if something is wrong

Run with python3 -I. No dependencies outside the standard library.
"""
import struct
import sys

SCN_DISCARDABLE = 0x02000000
SCN_SHARED = 0x10000000
SCN_WRITE = 0x80000000

# All present in Windows 98; msvcrt or api-ms-win-* would mean a CRT dependency.
ALLOWED_DLLS = {"kernel32.dll", "user32.dll"}


class PE:
    def __init__(self, data):
        self.d = data
        if data[:2] != b"MZ":
            raise ValueError("no MZ header")
        self.pe = struct.unpack_from("<I", data, 0x3C)[0]
        if data[self.pe:self.pe + 4] != b"PE\0\0":
            raise ValueError("no PE signature")
        (self.machine, self.nsec, _, _, _, self.optsz, self.chars) = struct.unpack_from(
            "<HHIIIHH", data, self.pe + 4)
        o = self.pe + 24
        if struct.unpack_from("<H", data, o)[0] != 0x10B:
            raise ValueError("not PE32 (32-bit)")
        self.base, self.salign, self.falign = struct.unpack_from("<III", data, o + 28)
        self.osver = struct.unpack_from("<HH", data, o + 40)
        self.subver = struct.unpack_from("<HH", data, o + 48)
        self.size_image = struct.unpack_from("<I", data, o + 56)[0]
        self.subsystem = struct.unpack_from("<H", data, o + 68)[0]
        ndd = struct.unpack_from("<I", data, o + 92)[0]
        self.dirs = [struct.unpack_from("<II", data, o + 96 + 8 * i) for i in range(ndd)]
        self.sections = []
        for i in range(self.nsec):
            p = o + self.optsz + 40 * i
            name, vsize, va, rsize, rptr = struct.unpack_from("<8sIIII", data, p)
            chars = struct.unpack_from("<I", data, p + 36)[0]
            self.sections.append({"name": name.rstrip(b"\0").decode("latin1"), "va": va,
                                  "vsize": vsize, "rptr": rptr, "rsize": rsize, "chars": chars,
                                  "hdr": p})

    def dir(self, i):
        return self.dirs[i] if i < len(self.dirs) else (0, 0)

    def section_of(self, rva):
        for s in self.sections:
            if s["va"] <= rva < s["va"] + max(s["vsize"], s["rsize"]):
                return s
        return None

    def off(self, rva):
        s = self.section_of(rva)
        if not s:
            raise ValueError("RVA %#x outside the sections" % rva)
        return rva - s["va"] + s["rptr"]

    def cstr(self, rva):
        p = self.off(rva)
        return self.d[p:self.d.index(b"\0", p)].decode("latin1")

    def imports(self):
        va, size = self.dir(1)
        out = {}
        if not size:
            return out
        p = self.off(va)
        while True:
            olt, _, _, name, iat = struct.unpack_from("<IIIII", self.d, p)
            if not name:
                break
            funcs = []
            q = self.off(olt or iat)
            while True:
                t = struct.unpack_from("<I", self.d, q)[0]
                if not t:
                    break
                funcs.append("#%d" % (t & 0xFFFF) if t & 0x80000000 else self.cstr(t + 2))
                q += 4
            out[self.cstr(name)] = funcs
            p += 20
        return out

    def iat_section(self):
        va, size = self.dir(12)
        if not size:
            va, size = self.dir(1)
        return self.section_of(va) if size else None


def cmd_fixup(path):
    data = bytearray(open(path, "rb").read())
    pe = PE(bytes(data))
    iat = pe.iat_section()
    if iat:
        struct.pack_into("<I", data, iat["hdr"] + 36, iat["chars"] | SCN_WRITE)
    open(path, "wb").write(data)
    print("%s: IAT writable in %s" % (path, iat["name"] if iat else "-"))
    return 0


def cmd_check(path):
    pe = PE(open(path, "rb").read())
    errors = []

    def need(cond, msg):
        if not cond:
            errors.append(msg)

    need(pe.machine == 0x14C, "machine %#x instead of i386 (0x14c)" % pe.machine)
    need(not pe.chars & 0x2000, "DLL flag set in a program header")
    need(pe.osver[0] <= 4, "OS version %d.%d: Windows 98 needs <= 4.x" % pe.osver)
    need(pe.subver[0] == 4, "subsystem version %d.%d: Windows 98 needs 4.x" % pe.subver)
    need(pe.subsystem in (2, 3), "subsystem %d (expected GUI 2 or console 3)" % pe.subsystem)
    need(pe.salign == 0x1000, "section alignment %#x (expected 0x1000)" % pe.salign)
    need(pe.falign >= 0x200, "file alignment %#x (Win9x needs at least 0x200)" % pe.falign)
    need(pe.dir(9)[1] == 0, "TLS directory: Win9x does not support static TLS")
    iat = pe.iat_section()
    need(iat is None or iat["chars"] & SCN_WRITE,
         "section with the IAT (%s) is not writable" % (iat or {}).get("name"))
    for s in pe.sections:
        need(s["rsize"] % pe.falign == 0, "section %s: unaligned size in file" % s["name"])
    imps = pe.imports()
    for dll in imps:
        need(dll.lower() in ALLOWED_DLLS,
             "import from %s (allowed: %s)" % (dll, ", ".join(sorted(ALLOWED_DLLS))))

    print("%s: base %#x, size %#x, OS %d.%d, subsystem %d %d.%d" %
          ((path, pe.base, pe.size_image) + pe.osver + (pe.subsystem,) + pe.subver))
    for s in pe.sections:
        flags = "".join(f for b, f in [(0x20000000, "X"), (0x40000000, "R"), (0x80000000, "W"),
                                       (SCN_SHARED, "S"), (SCN_DISCARDABLE, "D")]
                        if s["chars"] & b)
        print("  %-8s va %#08x size %#07x %s" % (s["name"], s["va"], s["vsize"], flags))
    for dll, funcs in imps.items():
        print("  import %s: %s" % (dll, " ".join(funcs)))
    for e in errors:
        print("ERROR: " + e)
    print("OK: meets the Windows 98 requirements" if not errors else "%d errors" % len(errors))
    return 1 if errors else 0


def main(argv):
    cmds = {"fixup": cmd_fixup, "check": cmd_check}
    if len(argv) != 3 or argv[1] not in cmds:
        print(__doc__)
        return 2
    return cmds[argv[1]](argv[2])


if __name__ == "__main__":
    sys.exit(main(sys.argv))
