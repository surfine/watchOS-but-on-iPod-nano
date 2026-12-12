"""Differential execution: original armv7k Thumb-2 on QEMU's Cortex-A7 model vs the
NanoTranslate output on QEMU's ARM1176 model (both through Unicorn, which is QEMU
TCG). The ARM1176 model raises UC_ERR_INSN_INVALID on any ARMv7-only encoding, so a
passing run also proves the translated path executed only ARMv6 instructions.

Memory: the dyld cache is paged in lazily (64 KiB chunks) at its own VM addresses;
the translated run overlays the entry stubs on the text pages and maps the blob.
"""
import os, struct
from unicorn import Uc, UcError, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_ARM, UC_HOOK_MEM_UNMAPPED, UC_HOOK_BLOCK, \
    UC_HOOK_CODE, UC_PROT_ALL
from unicorn import arm_const as U

CHUNK = 0x10000
STACK_TOP = 0x7F000000
STACK_SIZE = 0x100000
SENTINEL = 0x7FF00000
HEAP = 0x60000000
COMMPAGE = 0xFFFF0000
DBANK = 0x62000000

# Cache slide (WO-08): the shared region is mapped at its file VM address + SLIDE.
# Tests keep using original (unslid) addresses from the manifest and add m.slide.
SLIDE = int(os.environ.get("NT_SLIDE", "0"), 0)


def slid_reader(cache, slide):
    """read(addr, n) of the cache as a loader maps it at +slide: bytes come from
    addr-slide and every word the slide info marks gets +slide. Pages outside the
    cache read as zeros; a request with no cache page at all raises KeyError."""
    if not slide:
        return cache.read
    pages = cache.slide_pages()

    def read(a, n):
        out = bytearray()
        hit = False
        p = a & ~0xFFF
        while p < a + n:
            try:
                pg = bytearray(cache.read(p - slide, 0x1000))
                hit = True
            except KeyError:
                pg = bytearray(0x1000)
            pg += bytes(0x1000 - len(pg))
            bm = pages.get(p - slide)
            if bm:
                for k in range(1024):
                    if bm[k >> 3] >> (k & 7) & 1:
                        v = struct.unpack_from("<I", pg, 4 * k)[0]
                        struct.pack_into("<I", pg, 4 * k, (v + slide) & 0xFFFFFFFF)
            out += pg
            p += 0x1000
        if not hit:
            raise KeyError(hex(a))
        o = a & 0xFFF
        return bytes(out[o:o + n])
    return read


CALLEE_SAVED = ["R4", "R5", "R6", "R7", "R8", "R9", "R10", "R11", "SP"]
RESULT = ["R0", "R1"]


class Machine:
    def __init__(self, read_cache, cpu, stubs=None, blob=None, blob_base=None, count=False, mapped_ok=None,
                 slide=None):
        # stubs: {slid address: bytes}; blob: already relocated (see load_manifest)
        self.slide = SLIDE if slide is None else slide
        if self.slide:   # read_cache is DyldCache.read: map the cache the way the loader does
            read_cache = slid_reader(read_cache.__self__, self.slide)
        self.read_cache = read_cache
        self.uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
        self.uc.ctl_set_cpu_model(cpu)
        self.stubs = stubs or {}
        self.mapped = set()
        self.mapped_ok = mapped_ok
        self.uc.hook_add(UC_HOOK_MEM_UNMAPPED, self._fault)
        self.uc.mem_map(STACK_TOP - STACK_SIZE, STACK_SIZE)
        self.uc.mem_map(SENTINEL, 0x1000)
        self.uc.hook_add(UC_HOOK_CODE, self._at_sentinel, begin=SENTINEL, end=SENTINEL + 0xFFF)
        self.uc.mem_map(HEAP, 0x1000000)
        self.uc.mem_map(COMMPAGE, 0x10000)
        if blob:
            size = (len(blob) + 0xFFF) & ~0xFFF
            self.uc.mem_map(blob_base, size)
            self.uc.mem_write(blob_base, blob)
        self.insn_count = 0
        if count:
            self.uc.hook_add(UC_HOOK_CODE, self._count)
        # VFP on
        try:
            self.uc.reg_write(U.UC_ARM_REG_C1_C0_2, self.uc.reg_read(U.UC_ARM_REG_C1_C0_2) | (0xF << 20))
        except Exception:
            pass
        self.uc.reg_write(U.UC_ARM_REG_FPEXC, 0x40000000)
        # per-thread D bank for d16-d31 that did not fit in free registers (TPIDRURW)
        self.uc.mem_map(DBANK, 0x1000)
        self.uc.reg_write(U.UC_ARM_REG_CP_REG, (15, 0, 0, 13, 0, 0, 2, DBANK))
        self.heap_ptr = HEAP

    def guard(self, allowed, lo, hi, describe=None):
        """Stop when code runs in [lo,hi) outside `allowed` (sorted (start,end) list): that
        is original Thumb-2 code nobody translated, which an ARM1176 misexecutes
        silently (e.g. as half of a BL) instead of trapping."""
        import bisect
        starts = [a for a, b in allowed]
        def hook(uc, addr, size, ud):
            k = bisect.bisect_right(starts, addr) - 1
            if k >= 0 and addr < allowed[k][1]:
                return
            self.escaped = addr
            uc.emu_stop()
        self.escaped = None
        self.describe = describe
        self.uc.hook_add(UC_HOOK_BLOCK, hook, begin=lo, end=hi)

    def _at_sentinel(self, uc, addr, size, ud):
        self.returned_at = addr
        uc.emu_stop()

    def _count(self, uc, addr, size, ud):
        self.insn_count += 1

    def _fault(self, uc, access, addr, size, value, ud):
        base = addr & ~(CHUNK - 1)
        if base in self.mapped:
            return False
        try:
            data = self.read_cache(base, CHUNK)
        except KeyError:
            self.last_fault = (addr, uc.reg_read(U.UC_ARM_REG_PC))
            return False
        if len(data) < CHUNK:
            data = data + bytes(CHUNK - len(data))
        uc.mem_map(base, CHUNK, UC_PROT_ALL)
        data = bytearray(data)
        for a, b in self.stubs.items():
            if base <= a < base + CHUNK:
                off = a - base
                data[off:off + len(b)] = b
        uc.mem_write(base, bytes(data))
        self.mapped.add(base)
        return True

    def alloc(self, data, align=8):
        self.heap_ptr = (self.heap_ptr + align - 1) & ~(align - 1)
        a = self.heap_ptr
        self.uc.mem_write(a, bytes(data))
        self.heap_ptr += len(data) or 1
        return a

    def call(self, func, args=(), fargs=(), max_insns=50_000_000, thumb=True, regs=None):
        uc = self.uc
        for k, v in enumerate(args[:4]):
            uc.reg_write(getattr(U, f"UC_ARM_REG_R{k}"), v & 0xFFFFFFFF)
        sp = STACK_TOP - 0x100
        extra = list(args[4:])
        if extra:
            sp -= 4 * len(extra)
            sp &= ~7
            uc.mem_write(sp, struct.pack(f"<{len(extra)}I", *[x & 0xFFFFFFFF for x in extra]))
        for k, v in enumerate(fargs):
            uc.reg_write(getattr(U, f"UC_ARM_REG_D{k}"), struct.unpack("<Q", struct.pack("<d", v))[0])
        # recognisable callee-saved values
        for k, r in enumerate(CALLEE_SAVED[:-1]):
            if not regs or r not in regs:
                uc.reg_write(getattr(U, f"UC_ARM_REG_{r}"), 0x5A5A0000 + k)
        for k in range(8, 16):
            uc.reg_write(getattr(U, f"UC_ARM_REG_D{k}"), 0x3FF0000000000000 + k)
        if regs:
            for r, v in regs.items():
                uc.reg_write(getattr(U, f"UC_ARM_REG_{r}"), v)
        uc.reg_write(U.UC_ARM_REG_SP, sp)
        uc.reg_write(U.UC_ARM_REG_LR, SENTINEL)
        self.insn_count = 0
        self.last_fault = None
        self.returned_at = None
        try:
            uc.emu_start(func | (1 if thumb else 0), SENTINEL, count=max_insns)
        except UcError as e:
            f = self.last_fault
            raise RuntimeError(f"{e}; fault addr={f[0]:#x} pc={f[1]:#x}" if f else
                               f"{e}; pc={uc.reg_read(U.UC_ARM_REG_PC):#x}") from None
        if getattr(self, "escaped", None) is not None:
            e, self.escaped = self.escaped, None
            raise RuntimeError(f"escaped into untranslated original code at {e:#x}"
                               + (f" ({self.describe(e)})" if self.describe else ""))
        if self.returned_at is None and uc.reg_read(U.UC_ARM_REG_PC) & ~1 == SENTINEL:
            self.returned_at = SENTINEL
        if self.returned_at != SENTINEL:
            raise RuntimeError(f"did not return to the caller: pc={uc.reg_read(U.UC_ARM_REG_PC):#x} "
                               f"returned_at={self.returned_at}")
        out = {r: uc.reg_read(getattr(U, f"UC_ARM_REG_{r}")) for r in RESULT + CALLEE_SAVED}
        for k in list(range(0, 2)) + list(range(8, 16)):
            out[f"D{k}"] = uc.reg_read(getattr(U, f"UC_ARM_REG_D{k}"))
        out["SP"] -= sp
        return out

    def read(self, a, n):
        return bytes(self.uc.mem_read(a, n))


def allowed_ranges(man, prog_sections=(), slide=None):
    """Original-address ranges the translated run may execute: entry stubs, native
    (Thumb-1 / ARMv6) functions, and ARM stub sections (prog_sections: unslid).
    Returned at their slid addresses."""
    sl = SLIDE if slide is None else slide
    out = []
    for st in man["stubs"]:
        out.append((st["addr"], st["addr"] + len(bytes.fromhex(st["bytes"]))))
    for f in man["functions"]:
        if f["mode"] == "native":
            out.append((f["addr"], f["end"]))
    out += list(prog_sections)
    out = sorted((a + sl, b + sl) for a, b in out)
    return out


def stub_sections(cache):
    out = []
    seen = set()
    for a, p in cache.image_list:
        if a in seen:
            continue
        seen.add(a)
        for s in cache.image(p).sections:
            if s.name in ("__picsymbolstub4", "__stub_helper", "__symbolstub1"):
                out.append((s.addr, s.addr + s.size))
    return out


def load_manifest(man, slide=None):
    """Stubs at their slid addresses and the blob with every slide relocation
    applied (each listed blob offset holds an original-image address: += slide)."""
    sl = SLIDE if slide is None else slide
    stubs = {s["addr"] + sl: bytes.fromhex(s["bytes"]) for s in man["stubs"]}
    blob = bytearray(open(man["blob"], "rb").read())
    if sl:
        for o in man.get("slide_relocs", []):
            v = struct.unpack_from("<I", blob, o)[0]
            struct.pack_into("<I", blob, o, (v + sl) & 0xFFFFFFFF)
    return stubs, bytes(blob), man["base"]
