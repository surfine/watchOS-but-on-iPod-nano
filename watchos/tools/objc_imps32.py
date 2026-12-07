#!/usr/bin/env python3
"""List ObjC method IMPs of classes in a 32-bit armv7 Mach-O (unslid file vmaddrs).

Usage: python3 -I objc_imps32.py <macho> <ClassName> [<ClassName> ...] [--cache <dyld_shared_cache>]
"""
import mmap, struct, sys
args = sys.argv[1:]
cache = None
if "--cache" in args:
    cache = args[args.index("--cache") + 1]
    del args[args.index("--cache"): args.index("--cache") + 2]
d = open(args[0], "rb").read()
names = set(args[1:])
cmaps = []
if cache:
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
def fo(a):
    for n, vm, sz, f, fs in segs:
        if vm <= a < vm + sz and a - vm < fs:
            return a - vm + f
def rd(a):
    f = fo(a)
    return struct.unpack_from("<I", d, f)[0] if f is not None else 0
def cs(a):
    f = fo(a)
    if f is None and cache:
        for s, sz, o, *_ in cmaps:
            if s <= a < s + sz:
                f = o + a - s
    if f is None:
        return None
    e = d.find(b"\0", f, f + 120) if f < len(d) else cd.find(b"\0", f, f + 120)
    raw = (d if f < len(d) else cd)[f:e]
    if not raw or any(c < 0x20 or c > 0x7E for c in raw):
        return None
    return raw.decode()
classes = {}
for n, vm, sz, f, fs in segs:
    if n != "__DATA":
        continue
    for p in range(f, min(f + fs, len(d)) - 20, 4):
        dp = struct.unpack_from("<I", d, p + 16)[0]
        if not dp or fo(dp & ~7) is None:
            continue
        nptr = rd((dp & ~7) + 16)
        nm = cs(nptr) if nptr else None
        if nm and nm[0].isalpha():
            classes[vm + (p - f)] = (nm, rd((dp & ~7) + 20))
for a, (nm, ml) in sorted(classes.items(), key=lambda x: x[1][0]):
    meta = classes.get(rd(a))
    for kind, lst in (("-", ml), ("+", meta[1] if meta else 0)):
        if not lst or fo(lst) is None:
            continue
        lf = fo(lst)
        if lf is None or lf + 8 > len(d):
            continue
        es, cnt = struct.unpack_from("<II", d, lf)
        if es & ~3 not in (12, 24) or cnt > 6000 or lf + 8 + cnt * (es & ~3) > len(d):
            continue  # false-positive "class" from the data scan
        for i in range(cnt):
            nmp, tp, imp = struct.unpack_from("<3I", d, fo(lst) + 8 + i * (es & ~3))
            sel = cs(nmp)
            if (sel and sel in names) or nm in names:
                print(f"{nm:28} {kind}{sel or '?':50} imp={imp:x}")
