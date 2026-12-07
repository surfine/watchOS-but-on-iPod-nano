#!/usr/bin/env python3
"""Name the ObjC method that contains an address in a 32-bit armv7 Mach-O.
Usage: python3 -I objc_where32.py <macho> <hexaddr> ... [--cache <dyld_shared_cache>]"""
import bisect, mmap, struct, sys
args = sys.argv[1:]
cache = None
if "--cache" in args:
    cache = args[args.index("--cache") + 1]
    del args[args.index("--cache"): args.index("--cache") + 2]
d = open(args[0], "rb").read()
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
cmaps = []
if cache:
    cfh = open(cache, "rb"); cd = mmap.mmap(cfh.fileno(), 0, access=mmap.ACCESS_READ)
    mo, mc = struct.unpack_from("<II", cd, 16)
    cmaps = [struct.unpack_from("<QQQII", cd, mo + 32 * i) for i in range(mc)]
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
    src = d if f < len(d) else cd
    e = src.find(b"\0", f, f + 120)
    raw = src[f:e]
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
        nm = cs(rd((dp & ~7) + 16)) if rd((dp & ~7) + 16) else None
        if nm and nm[0].isalpha():
            classes[vm + (p - f)] = (nm, rd((dp & ~7) + 20))
imps = []
def add(lst, label):
    lf = fo(lst) if lst else None
    if lf is None or lf + 8 > len(d):
        return
    es, cnt = struct.unpack_from("<II", d, lf)
    if es & ~3 not in (12, 24) or cnt > 6000 or lf + 8 + cnt * (es & ~3) > len(d):
        return
    for i in range(cnt):
        nmp, tp, imp = struct.unpack_from("<3I", d, lf + 8 + i * (es & ~3))
        imps.append((imp & ~1, f"{label}{cs(nmp)}"))
for a, (nm, ml) in classes.items():
    meta = classes.get(rd(a))
    add(ml, f"-[{nm} ")
    if meta:
        add(meta[1], f"+[{nm} ")
imps.sort()
vals = [v for v, _ in imps]
for a in args[1:]:
    a = int(a, 16) & ~1
    j = bisect.bisect_right(vals, a) - 1
    print(f"{a:x}: {imps[j][1] if j >= 0 else '?'}+0x{a - vals[j]:x}" if j >= 0 else f"{a:x}: ?")
