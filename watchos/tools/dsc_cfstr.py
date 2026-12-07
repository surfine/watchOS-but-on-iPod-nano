#!/usr/bin/env python3
"""Print CFString constants / C strings / pointers at unslid shared-cache addresses.
Usage: python3 -I dsc_cfstr.py <dyld_shared_cache> <hexaddr> ...
For each address prints the 32-bit word, and if the address is a CFConstantString
(isa at +0, data ptr at +8, length at +12) or a C string, its text."""
import mmap, struct, sys
cfh = open(sys.argv[1], "rb")
cd = mmap.mmap(cfh.fileno(), 0, access=mmap.ACCESS_READ)
mo, mc = struct.unpack_from("<II", cd, 16)
cmaps = [struct.unpack_from("<QQQII", cd, mo + 32 * i) for i in range(mc)]
def off(a):
    for s, sz, o, *_ in cmaps:
        if s <= a < s + sz:
            return o + a - s
def rd(a):
    f = off(a)
    return struct.unpack_from("<I", cd, f)[0] if f is not None else None
for arg in sys.argv[2:]:
    a = int(arg, 16)
    w = rd(a)
    line = f"{a:08x}: {w:#010x}" if w is not None else f"{a:08x}: <unmapped>"
    f = off(a)
    if f is not None:
        raw = cd[f:f + 160].split(b"\0", 1)[0]
        if raw and all(0x20 <= c < 0x7F for c in raw):
            line += f'  cstr "{raw.decode()}"'
    isa, flags, p, n = (rd(a + 4 * k) for k in range(4))
    if isa and p and n and n < 400 and off(p) is not None and (flags or 0) > 0x100:
        if True:
            s = cd[off(p):off(p) + n * (2 if flags & 0x10 else 1)]
            if all(0x20 <= c < 0x7F or c == 10 for c in s):
                line += f'  CFSTR "{s.decode()}"'
    print(line)
