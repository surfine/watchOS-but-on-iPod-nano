#!/usr/bin/env python3
"""Print C strings / ObjC class names at vmaddrs of a legacy dyld shared cache.
Usage: python3 -I dsc_cstr.py <dyld_shared_cache> <hexaddr> [...]
Append '?c' to an address to resolve the ObjC class name it points to."""
import mmap, struct, sys
fh = open(sys.argv[1], "rb"); d = mmap.mmap(fh.fileno(), 0, access=mmap.ACCESS_READ)
mo, mc = struct.unpack_from("<II", d, 16)
maps = [struct.unpack_from("<QQQII", d, mo + 32 * i) for i in range(mc)]
def fo(a):
    for s, sz, o, *_ in maps:
        if s <= a < s + sz: return o + a - s
def cstr(a):
    f = fo(a)
    if f is None: return None
    e = d.find(b"\0", f, f + 120)
    return d[f:e].decode("latin1") if e > f else None
for arg in sys.argv[2:]:
    cls = arg.endswith("?c"); a = int(arg.rstrip("?c"), 16)
    if cls:
        # objc_class: isa, super, cache, vtable, data(ro|flags); ro.name at +16
        f = fo(a); ro = struct.unpack_from("<I", d, f + 16)[0] & ~7
        n = cstr(struct.unpack_from("<I", d, fo(ro) + 16)[0])
        print(f"{arg[:-2]:>12} class  {n}")
    else:
        print(f"{arg:>12} str    {cstr(a)!r}")
