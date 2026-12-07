#!/usr/bin/env python3
"""Annotated Thumb disassembler for 32-bit dyld v1 (armv7/armv7k) shared caches.

Reads everything through the cache mapping table (segment fileoff in a cache image
is image-relative and must NOT be used as a cache file offset).

Usage:
  cache_dis32.py <cache> sections <image-vmaddr-or-path-suffix>
  cache_dis32.py <cache> methods  <image> [ClassName ...]
  cache_dis32.py <cache> selrefs  <image> [substr]
  cache_dis32.py <cache> stubs    <image> [substr]
  cache_dis32.py <cache> dis      <image> <addr> [len]
  cache_dis32.py <cache> probe    <image> <addr> [<addr> ...]
"""
import bisect, mmap, struct, sys

sys.path.insert(0, "/tmp/n31w/pylibs")
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB, CS_OP_MEM, CS_OP_IMM, CS_OP_REG
from capstone.arm import ARM_REG_PC, ARM_REG_SP


class Cache:
    def __init__(self, path):
        self.f = open(path, "rb")
        self.mm = mmap.mmap(self.f.fileno(), 0, access=mmap.ACCESS_READ)
        mo, mc, io, ic = struct.unpack_from("<4I", self.mm, 16)
        self.maps = [struct.unpack_from("<QQQII", self.mm, mo + 32 * i) for i in range(mc)]
        self.images = []
        for i in range(ic):
            address, _mt, _ino, path_off, _fl = struct.unpack_from("<QQQII", self.mm, io + 32 * i)
            p = self.mm[path_off:path_off + 400].split(b"\0", 1)[0].decode(errors="replace")
            self.images.append((address, p))
        self.images.sort()
        self.img_base = [a for a, _ in self.images]

    def off(self, a):
        for s, sz, o, _mp, _ip in self.maps:
            if s <= a < s + sz:
                return o + (a - s)
        return None

    def u32(self, a):
        o = self.off(a)
        return None if o is None else struct.unpack_from("<I", self.mm, o)[0]

    def raw_u32(self, fo):
        return struct.unpack_from("<I", self.mm, fo)[0]

    def raw_cstr(self, fo, maxlen=400):
        e = self.mm.find(b"\0", fo, fo + maxlen)
        if e < 0:
            return None
        return self.mm[fo:e].decode(errors="replace")

    def cstr(self, a, maxlen=256):
        o = self.off(a)
        if o is None:
            return None
        e = self.mm.find(b"\0", o, o + maxlen)
        if e < 0:
            return None
        raw = self.mm[o:e]
        if not raw or any(c < 0x20 or c > 0x7E for c in raw):
            return None
        return raw.decode()

    def image_of(self, a):
        lo, hi = 0, len(self.img_base) - 1
        while lo < hi:
            mid = (lo + hi + 1) // 2
            if self.img_base[mid] <= a:
                lo = mid
            else:
                hi = mid - 1
        if not self.img_base or a < self.img_base[0]:
            return None
        return self.images[lo]

    def class_name_at(self, cls):
        """Resolve an objc_class pointer (any image in the cache) to its name."""
        if not cls or self.off(cls) is None:
            return None
        data = self.u32(cls + 16)
        if not data or self.off(data & ~3) is None:
            return None
        return self.cstr(self.u32((data & ~3) + 16) or 0)


class PlainCache(Cache):
    """A standalone 32-bit Mach-O treated as a one-image 'cache' (segment fileoff
    is a real file offset here, unlike inside a dyld cache)."""

    def __init__(self, path):
        self.f = open(path, "rb")
        self.mm = mmap.mmap(self.f.fileno(), 0, access=mmap.ACCESS_READ)
        magic = struct.unpack_from("<I", self.mm, 0)[0]
        if magic != 0xFEEDFACE:
            raise SystemExit("not a 32-bit little-endian Mach-O: magic " + hex(magic))
        ncmds = struct.unpack_from("<I", self.mm, 16)[0]
        off = 28
        self.maps = []
        base = None
        for _ in range(ncmds):
            cmd, size = struct.unpack_from("<II", self.mm, off)
            if cmd == 1:
                vm, vs, fo, fs, mp, ip, nsects = struct.unpack_from("<7I", self.mm, off + 24)
                if fs:
                    # map only file-backed bytes; __PAGEZERO/__bss have fs == 0
                    self.maps.append((vm, fs, fo, mp, ip))
                    if fo == 0 and base is None:
                        base = vm
            off += size
        if base is None:
            raise SystemExit("no file-backed segment at fileoff 0")
        self.images = [(base, path)]
        self.img_base = [base]


class Image:
    """Mach-O metadata of one image, read via the cache mapping table."""

    def __init__(self, cache, vmaddr, path):
        self.c = cache
        self.base = vmaddr
        self.path = path
        self.segs = []      # (name, vmaddr, vmsize, fileoff, filesize, maxprot, initprot)
        self.sects = []     # dict
        self.symtab = None
        self.dysymtab = None
        self.symoff = None
        self.nsyms = 0
        self.stroff = 0
        self.strsize = 0
        self.indirect = None
        self.nindirect = 0
        self._parse()

    def _parse(self):
        c = self.c
        base = self.base
        if c.u32(base) != 0xFEEDFACE:
            raise SystemExit(f"no Mach-O header at {base:#x}")
        ncmds = c.u32(base + 16)
        off = base + 28
        for _ in range(ncmds):
            cmd, size = c.u32(off), c.u32(off + 4)
            if cmd == 1:  # LC_SEGMENT
                name = c.mm[c.off(off + 8):c.off(off + 8) + 16].rstrip(b"\0").decode()
                vm, vs, fo, fs, _mp, ip, nsects = struct.unpack_from("<7I", c.mm, c.off(off + 24))
                self.segs.append((name, vm, vs, fo, fs, _mp, ip))
                so = off + 56
                for _i in range(nsects):
                    raw = c.mm[c.off(so):c.off(so) + 68]
                    sname = raw[0:16].rstrip(b"\0").decode()
                    gname = raw[16:32].rstrip(b"\0").decode()
                    addr, ssz, soff, align, reloff, nreloc, flags, r1, r2 = struct.unpack_from("<9I", raw, 32)
                    self.sects.append(dict(name=sname, seg=gname, addr=addr, size=ssz,
                                           offset=soff, flags=flags, r1=r1, r2=r2))
                    so += 68
            elif cmd == 2:  # LC_SYMTAB
                self.symoff, self.nsyms, self.stroff, self.strsize = struct.unpack_from("<4I", c.mm, c.off(off + 8))
            elif cmd == 0xB:  # LC_DYSYMTAB
                f = struct.unpack_from("<18I", c.mm, c.off(off + 8))
                self.indirect, self.nindirect = f[12], f[13]
            off += size

    def sect(self, seg, name):
        for s in self.sects:
            if s["seg"] == seg and s["name"] == name:
                return s
        return None

    def sect_at(self, a):
        for s in self.sects:
            if s["addr"] <= a < s["addr"] + s["size"]:
                return s
        return None

    # ---- symbols ----
    def nlist(self, i):
        # symoff/stroff are cache-absolute file offsets, not vmaddrs
        o = self.symoff + i * 12
        strx, ntype, nsect, ndesc, nvalue = struct.unpack_from("<IBBHI", self.c.mm, o)
        return strx, ntype, nsect, ndesc, nvalue

    def sym_name(self, strx):
        if not strx or strx >= self.strsize:
            return None
        return self.c.raw_cstr(self.stroff + strx)

    def func_symbols(self):
        """addr -> name for defined symbols (best effort)."""
        out = {}
        for i in range(self.nsyms):
            strx, ntype, nsect, ndesc, nvalue = self.nlist(i)
            if nvalue and (ntype & 0x0E) == 0x0E:
                nm = self.sym_name(strx)
                if nm:
                    out.setdefault(nvalue & ~1, nm)
        return out

    def indirect_name(self, idx):
        if self.indirect is None or idx >= self.nindirect:
            return None
        si = self.c.raw_u32(self.indirect + idx * 4)
        if si == 0x80000000 or si >= self.nsyms:
            return None
        return self.sym_name(self.nlist(si)[0])

    def stub_map(self):
        """stub addr -> symbol name (via __stubs + indirect symbol table)."""
        out = {}
        st = (self.sect("__TEXT", "__stubs") or self.sect("__TEXT", "__picsymbolstub4")
              or self.sect("__TEXT", "__symbolstub1") or self.sect("__TEXT", "__symbolstub4"))
        if not st or self.indirect is None:
            return out
        esz = st["r2"] or 12
        n = st["size"] // esz
        for i in range(n):
            nm = self.indirect_name(st["r1"] + i)
            if nm:
                out[st["addr"] + i * esz] = nm
        # objc stubs (iOS 8+) are plain thumb code, symbolised by symtab instead
        return out

    # ---- objc ----
    def class_ro(self, cls):
        c = self.c
        data = c.u32(cls + 16)
        if not data:
            return None
        return data & ~3

    def class_name(self, cls):
        c = self.c
        ro = self.class_ro(cls)
        if not ro:
            return None
        return c.cstr(c.u32(ro + 16) or 0)

    def method_list(self, ml):
        c = self.c
        if not ml or c.off(ml) is None:
            return []
        es, cnt = c.u32(ml), c.u32(ml + 4)
        es &= ~3
        if es not in (12, 24) or cnt > 20000:
            return []
        out = []
        for i in range(cnt):
            nmp, typ, imp = c.u32(ml + 8 + i * es), c.u32(ml + 12 + i * es), c.u32(ml + 16 + i * es)
            out.append((c.cstr(nmp) if nmp else None, imp))
        return out

    def all_methods(self):
        """-> {imp_addr: '-[Class sel]'}, plus list of (class, kind, sel, imp)."""
        c = self.c
        imp_map, rows = {}, []
        cl = self.sect("__DATA", "__objc_classlist") or next(
            (s for s in self.sects if s["name"] == "__objc_classlist"), None)
        classes = []
        if cl:
            for i in range(cl["size"] // 4):
                p = c.u32(cl["addr"] + i * 4)
                if p:
                    classes.append(p)
        for cls in classes:
            nm = self.class_name(cls)
            if not nm:
                continue
            ro = self.class_ro(cls)
            for kind, ml in (("-", c.u32(ro + 20)), ("+", c.u32(self.class_ro(c.u32(cls)) + 20) if self.class_ro(c.u32(cls)) else 0)):
                for sel, imp in self.method_list(ml):
                    if imp:
                        imp_map.setdefault(imp & ~1, f"{kind}[{nm} {sel}]")
                        rows.append((nm, kind, sel, imp))
        return imp_map, rows


def resolve_image(cache, arg):
    if arg.startswith("0x"):
        vm = int(arg, 16)
        for a, p in cache.images:
            if a == vm:
                return Image(cache, vm, p)
        return Image(cache, vm, f"vm{vm:x}")
    cand = [(a, p) for a, p in cache.images if p == arg] or \
           [(a, p) for a, p in cache.images if p.endswith(arg)]
    if not cand:
        raise SystemExit(f"image not found: {arg}")
    a, p = cand[0]
    return Image(cache, a, p)


def classify(c, img, v, imp_map, stub_map, funcs):
    if v is None:
        return "?"
    s = img.sect_at(v)
    if s:
        tag = f"{s['seg']},{s['name']}"
        if s["name"] == "__objc_selrefs":
            sel = c.cstr(c.u32(v) or 0)
            return f"selref -> {sel!r}"
        if s["name"] in ("__objc_classrefs", "__objc_superrefs", "__objc_protorefs"):
            p = c.u32(v)
            nm = img.class_name(p) if p else None
            return f"{s['name']} -> class {nm!r} ({p:#x})" if nm else f"{s['name']} -> {p:#x}"
        if s["name"] == "__objc_methname":
            return f"methname {c.cstr(v)!r}"
        if s["name"] in ("__cstring", "__objc_classname"):
            return f"{s['name']} {c.cstr(v)!r}"
        if s["name"] in ("__text", "__objc_stubs", "__stub_helper"):
            nm = imp_map.get(v & ~1) or funcs.get(v & ~1) or stub_map.get(v & ~1)
            return f"{tag} {nm}" if nm else f"{tag}+{v - s['addr']:#x}"
        return f"{tag}+{v - s['addr']:#x}"
    if v < 0x10000:
        return f"#{v:#x}"
    other = c.image_of(v)
    if other:
        return f"{other[1]}+{v - other[0]:#x}"
    t = c.cstr(v)
    if t:
        return f"str {t!r}"
    return f"{v:#x}"


def cmd_dis(c, img, addr, length):
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
    md.detail = True
    imp_map, _rows = img.all_methods()
    stub_map = img.stub_map()
    funcs = img.func_symbols()
    o = c.off(addr)
    if o is None:
        raise SystemExit(f"{addr:#x} not mapped")
    code = c.mm[o:o + length]
    movw = {}
    for insn in md.disasm(code, addr):
        note = ""
        mn = insn.mnemonic
        ops = insn.operands
        if mn.startswith("ldr") and len(ops) == 2 and ops[1].type == CS_OP_MEM and ops[1].mem.base == ARM_REG_PC:
            lit = ((insn.address + 4) & ~3) + ops[1].mem.disp
            v = c.u32(lit)
            note = f"  ; lit@{lit:#x} = {v:#x}  {classify(c, img, v, imp_map, stub_map, funcs)}"
        elif mn in ("bl", "blx") and ops and ops[0].type == CS_OP_IMM:
            t = ops[0].imm
            nm = stub_map.get(t) or imp_map.get(t & ~1) or funcs.get(t & ~1)
            if nm:
                note = f"  ; -> {nm}"
            else:
                other = c.image_of(t)
                note = f"  ; -> {other[1]}+{t - other[0]:#x}" if other else f"  ; -> {t:#x}"
        elif mn == "movw" and len(ops) == 2 and ops[1].type == CS_OP_IMM:
            movw[insn.reg_name(ops[0].reg)] = ops[1].imm
        elif mn == "movt" and len(ops) == 2 and ops[1].type == CS_OP_IMM:
            r = insn.reg_name(ops[0].reg)
            if r in movw:
                v = movw[r] | (ops[1].imm << 16)
                note = f"  ; {r}={v:#x}  {classify(c, img, v, imp_map, stub_map, funcs)}"
            else:
                note = f"  ; hi={ops[1].imm:#x} (no movw seen)"
        print(f"{insn.address:08x}  {insn.mnemonic:8s} {insn.op_str:34s}{note}")
        if mn == "bx" and insn.op_str == "lr":
            break
        if mn == "pop" and "pc" in insn.op_str:
            break


SYMPTR = ("__nl_symbol_ptr", "__la_symbol_ptr", "__got")


def slot_info(c, img, slot):
    """What does the data slot at 'slot' mean? -> (kind, text)"""
    s = img.sect_at(slot)
    if not s:
        other = c.image_of(slot)
        return ("data", (other[1] + "+" + hex(slot - other[0])) if other else hex(slot))
    n = s["name"]
    if n == "__objc_selrefs":
        return ("sel", c.cstr(c.u32(slot) or 0) or hex(c.u32(slot) or 0))
    if n in ("__objc_classrefs", "__objc_superrefs"):
        p = c.u32(slot)
        return ("class", c.class_name_at(p) or hex(p or 0))
    if n in SYMPTR:
        idx = s["r1"] + (slot - s["addr"]) // 4
        return ("sym", img.indirect_name(idx) or ("idx%d" % idx))
    if n == "__objc_methname":
        return ("methname", c.cstr(slot) or "?")
    if n in ("__cstring", "__objc_classname"):
        return ("str", c.cstr(slot) or "?")
    if n == "__cfstring":
        # 32-bit __cfstring layout: {isa, flags, cStr, length}
        return ("cfstring", c.cstr(c.u32(slot + 8) or 0) or "?")
    return ("data", s["seg"] + "," + n + "+" + hex(slot - s["addr"]))


def sym_at(c, img, addr, imp_map, stub_map, funcs):
    nm = stub_map.get(addr) or imp_map.get(addr & ~1) or funcs.get(addr & ~1)
    if nm:
        return nm
    other = c.image_of(addr)
    return (other[1].split("/")[-1] + "+" + hex(addr - other[0])) if other else hex(addr)


def walk(c, img, start, code, imp_map, stub_map, funcs):
    """Disassemble and yield (insn, None, note) for every instruction, plus
    (insn, kind, text) reference events for slots and call targets.

    Register and stack-spilled values are tracked, so a slot address built with
    movw/movt + add pc, spilled to the stack and dereferenced later is still
    reported (that is how addLayer: reaches setLayer:/orderAbove:)."""
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
    md.detail = True
    NOWRITE = ("str", "str.w", "strb", "strh", "strd", "push", "cmp", "cmn",
               "tst", "teq", "bl", "blx", "b", "bx", "cbz", "cbnz", "vstr",
               "vpush", "nop", "dsb", "dmb", "isb")
    regval, stack = {}, {}
    for insn in md.disasm(code, start):
        if insn.id == 0:
            yield insn, None, ""
            continue
        mn, ops = insn.mnemonic, insn.operands
        note = ""
        handled = False
        if mn == "movw" and len(ops) == 2 and ops[1].type == CS_OP_IMM:
            regval[insn.reg_name(ops[0].reg)] = ops[1].imm
            handled = True
        elif mn == "movt" and len(ops) == 2 and ops[1].type == CS_OP_IMM:
            r = insn.reg_name(ops[0].reg)
            lo = regval.get(r)
            if isinstance(lo, int) and lo < 0x10000:
                regval[r] = lo | (ops[1].imm << 16)
            handled = True
        elif mn == "add" and len(ops) == 2 and insn.op_str.endswith(", pc"):
            r = insn.reg_name(ops[0].reg)
            v = regval.get(r)
            if isinstance(v, int):
                regval[r] = (insn.address + 4) + v
                k, t = slot_info(c, img, regval[r])
                note = "  ; " + r + "=" + hex(regval[r]) + " " + k + "=" + t
                yield insn, k, t
            handled = True
        elif mn == "add" and len(ops) == 3 and ops[1].type == CS_OP_REG \
                and insn.reg_name(ops[1].reg) == "sp" and ops[2].type == CS_OP_IMM:
            regval[insn.reg_name(ops[0].reg)] = ("sp", ops[2].imm)
            handled = True
        elif mn.startswith("ldr") and len(ops) == 2 and ops[1].type == CS_OP_MEM:
            dst = insn.reg_name(ops[0].reg)
            base = ops[1].mem.base
            disp = ops[1].mem.disp
            handled = True
            if base == ARM_REG_PC:
                lit = ((insn.address + 4) & ~3) + disp
                k, t = slot_info(c, img, lit)
                note = "  ; lit@" + hex(lit) + " " + k + "=" + t
                yield insn, k, t
                v = c.u32(lit)
                if v is not None:
                    regval[dst] = v
            elif base == ARM_REG_SP:
                v = stack.get(disp)
                if v is None:
                    regval.pop(dst, None)
                else:
                    regval[dst] = v
                    if isinstance(v, int):
                        k, t = slot_info(c, img, v)
                        note = "  ; [sp+" + hex(disp) + "]=" + hex(v) + " " + k + "=" + t
            else:
                bv = regval.get(insn.reg_name(base))
                if isinstance(bv, int):
                    addr = bv + disp
                    k, t = slot_info(c, img, addr)
                    note = "  ; [" + hex(addr) + "] " + k + "=" + t
                    yield insn, k, t
                    v = c.u32(addr)
                    if v is None:
                        regval.pop(dst, None)
                    else:
                        regval[dst] = v
                else:
                    regval.pop(dst, None)
        elif mn.startswith("str") and len(ops) == 2 and ops[1].type == CS_OP_MEM:
            handled = True
            if ops[1].mem.base == ARM_REG_SP:
                src = regval.get(insn.reg_name(ops[0].reg))
                if src is not None:
                    stack[ops[1].mem.disp] = src
        elif mn == "mov" and len(ops) == 2 and ops[1].type == CS_OP_REG:
            v = regval.get(insn.reg_name(ops[1].reg))
            if v is None:
                regval.pop(insn.reg_name(ops[0].reg), None)
            else:
                regval[insn.reg_name(ops[0].reg)] = v
            handled = True
        elif mn in ("bl", "blx") and ops and ops[0].type == CS_OP_IMM:
            nm = sym_at(c, img, ops[0].imm, imp_map, stub_map, funcs)
            note = "  ; -> " + nm
            yield insn, "call", nm
            handled = True
        if not handled and ops and ops[0].type == CS_OP_REG and mn not in NOWRITE:
            regval.pop(insn.reg_name(ops[0].reg), None)
        yield insn, None, note


def cmd_dis2(c, img, addr, length):
    imp_map, _rows = img.all_methods()
    stub_map, funcs = img.stub_map(), img.func_symbols()
    o = c.off(addr)
    if o is None:
        raise SystemExit(hex(addr) + " not mapped")
    for insn, kind, text in walk(c, img, addr, c.mm[o:o + length], imp_map, stub_map, funcs):
        if kind is None:
            print("%08x  %-8s %-34s%s" % (insn.address, insn.mnemonic, insn.op_str, text))
            if (insn.mnemonic == "bx" and insn.op_str == "lr") or \
               (insn.mnemonic == "pop" and "pc" in insn.op_str):
                break


def fn_index(img):
    imp_map, _rows = img.all_methods()
    stub_map, funcs = img.stub_map(), img.func_symbols()
    names = dict(funcs)
    names.update(imp_map)
    return sorted(names), names, imp_map, stub_map, funcs


def fn_refs(c, img):
    """Per-function reference sets, by disassembling each known entry point
    (objc IMPs + symtab functions) until its return. A linear sweep of __text
    desyncs: capstone stops at the first undecodable word."""
    imp_map, _rows = img.all_methods()
    stub_map, funcs = img.stub_map(), img.func_symbols()
    names = dict(funcs)
    names.update(imp_map)
    st = img.sect("__TEXT", "__text")
    text_end = st["addr"] + st["size"]
    bounds = sorted(a for a in names if st["addr"] <= a < text_end)
    per = {}
    for i, start in enumerate(bounds):
        nxt = bounds[i + 1] if i + 1 < len(bounds) else text_end
        limit = min(nxt, start + 0x4000)
        o = c.off(start)
        if o is None:
            continue
        d = per.setdefault(names[start], {"addr": start, "sel": [], "cls": [], "sym": [],
                                        "call": [], "str": [], "other": []})
        for insn, kind, text in walk(c, img, start, c.mm[o:o + (limit - start)], imp_map, stub_map, funcs):
            if kind is None:
                if (insn.mnemonic == "bx" and insn.op_str == "lr") or \
                   (insn.mnemonic == "pop" and "pc" in insn.op_str):
                    break
                continue
            key = {"sel": "sel", "class": "cls", "sym": "sym", "call": "call",
                   "str": "str", "cfstring": "str", "methname": "str"}.get(kind, "other")
            if text not in d[key]:
                d[key].append(text)
    return per


def cmd_scan(c, img, sub):
    for fn, d in sorted(fn_refs(c, img).items(), key=lambda x: x[1]["addr"]):
        if sub and sub.lower() not in fn.lower():
            continue
        print(fn + "  @" + hex(d["addr"]))
        for key, label in (("sel", "sel"), ("cls", "class"), ("sym", "extern"),
                           ("call", "call"), ("str", "str"), ("other", "other")):
            if d[key]:
                print("    %-6s %s" % (label, ", ".join(d[key])))


def cmd_users(c, img, needle):
    for fn, d in sorted(fn_refs(c, img).items(), key=lambda x: x[1]["addr"]):
        hits = []
        for key, label in (("sel", "sel"), ("cls", "class"), ("sym", "sym"),
                           ("call", "call"), ("str", "str"), ("other", "other")):
            for t in d[key]:
                if needle.lower() in str(t).lower():
                    hits.append(label + "=" + t)
        if hits:
            print(fn + "  @" + hex(d["addr"]))
            for h in hits:
                print("    " + h)


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        raise SystemExit(2)
    with open(sys.argv[1], "rb") as fh:
        magic = fh.read(4)
    if magic == b"\xce\xfa\xed\xfe":
        # standalone Mach-O: the file itself is the image
        cache = PlainCache(sys.argv[1])
        mode = sys.argv[2]
        img = Image(cache, cache.img_base[0], sys.argv[1])
        rest = sys.argv[3:]
    else:
        if len(sys.argv) < 4:
            print(__doc__)
            raise SystemExit(2)
        cache = Cache(sys.argv[1])
        mode = sys.argv[2]
        img = resolve_image(cache, sys.argv[3])
        rest = sys.argv[4:]
    if mode == "sections":
        print(f"image {img.path} base={img.base:#x}")
        for n, vm, vs, fo, fs, mp, ip in img.segs:
            print(f"  seg {n:16s} vm={vm:#010x} vs={vs:#x} fo={fo:#x} fs={fs:#x} prot={mp}/{ip}")
        for s in img.sects:
            print(f"    {s['seg']:12s} {s['name']:20s} addr={s['addr']:#010x} size={s['size']:#x} r1={s['r1']} r2={s['r2']}")
        print(f"  symtab nsyms={img.nsyms} indirect={img.nindirect}")
    elif mode == "methods":
        imp_map, rows = img.all_methods()
        want = set(rest)
        for nm, kind, sel, imp in rows:
            if not want or nm in want:
                print(f"{nm:30s} {kind}{sel or '?':46s} imp={imp:#x}")
    elif mode == "selrefs":
        s = img.sect("__DATA", "__objc_selrefs")
        if not s:
            raise SystemExit("no __objc_selrefs")
        sub = rest[0].lower() if rest else ""
        for i in range(s["size"] // 4):
            a = s["addr"] + i * 4
            sel = cache.cstr(cache.u32(a) or 0)
            if sel and sub in sel.lower():
                print(f"{a:#010x} {sel}")
    elif mode == "stubs":
        sm = img.stub_map()
        sub = rest[0].lower() if rest else ""
        for a, nm in sorted(sm.items()):
            if sub in nm.lower():
                print(f"{a:#010x} {nm}")
    elif mode == "probe":
        imp_map, _rows = img.all_methods()
        stub_map = img.stub_map()
        funcs = img.func_symbols()
        for a in rest:
            addr = int(a, 16)
            s = img.sect_at(addr)
            print(f"{addr:#010x}  section={s['seg'] + ',' + s['name'] if s else '-'}")
            for i in range(8):
                w = cache.u32(addr + i * 4)
                print(f"    +{i * 4:#04x} {w:#010x}  {classify(cache, img, w, imp_map, stub_map, funcs)}")
    elif mode == "dis":
        addr = int(rest[0], 16)
        ln = int(rest[1], 16) if len(rest) > 1 else 0x180
        cmd_dis2(cache, img, addr, ln)
    elif mode == "syms":
        sub = rest[0].lower() if rest else ""
        for i in range(img.nsyms):
            strx, ntype, nsect, ndesc, nvalue = img.nlist(i)
            nm = img.sym_name(strx)
            if nm and sub in nm.lower():
                print("%#010x  %s" % (nvalue, nm))
    elif mode == "scan":
        cmd_scan(cache, img, rest[0] if rest else "")
    elif mode == "users":
        cmd_users(cache, img, rest[0])
    else:
        raise SystemExit(f"unknown mode {mode}")


if __name__ == "__main__":
    main()
