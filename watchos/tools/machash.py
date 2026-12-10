#!/usr/bin/env python3
"""UUID-insensitive hash of a Mach-O file.

ld64 writes a random LC_UUID on every link, so two builds of the same source differ in
16 bytes and their md5 never match. This hashes the file with every LC_UUID payload
zeroed, so "same source + same toolchain" gives the same digest.

  machash.py <file> [<file> ...]      print  <nouuid-md5>  <md5>  <uuid(s)>  <path>
  machash.py --same <a> <b>           exit 0 if the two are identical apart from LC_UUID

Thin and fat (universal) Mach-O, 32- and 64-bit, both byte orders. A file that is not
Mach-O is an error (exit 2): the tool never silently falls back to a plain md5.
"""
import hashlib
import struct
import sys

MH_MAGIC, MH_CIGAM = 0xFEEDFACE, 0xCEFAEDFE
MH_MAGIC_64, MH_CIGAM_64 = 0xFEEDFACF, 0xCFFAEDFE
FAT_MAGIC, FAT_MAGIC_64 = 0xCAFEBABE, 0xCAFEBABF
LC_UUID = 0x1B


class NotMachO(Exception):
    pass


def _uuid_ranges(buf, base):
    """(offset, length) of every LC_UUID payload in the thin image starting at base."""
    if len(buf) < base + 28:
        raise NotMachO("truncated header")
    magic = struct.unpack_from("<I", buf, base)[0]
    if magic in (MH_MAGIC, MH_MAGIC_64):
        end = "<"
    elif magic in (MH_CIGAM, MH_CIGAM_64):
        end = ">"
    else:
        raise NotMachO("bad magic 0x%08x at %d" % (magic, base))
    is64 = magic in (MH_MAGIC_64, MH_CIGAM_64)
    ncmds, sizeofcmds = struct.unpack_from(end + "II", buf, base + 16)
    off = base + (32 if is64 else 28)
    stop = off + sizeofcmds
    out = []
    for _ in range(ncmds):
        if off + 8 > stop or off + 8 > len(buf):
            raise NotMachO("load commands run past their declared size")
        cmd, size = struct.unpack_from(end + "II", buf, off)
        if size < 8:
            raise NotMachO("load command of size %d" % size)
        if cmd == LC_UUID:
            if size < 24:
                raise NotMachO("short LC_UUID")
            out.append((off + 8, 16))
        off += size
    return out


def uuid_ranges(buf):
    magic_be = struct.unpack_from(">I", buf, 0)[0] if len(buf) >= 4 else 0
    if magic_be in (FAT_MAGIC, FAT_MAGIC_64):
        nfat = struct.unpack_from(">I", buf, 4)[0]
        out = []
        for i in range(nfat):
            if magic_be == FAT_MAGIC:
                _, _, offset, _, _ = struct.unpack_from(">IIIII", buf, 8 + i * 20)
            else:
                _, _, offset, _, _, _ = struct.unpack_from(">IIQQII", buf, 8 + i * 32)
            out += _uuid_ranges(buf, offset)
        return out
    return _uuid_ranges(buf, 0)


def digest(path):
    buf = bytearray(open(path, "rb").read())
    ranges = uuid_ranges(buf)
    uuids = [bytes(buf[o:o + n]).hex() for o, n in ranges]
    plain = hashlib.md5(buf).hexdigest()
    for o, n in ranges:
        buf[o:o + n] = b"\0" * n
    return hashlib.md5(buf).hexdigest(), plain, uuids


def main(argv):
    try:
        if len(argv) == 4 and argv[1] == "--same":
            a, b = digest(argv[2])[0], digest(argv[3])[0]
            print("SAME (apart from LC_UUID)" if a == b else "DIFFERENT", a, b)
            return 0 if a == b else 1
        if len(argv) < 2:
            print(__doc__.strip(), file=sys.stderr)
            return 2
        for p in argv[1:]:
            nu, plain, uuids = digest(p)
            print(nu, plain, ",".join(uuids) or "-", p)
        return 0
    except (NotMachO, struct.error, OSError) as e:
        print("machash: %s" % e, file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
