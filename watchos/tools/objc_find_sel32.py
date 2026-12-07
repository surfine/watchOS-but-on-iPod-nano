#!/usr/bin/env python3
"""Find the IMP of a selector in any ObjC method list (class or category) of a 32-bit Mach-O.

Usage: python3 -I objc_find_sel32.py <macho> --cache <dyld_shared_cache> <selector> [...]
"""
import mmap, struct, sys
args = sys.argv[1:]
cache = args[args.index("--cache") + 1]
del args[args.index("--cache"): args.index("--cache") + 2]
d = open(args[0], "rb").read()
wanted = set(args[1:])
fh = open(cache, "rb"); cd = mmap.mmap(fh.fileno(), 0, access=mmap.ACCESS_READ)
mo, mc = struct.unpack_from("<II", cd, 16)
cmaps = [struct.unpack_from("<QQQII", cd, mo + 32 * i) for i in range(mc)]
segs = []
ncmds = struct.unpack_from("<I", d, 16)[0]; off = 28
for _ in range(ncmds):
    cmd, size = struct.unpack_from("<II", d, off)
    if cmd == 1:
        segs.append((d[off + 8:off + 24].rstrip(b"\0").decode(),) + struct.unpack_from("<4I", d, off + 24))
    off += size
def cstr(a):
    for n, vm, sz, f, fs in segs:
        if vm <= a < vm + sz and a - vm < fs:
            e = d.find(b"\0", a - vm + f, a - vm + f + 120)
            raw = d[a - vm + f:e]
            break
    else:
        for s, sz, o, *_ in cmaps:
            if s <= a < s + sz:
                q = o + a - s; e = cd.find(b"\0", q, q + 120); raw = cd[q:e]
                break
        else:
            return None
    if not raw or any(c < 0x20 or c > 0x7E for c in raw):
        return None
    return raw.decode()
def rd(a):
    for n, vm, sz, f, fs in segs:
        if vm <= a < vm + sz and a - vm + 4 <= fs:
            return struct.unpack_from("<I", d, a - vm + f)[0]
    return None
name_addrs = {}
for n, vm, sz, f, fs in segs:
    if n == "__TEXT":
        for w in wanted:
            b = w.encode() + b"\0"
            start = 0
            while True:
                i = d.find(b, start)
                if i < 0 or i >= fs:
                    break
                if i == 0 or d[i - 1] == 0:
                    name_addrs[i - f + vm] = w
                start = i + 1
for n, vm, sz, f, fs in segs:
    if n != "__DATA":
        continue
    for p in range(f, min(f + fs, len(d)) - 8, 4):
        es, cnt = struct.unpack_from("<II", d, p)
        if (es & ~3) != 12 or not 0 < cnt < 2000 or p + 8 + cnt * 12 > len(d):
            continue
        for i in range(cnt):
            nptr = rd(vm + (p - f) + 8 + i * 12)
            if nptr in name_addrs:
                imp = struct.unpack_from("<I", d, p + 8 + i * 12 + 8)[0]
                print(f"-{name_addrs[nptr]:40} imp={imp:x} (list at {vm + (p - f):x})")
