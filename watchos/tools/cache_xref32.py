#!/usr/bin/env python3
"""Linear-sweep xref finder for 32-bit dyld v1 caches (armv7/armv7k Thumb).

  cache_xref32.py <cache> <image> <target> [<target> ...]

Prints every instruction inside <image> __TEXT,__text whose pc-relative
address computation (movw/movt + add rX, pc) or literal-pool load resolves to
one of the target addresses, plus every direct bl/blx to a target.

A linear sweep desyncs on inline data, so capstone skipdata is enabled and the
movw/movt tracker is reset at every bx lr / pop {..,pc}.
"""
import importlib.util, os, re, sys

sys.path.insert(0, "/tmp/n31w/pylibs")
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

_here = os.path.dirname(os.path.abspath(__file__))
_spec = importlib.util.spec_from_file_location("cd32", os.path.join(_here, "cache_dis32.py"))
cd32 = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(cd32)

IMM = re.compile(r"#(-?0x[0-9a-fA-F]+|-?\d+)")


def main():
    cache = cd32.Cache(sys.argv[1])
    img = cd32.resolve_image(cache, sys.argv[2])
    targets = set(int(a, 16) for a in sys.argv[3:])
    st = img.sect("__TEXT", "__text")
    if not st:
        raise SystemExit("no __TEXT,__text")
    start, size = st["addr"], st["size"]
    o = cache.off(start)
    code = cache.mm[o:o + size]
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
    md.skipdata = True
    regval = {}
    hits = []
    for insn in md.disasm(code, start):
        mn, ops = insn.mnemonic, insn.op_str
        if mn == "movw":
            m = IMM.search(ops)
            if m:
                regval[ops.split(",")[0].strip()] = int(m.group(1), 0)
            continue
        if mn == "movt":
            r = ops.split(",")[0].strip()
            m = IMM.search(ops)
            if m and r in regval and regval[r] < 0x10000:
                regval[r] |= int(m.group(1), 0) << 16
            continue
        if mn == "add" and ops.endswith(", pc"):
            r = ops.split(",")[0].strip()
            v = regval.get(r)
            if isinstance(v, int):
                tgt = (insn.address + 4) + v
                regval[r] = tgt
                if tgt in targets:
                    hits.append((insn.address, "addr", tgt, "%s %s" % (mn, ops)))
            continue
        if mn in ("bl", "blx") and ops.startswith("#"):
            tgt = int(ops[1:], 0) & ~1
            if tgt in targets:
                hits.append((insn.address, "call", tgt, "%s %s" % (mn, ops)))
            continue
        if mn.startswith("ldr") and "[pc" in ops:
            m = re.search(r"\[pc(?:,\s*#(-?0x[0-9a-fA-F]+|-?\d+))?\]", ops)
            if m:
                disp = int(m.group(1), 0) if m.group(1) else 0
                lit = ((insn.address + 4) & ~3) + disp
                v = cache.u32(lit)
                if v in targets:
                    hits.append((insn.address, "lit", v, "%s %s (lit@%#x)" % (mn, ops, lit)))
            continue
        if (mn == "bx" and ops == "lr") or (mn == "pop" and "pc" in ops):
            regval = {}
            continue
        if mn not in ("str", "str.w", "strb", "strh", "strd", "push", "cmp", "cmn",
                      "tst", "teq", "b", "b.w", "cbz", "cbnz", "nop", "dmb", "dsb",
                      "isb", "vstr", "vpush", "it", "ite", "itt", "ittt", "itttt"):
            r = ops.split(",")[0].strip()
            if r in regval and not ops.startswith("["):
                regval.pop(r, None)
    for a, k, t, txt in hits:
        print("%08x  %-5s %#010x  %s" % (a, k, t, txt))
    print("# %d hit(s) in %s __text (%#x..%#x)" % (len(hits), os.path.basename(img.path), start, start + size))


if __name__ == "__main__":
    main()
