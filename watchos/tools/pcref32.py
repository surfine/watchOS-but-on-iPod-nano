#!/usr/bin/env python3
"""Find code sites that form a pc-relative address equal to a given address (armv7 Mach-O).

Usage: python3 -I pcref32.py <macho> <hexaddr> [...]
Recognises `movw/movt Rn` followed within ~32 bytes by `add Rn, pc` (the compiler's
address materialisation for selector refs, class refs, ivar offsets, CFStrings).
"""
import struct, sys
d = open(sys.argv[1], "rb").read()
targets = {int(a, 16) for a in sys.argv[2:]}
ncmds = struct.unpack_from("<I", d, 16)[0]; off = 28
segs = []
for _ in range(ncmds):
    cmd, size = struct.unpack_from("<II", d, off)
    if cmd == 1:
        segs.append((d[off + 8:off + 24].rstrip(b"\0").decode(),) + struct.unpack_from("<4I", d, off + 24))
    off += size
vm, vsz, fo, fs = next(s[1:] for s in segs if s[0] == "__TEXT")
half = struct.unpack_from("<%dH" % (fs // 2), d, fo)
last = {}   # reg -> (index of materialising instruction, value so far)
for i, hw in enumerate(half):
    if (hw & 0xFBF0) == 0xF240 and i + 1 < len(half):      # MOVW imm16, Rd
        hw2 = half[i + 1]
        imm = ((hw >> 0) & 0xF) << 12 | ((hw >> 10) & 1) << 11 | ((hw2 >> 12) & 0x7) << 8 | (hw2 & 0xFF)
        last[hw2 >> 8 & 0xF] = (i, imm)
    elif (hw & 0xFBF0) == 0xF2C0 and i + 1 < len(half):    # MOVT imm16, Rd
        hw2 = half[i + 1]
        imm = (((hw & 0xF) << 12 | ((hw >> 10) & 1) << 11 | ((hw2 >> 12) & 0x7) << 8 | (hw2 & 0xFF)) << 16)
        r = hw2 >> 8 & 0xF
        last[r] = (i, (last.get(r, (i, 0))[1] & 0xFFFF) | imm)
    elif (hw & 0xFFF8) == 0x4478:                          # ADD Rd, pc
        r = hw & 7
        if r in last and i - last[r][0] < 24:
            v = (last[r][1] + vm + 2 * i + 4) & 0xFFFFFFFF
            if v in targets:
                print(f"{vm + 2 * i:x}: add r{r}, pc -> {v:x}")
