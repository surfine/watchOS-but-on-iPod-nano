#!/usr/bin/env python3
"""Disassemble a Thumb-2 function of a 32-bit Mach-O (dyld-cache split images included).

Usage: python3 -I disasm32.py <macho> <hexaddr> [length-hex] --cache <dyld_shared_cache> [--split <dir>]
Follows pc-relative literal loads and the image's ARM-mode import stubs so the listing
shows selector names, class names, constants, ivar offsets and the ObjC method behind
a called address (e.g. blx -> objc_msgSend "foo:", r1 = "foo:").
"""
import bisect, mmap, re, struct, subprocess, sys, tempfile, os
from pathlib import Path

args = sys.argv[1:]
cache = split = None
if "--cache" in args:
    cache = args[args.index("--cache") + 1]
    del args[args.index("--cache"): args.index("--cache") + 2]
if "--split" in args:
    split = Path(args[args.index("--split") + 1])
    del args[args.index("--split"): args.index("--split") + 2]
path, start = args[0], int(args[1], 16)
length = int(args[2], 16) if len(args) > 2 else 0x300
start &= ~1
d = open(path, "rb").read()
segs = []
ncmds = struct.unpack_from("<I", d, 16)[0]; off = 28
symoff = nsyms = stroff = 0
for _ in range(ncmds):
    cmd, size = struct.unpack_from("<II", d, off)
    if cmd == 1:
        segs.append((d[off + 8:off + 24].rstrip(b"\0").decode(),) + struct.unpack_from("<4I", d, off + 24))
    elif cmd == 0x2:
        symoff, nsyms, stroff, _ = struct.unpack_from("<4I", d, off + 8)
    off += size
def fo(a):
    for n, vm, sz, f, fs in segs:
        if vm <= a < vm + sz and a - vm < fs:
            return a - vm + f
cd = cmaps = None
images = []
if cache:
    cfh = open(cache, "rb"); cd = mmap.mmap(cfh.fileno(), 0, access=mmap.ACCESS_READ)
    mo, mc, io, ic = struct.unpack_from("<4I", cd, 16)
    cmaps = [struct.unpack_from("<QQQII", cd, mo + 32 * i) for i in range(mc)]
    for i in range(ic):
        address, _, _, path_offset, _ = struct.unpack_from("<QQQII", cd, io + 32 * i)
        images.append((address, cd[path_offset:path_offset + 160].split(b"\0", 1)[0].decode()))
    images.sort()
def rd(a):
    f = fo(a)
    if f is not None:
        return struct.unpack_from("<I", d, f)[0]
    if cd is not None:
        for s, sz, o, *_ in cmaps:
            if s <= a < s + sz:
                return struct.unpack_from("<I", cd, o + a - s)[0]
def cstr(a):
    if a is None or a < 0x1000:
        return None
    f = fo(a); src = d if f is not None else None
    if f is None and cd is not None:
        for s, sz, o, *_ in cmaps:
            if s <= a < s + sz:
                f = o + a - s; src = cd
    if f is None or f >= len(src):
        return None
    e = src.find(b"\0", f, f + 120)
    raw = src[f:e]
    if not raw or any(c < 0x20 or c > 0x7E for c in raw):
        return None
    return raw.decode()

# --- symbols (own image first, others lazily from the split dir) ---
symtab = {}
def symbols(p):
    if p in symtab:
        return symtab[p]
    out = []
    try:
        data = p.read_bytes()
        n = struct.unpack_from("<I", data, 16)[0]; o = 28
        for _ in range(n):
            cmd, size = struct.unpack_from("<II", data, o)
            if cmd == 0x2:
                so, ns, st, _ = struct.unpack_from("<4I", data, o + 8)
                for i in range(ns):
                    strx, typ, sect, desc, value = struct.unpack_from("<IBBhI", data, so + 16 * i)
                    if value and (typ & 0x0E) == 0x0E and (typ & 0xE0) != 0x40:
                        e2 = data.find(b"\0", st + strx)
                        out.append((value & ~1, data[st + strx:e2].decode()))
                break
            o += size
        out.sort()
    except OSError:
        pass
    symtab[p] = (out, [v for v, _ in out])
    return symtab[p]
syms = symbols(Path(path))
def nearest(a):
    if a is None:
        return None
    if fo(a) is not None:
        vals = syms[1]
        i = bisect.bisect_right(vals, a) - 1
        if i >= 0:
            return f"{syms[0][i][1]}+0x{a - syms[0][i][0]:x}"
    if cd is not None:
        i = bisect.bisect_right([b for b, _ in images], a) - 1
        if i >= 0 and split is not None:
            sp = split / images[i][1].lstrip("/")
            if sp.is_file():
                names, vals = symbols(sp)
                j = bisect.bisect_right(vals, a) - 1
                if j >= 0 and a - vals[j] < 0x2000:
                    return f"{names[j][1]}+0x{a - vals[j]:x}"
            return f"{Path(images[i][1]).name}+0x{a - images[i][0]:x}"
    return None

# --- ObjC classes / method IMPs of this image ---
classes = {}
imps = {}
data_segs = [s for s in segs if s[0] == "__DATA"]
for n, vm, sz, f, fs in data_segs:
    for p in range(f, min(f + fs, len(d)) - 20, 4):
        dp = struct.unpack_from("<I", d, p + 16)[0]
        if not dp or fo(dp & ~7) is None:
            continue
        nptr = rd((dp & ~7) + 16)
        nm = cstr(nptr) if nptr else None
        if nm and nm[0].isalpha() and 0 < rd((dp & ~7) + 8) < 0x100000:
            classes[vm + (p - f)] = (nm, rd((dp & ~7) + 20))
def method_list(lst, label):
    lf = fo(lst)
    if not lst or lf is None or lf + 8 > len(d):
        return
    es, cnt = struct.unpack_from("<II", d, lf)
    if es & ~3 not in (12, 24) or cnt > 6000 or lf + 8 + cnt * (es & ~3) > len(d):
        return
    for i in range(cnt):
        nmp, tp, imp = struct.unpack_from("<3I", d, lf + 8 + i * (es & ~3))
        sel = cstr(nmp)
        if sel:
            imps[imp & ~1] = f"{label}[{sel}]"
for a, (nm, ml) in classes.items():
    meta = classes.get(rd(a))
    method_list(ml, f"-{nm} ")
    if meta:
        method_list(meta[1], f"+{nm} ")
for n, vm, sz, f, fs in data_segs:   # categories: {name, cls, instanceMethods, classMethods, ...}
    for p in range(f, min(f + fs, len(d)) - 16, 4):
        cls = struct.unpack_from("<I", d, p + 4)[0]
        if cls in classes and cstr(struct.unpack_from("<I", d, p)[0]):
            method_list(struct.unpack_from("<I", d, p + 8)[0], f"-[{classes[cls][0]}](cat) ")
            method_list(struct.unpack_from("<I", d, p + 12)[0], f"+[{classes[cls][0]}](cat) ")
def class_name(v):
    if v is None or fo(v) is None and cd is None:
        return None
    if v in classes:
        return classes[v][0]
    ro = rd(v + 16)
    if ro is None:
        return None
    ro &= ~7
    nm = cstr(rd(ro + 16))
    if nm and re.fullmatch(r"[A-Za-z_]\w*", nm) and 0 < (rd(ro + 8) or 0) < 0x100000:
        return nm
    return None

def cfstr(v):
    if v is None or v < 0x1000:
        return None
    isa = rd(v)
    if isa is None or class_name(isa) not in ("__NSCFConstantString", "NSConstantString", "__NSCFString"):
        return None
    return cstr(rd(v + 8))

def stub(a):
    """ARM/Thumb import stub -> (target addr, indirections) or None."""
    w0, w1, w2 = rd(a), rd(a + 4), rd(a + 8)
    if w0 == 0xe59fc004 and w1 == 0xe08fc00c:
        ptr = rd(a + 12) + a + 12
        tgt = rd(ptr) if w2 == 0xe59cf000 else None
        return ptr, tgt
    if w0 == 0xc004f8df and w1 == 0x476044fc:
        return None, rd(a + 8) + a + 8
    return None, None
def call_note(t):
    if t is None:
        return ""
    ptr, tgt = stub(t)
    if ptr is not None:
        v = rd(ptr)
        s = nearest(v)
        if v is None:
            return f"   ; -> [{ptr:x}] (unreadable)"
        return f"   ; -> [{ptr:x}] = {v:#x} {s or ''}" + (f"  (ivar/const {v:#x})" if s is None else "")
    if tgt is not None:
        s = nearest(tgt) or imps.get(tgt & ~1)
        return f"   ; -> {tgt & ~1:x} {s or ''}"
    s = nearest(t) or imps.get(t & ~1)
    return f"   ; -> {s or hex(t)}" if s else ""

foff = fo(start)
chunk = d[foff:foff + length]
def macho_object(addr, data):
    hdr = struct.pack("<7I", 0xFEEDFACE, 12, 9, 1, 1, 56 + 68, 0)
    seg = struct.pack("<II16s8I", 1, 56 + 68, b"", addr, (len(data) + 15) & ~15,
                      0x100, len(data), 7, 7, 1, 0)
    sect = struct.pack("<16s16s9I", b"__text", b"__TEXT", addr, len(data), 0x100, 2, 0, 0, 0x80000400, 0, 0)
    return hdr + seg + sect + b"\0" * (0x100 - (28 + 56 + 68)) + data
with tempfile.NamedTemporaryFile(delete=False, suffix=".o") as t:
    t.write(macho_object(start, chunk)); tmp = t.name
out = subprocess.run(["xcrun", "llvm-objdump", "-D", "--triple=thumbv7-apple-ios", tmp],
                     capture_output=True, text=True)
os.unlink(tmp)
if out.returncode != 0:
    sys.exit(out.stderr)
ins = []
for line in out.stdout.splitlines():
    m = re.match(r"\s*([0-9a-f]+):\s+(?:[0-9a-f]{2,8} )+\s*(\S+)\s*(.*)", line)
    if m:
        ins.append((int(m.group(1), 16), m.group(2), m.group(3).strip()))
title = imps.get(start) or nearest(start)
if title:
    print(f"; {start:x}  {title}")
regs = {}     # register -> constant value
rstr = {}     # register -> string the constant points at
NOWRITE = {"str", "strb", "strh", "strt", "strbt", "strht", "cmp", "cmn", "tst", "teq", "push", "vstr", "vst", "pld"}
for a, mn, ops in ins:
    note = ""
    o = ops.split(";")[0].strip().rstrip("!")
    parts = [p.strip() for p in o.split(",")]
    p0 = parts[0]
    if mn in ("movw",) and re.fullmatch(r"r\d+|ip|lr|fp|sb|sl", p0):
        regs[p0] = int(parts[1].lstrip("#"), 0)
    elif mn in ("movt",) and p0 in regs:
        regs[p0] |= int(parts[1].lstrip("#"), 0) << 16
    elif mn in ("mov", "mov.w", "movs", "movs.w", "mvn", "mvn.s", "mvns", "mvns.w") and len(parts) == 2 and parts[1].startswith("#"):
        regs[p0] = int(parts[1].lstrip("#"), 0)
    elif mn in ("add", "add.w", "addw", "sub", "sub.w", "subw", "adr") and p0 in regs and parts[-1] == "pc" and len(parts) <= 3:
        pc = ((a + 4) & ~3) if mn == "adr" else (a + 4)
        regs[p0] += pc if not mn.startswith("sub") else -pc
    elif mn in ("add", "add.w", "adds", "sub", "sub.w", "subs") and p0 in regs and len(parts) == 3 and parts[2].startswith("#"):
        v = int(parts[2].lstrip("#"), 0)
        regs[p0] += -v if mn.startswith("sub") else v
    elif mn.startswith("ldr") and len(parts) == 2 and not mn.endswith("b") and not mn.endswith("h") and not mn.endswith("d") and "pc" not in o:
        mm = re.match(r"(r\d+|ip|lr|fp|sb|sl),\s*\[(\w+)(?:,\s*#(-?\w+))?\]", o)
        if mm and mm.group(2) in regs:
            addr = regs[mm.group(2)] + (int(mm.group(3), 0) if mm.group(3) else 0)
            v = rd(addr)
            if v is not None:
                s = cstr(v)
                if not s and v is not None and v > 0x1000:
                    isa = rd(v)
                    cn0 = class_name(isa) if isa else None
                    if cn0 in ("__NSCFConstantString", "NSConstantString", "__NSCFString"):
                        s = cstr(rd(v + 8))
                        note = f'   ; ={v:#x} @"{s}"'
                        regs[mm.group(1)] = v
                        rstr[mm.group(1)] = s
                        print(f"{a:8x}: {mn:10} {o}{note}")
                        continue
                cn = class_name(v) if not s else None
                note = f"   ; ={v:#x}" + (f' "{s}"' if s else "") + (f" class {cn}" if cn else "") + \
                       (f" (ivar off {v})" if v < 0x1000 and not s and not cn else "")
                regs[mm.group(1)] = v
                rstr[mm.group(1)] = s
                if not s:
                    rstr.pop(mm.group(1), None)
            else:
                regs.pop(mm.group(1), None); rstr.pop(mm.group(1), None)
    elif mn in ("bl", "blx", "b", "b.w", "b.n", "blx.n", "bl.n", "bx") or mn.startswith("b.") or mn.startswith("bl"):
        pass
    elif p0 in regs and re.fullmatch(r"r\d+|ip|lr", p0) and mn not in NOWRITE:
        regs.pop(p0, None); rstr.pop(p0, None)
    if mn in ("bl", "blx", "b", "b.w", "b.n", "blx.n", "bl.n") or mn.startswith("cbz") or mn.startswith("cbnz"):
        mt = re.search(r"0x([0-9a-f]+)", o)
        if mt and not mn.startswith("cb"):
            t = int(mt.group(1), 16)
            note = call_note(t) or note
            for r in ("r2", "r3"):
                c = cfstr(regs.get(r))
                if c is not None:
                    note += f'  {r}=@"{c}"'
            if "_objc_msgSend" in note:
                sel = rstr.get("r1") or (f"sel@{regs['r1']:#x}" if "r1" in regs else "?")
                cls = class_name(regs.get("r0")) if "r0" in regs else None
                note += f'  ; {cls + " " if cls else ""}"{sel}"' if sel != "?" else ""
        if mn.startswith("bl"):
            for r in ("r0", "r1", "r2", "r3", "r12", "ip", "lr"):
                regs.pop(r, None); rstr.pop(r, None)
    print(f"{a:8x}: {mn:10} {o}{note}")
