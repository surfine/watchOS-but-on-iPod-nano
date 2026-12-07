#!/usr/bin/env python3
"""Minimal 32-bit ARMv7 Objective-C class dumper for Mach-O images.

Works on dyld-cache-split images whose section headers are broken (ipsw dyld
split on legacy armv7 caches) and on standalone executables: segment ranges are
taken from the load commands and class structures are found by scanning __DATA.

Usage: python3 -I objc_dump32.py <image> [--cache <dyld_shared_cache>] [--methods] [--grep SUBSTRING]
"""
import struct
import sys
from pathlib import Path

args = sys.argv[1:]
path = Path(args[0])
want_methods = "--methods" in args
needle = args[args.index("--grep") + 1] if "--grep" in args else ""
data = path.read_bytes()

ncmds = struct.unpack_from("<I", data, 16)[0]
off = 28
segs = []
for _ in range(ncmds):
    cmd, size = struct.unpack_from("<II", data, off)
    if cmd == 0x1:
        name = data[off + 8:off + 24].rstrip(b"\0").decode()
        vmaddr, vmsize, fileoff, filesize = struct.unpack_from("<4I", data, off + 24)
        if vmsize:
            segs.append((name, vmaddr, vmsize, fileoff, filesize))
    off += size


def seg_of(addr):
    for s in segs:
        if s[1] <= addr < s[1] + s[2]:
            return s
    return None


def fo(addr):
    s = seg_of(addr)
    if not s:
        return None
    f = addr - s[1] + s[3]
    return f if f < len(data) else None


# Optional fallback for pointers into the rest of a dyld shared cache
# (selector name strings live in libobjc's part of the cache).
cache_maps = []
cache_data = None
if "--cache" in args:
    import mmap
    cpath = Path(args[args.index("--cache") + 1])
    with cpath.open("rb") as ch:
        cache_data = mmap.mmap(ch.fileno(), 0, access=mmap.ACCESS_READ)
    mo, mc = struct.unpack_from("<II", cache_data, 16)
    cache_maps = [struct.unpack_from("<QQQII", cache_data, mo + 32 * i)[:3] for i in range(mc)]


def cache_fo(addr):
    for start, size, coff in cache_maps:
        if start <= addr < start + size:
            return coff + addr - start
    return None


def rd32(addr):
    f = fo(addr)
    if f is None and cache_data is not None:
        cf = cache_fo(addr)
        return struct.unpack_from("<I", cache_data, cf)[0] if cf is not None and cf + 4 <= len(cache_data) else None
    return struct.unpack_from("<I", data, f)[0] if f is not None and f + 4 <= len(data) else None


def cstr(addr, maxlen=160):
    f = fo(addr)
    if f is None and cache_data is not None:
        cf = cache_fo(addr)
        if cf is None:
            return None
        end = cache_data.find(b"\0", cf, cf + maxlen)
        if end < 0:
            return None
        raw = cache_data[cf:end]
        if not raw or any(c < 0x20 or c > 0x7E for c in raw):
            return None
        return raw.decode()
    if f is None:
        return None
    end = data.find(b"\0", f, f + maxlen)
    if end < 0:
        return None
    raw = data[f:end]
    if not raw or any(c < 0x20 or c > 0x7E for c in raw):
        return None
    return raw.decode()


text = next(s for s in segs if s[0] == "__TEXT")
data_segs = [s for s in segs if s[0] == "__DATA"]


def read_methods(list_ptr):
    names = []
    if list_ptr is None:
        return names
    entsize, count = rd32(list_ptr), rd32(list_ptr + 4)
    if not entsize or not count or count > 4000 or entsize > 32:
        return names
    for i in range(count):
        name_ptr = rd32(list_ptr + 8 + i * (entsize & ~3))
        n = cstr(name_ptr) if name_ptr else None
        names.append(n or "?")
    return names


classes = {}
for ds in data_segs:
    start, end = ds[3], min(ds[3] + ds[4], len(data))
    for f in range(start, end - 20, 4):
        isa, sup, _cache, _vt, dataptr = struct.unpack_from("<5I", data, f)
        if not isa or not dataptr:
            continue
        # class_ro_t (32-bit): flags, instanceStart, instanceSize, ivarLayout,
        # name(+16), baseMethods(+20), baseProtocols(+24), ivars(+28), ...
        ro = dataptr & ~7
        rof = fo(ro)
        if rof is None or rof + 40 > len(data):
            continue
        name_ptr = rd32(ro + 16)
        if not name_ptr or not (text[1] <= name_ptr < text[1] + text[2]):
            continue
        name = cstr(name_ptr)
        if not name or not name[0].isalpha():
            continue
        vm = ds[1] + (f - ds[3])
        classes[vm] = (name, sup, rd32(ro + 20), rd32(ro + 36))

names = {a: c[0] for a, c in classes.items()}
for addr in sorted(classes, key=lambda a: classes[a][0]):
    name, sup, base_methods, _props = classes[addr]
    if needle and needle.lower() not in name.lower():
        continue
    meta = classes.get(rd32(addr))
    line = f"@interface {name} : {names.get(sup, hex(sup) if sup else '?')}"
    print(line)
    if want_methods:
        for kind, lst in (("-", base_methods), ("+", meta[2] if meta else None)):
            for m in read_methods(lst):
                print(f"    {kind}{m}")
