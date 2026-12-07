#!/usr/bin/env python3
"""Find direct BL/B/BLX callers of an address inside a 32-bit armv7 Mach-O.

Usage: python3 -I xref32.py <macho> <hexaddr> [...]
Scans __TEXT for 32-bit Thumb B/BL/B.W/BLX (T4 encodings) whose target equals an address.
"""
import struct, sys
d = open(sys.argv[1], "rb").read()
targets = {int(a, 16) & ~1 for a in sys.argv[2:]}
ncmds = struct.unpack_from("<I", d, 16)[0]; off = 28
segs = []
for _ in range(ncmds):
    cmd, size = struct.unpack_from("<II", d, off)
    if cmd == 1:
        segs.append((d[off + 8:off + 24].rstrip(b"\0").decode(),) + struct.unpack_from("<4I", d, off + 24))
    off += size
vm, vsz, fo, fs = next(s[1:] for s in segs if s[0] == "__TEXT")
hits = {}
for i in range(0, fs - 3, 2):
    hw, hw2 = struct.unpack_from("<HH", d, fo + i)
    if (hw & 0xF800) not in (0xF000, 0xF800):
        continue
    if (hw2 & 0xD000) != 0xD000:   # B/BL T4 (BLX is 0xC000/0xD000 with H bit constraints)
        continue
    s = (hw >> 10) & 1; j1 = (hw2 >> 13) & 1; j2 = (hw2 >> 11) & 1
    i1 = ~(j1 ^ s) & 1; i2 = ~(j2 ^ s) & 1
    imm = (s << 24) | (i1 << 23) | (i2 << 22) | ((hw & 0x3FF) << 12) | ((hw2 & 0x7FF) << 1)
    if s:
        imm -= 1 << 25
    pc = vm + i + 4
    tgt = pc + imm
    bl = (hw2 & 0x1000) != 0
    kind = "BL" if bl else "B"
    if (hw2 & 0x1000) and not (hw2 & 0x800):
        kind = "BLX"  # BLX T2 (to ARM)
    if (tgt | (0 if kind == "BL" else 1)) in targets or (tgt & ~1) in targets:
        hits.setdefault(tgt & ~1, []).append((vm + i, kind))
for t in sorted(targets):
    for a, k in hits.get(t, []):
        print(f"{k:4} {a:x} -> {t:x}")
    if t not in hits:
        print(f"(no direct callers of {t:x})")
