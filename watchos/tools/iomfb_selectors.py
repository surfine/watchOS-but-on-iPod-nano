#!/usr/bin/env python3
"""Map IOMobileFramebuffer API functions to their IOKit user-client selectors.

Scans a dyld-cache-split armv7 (Thumb-2) IOMobileFramebuffer binary. Each API
wrapper loads the selector into r1 (second argument of IOConnectCallScalarMethod /
IOConnectCallStructMethod) right before the call, so for every exported function
we collect `movs r1,#imm8` (0x21imm) and `movw r1,#imm16` (0xF241 0x01imm)
constants that appear shortly before a `bl` instruction.

Usage: python3 -I iomfb_selectors.py <IOMobileFramebuffer binary> [--all]
"""
import bisect
import struct
import subprocess
import sys
from pathlib import Path

path = Path(sys.argv[1])
show_all = "--all" in sys.argv
data = path.read_bytes()

# Mach-O header: resolve symbol nlist values (vmaddr) to file offsets.
magic, cputype, cpusub, filetype, ncmds, sizeofcmds, flags, _ = struct.unpack_from("<8I", data, 0)
assert magic == 0xFEEDFACE, "expected 32-bit Mach-O"
off = 28
segs = []
symtab = None
for _ in range(ncmds):
    cmd, size = struct.unpack_from("<II", data, off)
    if cmd == 0x1:  # LC_SEGMENT
        name = data[off + 8:off + 24].rstrip(b"\0").decode()
        vmaddr, vmsize, fileoff, filesize = struct.unpack_from("<4I", data, off + 24)
        segs.append((name, vmaddr, vmsize, fileoff, filesize))
    elif cmd == 0x2:  # LC_SYMTAB
        symtab = struct.unpack_from("<4I", data, off + 8)
    off += size
symoff, nsyms, stroff, strsize = symtab

text = next(s for s in segs if s[0] == "__TEXT")


def file_offset(vmaddr):
    for _, vm, size, fo, fs in segs:
        if vm <= vmaddr < vm + size:
            return vmaddr - vm + fo
    return None


funcs = []
for i in range(nsyms):
    strx, typ, sect, desc, value = struct.unpack_from("<IBBhI", data, symoff + 16 * i)
    if typ & 0x0E != 0x0E or value == 0:  # N_SECT|N_EXT only
        continue
    end = data.find(b"\0", stroff + strx)
    name = data[stroff + strx:end].decode()
    fo = file_offset(value & ~1)
    if fo is not None:
        funcs.append((fo, name))
funcs.sort()
starts = [f[0] for f in funcs]


def disasm_calls(start, end):
    """Yield (offset, target) for BL instructions in a Thumb-2 byte range."""
    pc = start
    while pc + 4 <= end:
        hw1, hw2 = struct.unpack_from("<HH", data, pc)
        if (hw1 >> 11) == 0b11110 and (hw2 >> 14) == 0b11:  # BL or BLX (IOKit is ARM-mode)
            s = (hw1 >> 10) & 1
            imm10 = hw1 & 0x3FF
            j1 = (hw2 >> 13) & 1
            j2 = (hw2 >> 11) & 1
            imm11 = hw2 & 0x7FF
            i1 = 1 - (j1 ^ s)
            i2 = 1 - (j2 ^ s)
            imm = (s << 24) | (i1 << 23) | (i2 << 22) | (imm10 << 12) | (imm11 << 1)
            if s:
                imm -= 1 << 25
            yield pc, pc + 4 + imm
            pc += 4
            continue
        if (hw1 >> 11) in (0b11101, 0b11110, 0b11111):
            pc += 4
            continue
        pc += 2
    return


# Common BL targets across wrappers = IOConnectCall*Method stubs.
target_votes = {}
for idx, (fo, name) in enumerate(funcs):
    end = funcs[idx + 1][0] if idx + 1 < len(funcs) else len(data)
    if "IOMobileFramebuffer" not in name or fo < text[3] or fo >= text[3] + text[4]:
        continue
    for _, tgt in disasm_calls(fo, min(end, fo + 0x400)):
        target_votes[tgt] = target_votes.get(tgt, 0) + 1
stubs = sorted(t for t, n in target_votes.items() if n >= 5)
if __name__ == "__main__":
    print("# common call targets:", " ".join(hex(s) for s in stubs), file=sys.stderr)

def selectors_before_calls(start, end):
    """Forward-decode; record r1 (selector) at each BL/BLX to a common stub."""
    sels = []
    r1 = None
    pc = start
    while pc + 2 <= end:
        hw1, hw2 = struct.unpack_from("<HH", data, pc)
        top = hw1 >> 11
        if top == 0b11101 or top == 0b11110 or top == 0b11111:
            if hw1 == 0xF241:  # movw r1,#imm16
                r1 = hw2 & 0xFFFF
            elif hw1 == 0xF2C1:  # movt r1
                r1 = None
            elif (hw1 & 7) == 1 and (hw1 >> 12) not in (0xF,):  # generic Rd=r1 (unlikely)
                r1 = None
            elif (hw1 & 7) == 1 and (hw1 >> 12) == 0xF and (hw1 >> 9) & 7 in (0b000, 0b010):  # data-processing Rd
                r1 = None
            pc += 4
            continue
        if hw1 >> 12 == 0b0010:  # format 3: MOV/CMP/ADD/SUB 8-bit imm
            r1 = (hw1 & 0xFF) if ((hw1 >> 11) & 3) == 0 and ((hw1 >> 8) & 7) == 1 else r1
        elif hw1 >> 11 in (0b01100, 0b01101, 0b10010, 0b10011) and ((hw1 >> 8) & 7) == 1:
            r1 = None  # ldr/str-ish formats with Rt/Rd = r1
        elif hw1 >> 11 in (0b00011,) and ((hw1 >> 8) & 7) == 1 and not (hw1 & 0x200):
            r1 = None  # add/sub format 2 writing r1 (bit9 set = subtract source)
        elif hw1 >> 11 in (0b01000, 0b01001, 0b01001+1) and False:
            r1 = None
        elif hw1 >> 10 == 0b010001 and ((hw1 >> 7) & 1) == 0 and ((hw1 >> 3) & 0xF) in (0b1010, 0b1011) and (hw1 & 7) == 1:
            r1 = None  # hi-register MOV/CMP
        elif hw1 >> 11 == 0b10101 and ((hw1 >> 8) & 7) == 1:
            r1 = None  # add r1, sp/pc
        if top == 0b11110 and (hw2 >> 14) == 0b11:
            pass
        pc += 2
    return sels


results = {}
for idx, (fo, name) in enumerate(funcs):
    end = funcs[idx + 1][0] if idx + 1 < len(funcs) else len(data)
    if "IOMobileFramebuffer" not in name or fo < text[3] or fo >= text[3] + text[4]:
        continue
    sels = []
    r1 = None
    pc = fo
    limit = min(end, fo + 0x800)
    while pc + 4 <= limit:
        hw1 = struct.unpack_from("<H", data, pc)[0]
        top = hw1 >> 11
        if top in (0b11101, 0b11110, 0b11111):
            hw2 = struct.unpack_from("<H", data, pc + 2)[0]
            if top == 0b11110 and (hw2 >> 14) == 0b11:
                s = (hw1 >> 10) & 1
                j1 = (hw2 >> 13) & 1
                j2 = (hw2 >> 11) & 1
                imm = ((s << 24) | ((1 - (j1 ^ s)) << 23) | ((1 - (j2 ^ s)) << 22)
                       | ((hw1 & 0x3FF) << 12) | ((hw2 & 0x7FF) << 1))
                if s:
                    imm -= 1 << 25
                tgt = pc + 4 + imm
                if tgt in stubs and r1 is not None:
                    sels.append(r1)
                pc += 4
                continue
            if hw1 == 0xF241:
                r1 = hw2 & 0xFFFF
            elif (hw1 & 7) == 1:
                r1 = None  # any other 32-bit instruction with Rd/Rt = r1
            pc += 4
            continue
        if hw1 >> 12 == 0b0010 and ((hw1 >> 11) & 3) == 0:
            r1 = hw1 & 0xFF if ((hw1 >> 8) & 7) == 1 else r1
        elif (hw1 & 0x700) == 0x100 and hw1 >> 11 in (0b01100, 0b01101, 0b10010, 0b10011, 0b00011, 0b10101):
            r1 = None
        elif hw1 >> 10 == 0b01000100 and (hw1 & 7) == 1:
            r1 = None
        pc += 2
    results[name] = sorted(set(sels))

by_sel = {}
for name, sels in results.items():
    for s in sels:
        by_sel.setdefault(s, []).append(name)
for s in sorted(by_sel):
    names = by_sel[s]
    if show_all or len(names) <= 3:
        print(f"{s:3} (0x{s:02x}): {', '.join(n[1:] for n in names)}")
