#!/usr/bin/env python3
"""Disassemble an image inside a dyld shared cache and annotate pc-relative loads
with the selector (or class) they point at.

cache_dis32.py prints the pc-relative target of "add rX, pc" with a wrong base, so the
selector names it shows are garbage. This tool recomputes the target itself
(Thumb PC = (addr + 4) & ~3) and resolves it through __DATA_CONST,__objc_selrefs /
__DATA_CONST,__objc_classrefs.

Usage:
  cache_annot.py <cache> <image-path-suffix> <addr> [length]
"""
import re, struct, sys

sys.path.insert(0, "/tmp/n31w/pylibs")
from cache_dis32 import Cache, resolve_image


def sections(cache, img):
    out = {}
    for seg in ("__DATA_CONST", "__DATA", "__TEXT"):
        for s in img.sects:
            if s["seg"] == seg:
                out[(s["seg"], s["name"])] = s
    return out


def build_maps(cache, img):
    selrefs, classrefs = {}, {}
    for s in img.sects:
        if s["name"] == "__objc_selrefs":
            for a in range(s["addr"], s["addr"] + s["size"], 4):
                p = cache.u32(a)
                nm = cache.cstr(p, 200) if p else None
                if nm:
                    selrefs[a] = nm
        elif s["name"] == "__objc_classrefs":
            for a in range(s["addr"], s["addr"] + s["size"], 4):
                p = cache.u32(a)
                if p:
                    nm = cache.class_name_at(p) if hasattr(cache, "class_name_at") else None
                    classrefs[a] = ("class", nm) if nm else ("ptr", "%#x" % p)
    return selrefs, classrefs


def main():
    cache = Cache(sys.argv[1])
    img = resolve_image(cache, sys.argv[2])
    addr = int(sys.argv[3], 16)
    length = int(sys.argv[4], 0) if len(sys.argv) > 4 else 256
    selrefs, classrefs = build_maps(cache, img)

    from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
    md.detail = False
    o = cache.off(addr)
    code = cache.mm[o:o + length]
    regs = {}
    for ins in md.disasm(code, addr):
        txt = "%08x  %-28s" % (ins.address, ins.mnemonic + " " + ins.op_str)
        m = re.match(r"^r(d+)$", ins.op_str.split(",")[0].strip())
        target = None
        if ins.mnemonic.startswith("movw"):
            parts = [p.strip() for p in ins.op_str.split(",")]
            if len(parts) == 2 and parts[0].startswith("r") and parts[1].startswith("#"):
                regs[parts[0]] = int(parts[1][1:], 0)
        elif ins.mnemonic.startswith("movt"):
            parts = [p.strip() for p in ins.op_str.split(",")]
            if len(parts) == 2 and parts[0].startswith("r") and parts[1].startswith("#"):
                hi = int(parts[1][1:], 0)
                regs[parts[0]] = (regs.get(parts[0], 0) & 0xFFFF) | (hi << 16)
        elif ins.mnemonic == "add" and "pc" in ins.op_str:
            parts = [p.strip() for p in ins.op_str.split(",")]
            if len(parts) == 2 and parts[0] in regs:
                pc = (ins.address + 4) & ~3
                target = pc + regs[parts[0]]
        if target is not None:
            nm = selrefs.get(target)
            if nm:
                txt += "  ; sel=%s" % nm
            else:
                cr = classrefs.get(target)
                if cr:
                    txt += "  ; %s=%s" % (cr[0], cr[1])
                else:
                    txt += "  ; [pc-rel %#x]" % target
        print(txt)


if __name__ == "__main__":
    main()
