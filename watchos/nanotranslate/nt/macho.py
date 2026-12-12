"""Mach-O (32-bit) and dyld shared cache v1 (armv7k) reader for NanoTranslate.

An Image gives you: segments, sections, function starts, data-in-code ranges and
symbols, all as VM addresses, with read(addr, n) going through the right file
(standalone Mach-O or the cache's mapping table).

Cache layout facts (dyld-360/dyld-421 era, the watchOS 2.x caches):
  header @0x10 mappingOffset, mappingCount, imagesOffset, imagesCount
  @0x48 localSymbolsOffset u64, localSymbolsSize u64
  linkedit_data_command.dataoff in a cache image is a cache FILE offset.
"""
import mmap, struct, bisect

LC_SEGMENT, LC_SYMTAB, LC_ID_DYLIB = 0x1, 0x2, 0xD
LC_FUNCTION_STARTS, LC_DATA_IN_CODE = 0x26, 0x29
MH_MAGIC, FAT_MAGIC = 0xFEEDFACE, 0xCAFEBABE
CPU_TYPE_ARM = 12


def uleb(b, i):
    v = s = 0
    while True:
        c = b[i]; i += 1
        v |= (c & 0x7F) << s; s += 7
        if c < 0x80:
            return v, i


class Section:
    def __init__(self, seg, name, addr, size, offset, flags):
        self.seg, self.name, self.addr, self.size, self.offset, self.flags = seg, name, addr, size, offset, flags

    def __repr__(self):
        return f"{self.seg},{self.name}@{self.addr:#x}+{self.size:#x}"


class Image:
    """One Mach-O image. `reader(addr, n)` returns bytes at a VM address."""

    def __init__(self, reader, header_addr, path, file_off_to_addr=None):
        self.read = reader
        self.addr = header_addr
        self.path = path
        self.segments, self.sections = [], []
        self.fs_raw = None
        self.dic_raw = None
        self.symtab = None
        self.install_name = None
        self._f2a = file_off_to_addr
        hdr = reader(header_addr, 28)
        magic, cpu, sub, ftype, ncmds, sizeofcmds, flags = struct.unpack("<7I", hdr)
        assert magic == MH_MAGIC, f"bad magic {magic:#x} at {header_addr:#x}"
        self.cputype, self.cpusubtype, self.filetype = cpu, sub, ftype
        cmds = reader(header_addr + 28, sizeofcmds)
        p = 0
        for _ in range(ncmds):
            cmd, size = struct.unpack_from("<II", cmds, p)
            body = cmds[p:p + size]
            if cmd == LC_SEGMENT:
                segname = body[8:24].split(b"\0")[0].decode()
                vmaddr, vmsize, fileoff, filesize, maxp, initp, nsects, sflags = struct.unpack_from("<8I", body, 24)
                self.segments.append((segname, vmaddr, vmsize, fileoff, filesize, initp))
                for k in range(nsects):
                    s = body[56 + 68 * k: 56 + 68 * (k + 1)]
                    sect = s[0:16].split(b"\0")[0].decode()
                    saddr, ssize, off, align, reloff, nreloc, fl = struct.unpack_from("<7I", s, 32)
                    self.sections.append(Section(segname, sect, saddr, ssize, off, fl))
            elif cmd == LC_FUNCTION_STARTS:
                self.fs_raw = struct.unpack_from("<II", body, 8)
            elif cmd == LC_DATA_IN_CODE:
                self.dic_raw = struct.unpack_from("<II", body, 8)
            elif cmd == LC_SYMTAB:
                self.symtab = struct.unpack_from("<4I", body, 8)
            elif cmd == LC_ID_DYLIB:
                o = struct.unpack_from("<I", body, 8)[0]
                self.install_name = body[o:].split(b"\0")[0].decode()
            p += size

    # file offsets of linkedit data -> VM address of that data
    def linkedit_addr(self, fileoff):
        if self._f2a:
            return self._f2a(fileoff)
        for name, vmaddr, vmsize, fo, fs, _ in self.segments:
            if name == "__LINKEDIT":
                return vmaddr + (fileoff - fo)
        raise KeyError("no __LINKEDIT")

    def section(self, seg, sect):
        for s in self.sections:
            if s.seg == seg and s.name == sect:
                return s
        return None

    def text_base(self):
        for name, vmaddr, *_ in self.segments:
            if name == "__TEXT":
                return vmaddr
        return self.addr

    def function_starts(self):
        """Sorted VM addresses (Thumb bit stripped) from LC_FUNCTION_STARTS."""
        return sorted(a & ~1 for a in self.function_starts_raw())

    def arm_mode_starts(self):
        """Function starts whose Thumb bit is clear: ARM-mode code (hand-written asm)."""
        return {a for a in self.function_starts_raw() if not a & 1}

    def function_starts_raw(self):
        """LC_FUNCTION_STARTS as stored: bit 0 set for Thumb functions (ld64)."""
        if not self.fs_raw or not self.fs_raw[1]:
            return []
        off, size = self.fs_raw
        b = self.read(self.linkedit_addr(off), size)
        out, a, i = [], self.text_base(), 0
        while i < len(b):
            d, i = uleb(b, i)
            if d == 0:
                break
            a += d
            out.append(a)
        return out

    def data_in_code(self):
        """List of (start, end, kind) VM ranges; kind 1=data 2=jt8 3=jt16 4=jt32 5=abs_jt32."""
        if not self.dic_raw or not self.dic_raw[1]:
            return []
        off, size = self.dic_raw
        b = self.read(self.linkedit_addr(off), size)
        out = []
        for k in range(0, len(b) - 7, 8):
            o, ln, kind = struct.unpack_from("<IHH", b, k)
            out.append((self.addr + o, self.addr + o + ln, kind))
        return out

    def exec_sections(self):
        return [s for s in self.sections if s.flags & 0x80000400]  # S_ATTR_PURE/SOME_INSTRUCTIONS


class MachOFile:
    """A standalone (possibly fat) 32-bit Mach-O. Picks the armv7k / first ARM slice."""

    def __init__(self, path):
        self.path = path
        self.f = open(path, "rb")
        self.mm = mmap.mmap(self.f.fileno(), 0, access=mmap.ACCESS_READ)
        base = 0
        if struct.unpack_from(">I", self.mm, 0)[0] == FAT_MAGIC:
            n = struct.unpack_from(">I", self.mm, 4)[0]
            best = None
            for i in range(n):
                cpu, sub, off, size, al = struct.unpack_from(">5I", self.mm, 8 + 20 * i)
                if cpu == CPU_TYPE_ARM and (best is None or sub == 16):  # 16 = armv7k
                    best = off
            base = best
        self.base = base
        # map VM -> file via segments
        tmp = Image(self._raw_reader, 0, path)
        self.segs = [(va, vs, fo, fs) for _, va, vs, fo, fs, _ in tmp.segments]
        self.image = Image(self.read, tmp.text_base(), path,
                           file_off_to_addr=lambda fo: self._fo2a(fo))

    def _raw_reader(self, addr, n):  # addr is a file offset relative to the slice here
        return self.mm[self.base + addr:self.base + addr + n]

    def _fo2a(self, fo):
        for va, vs, sfo, fs in self.segs:
            if sfo <= fo < sfo + fs:
                return va + fo - sfo
        raise KeyError(fo)

    def read(self, addr, n):
        for va, vs, fo, fs in self.segs:
            if va <= addr < va + vs:
                o = addr - va
                if o >= fs:
                    return bytes(n)
                return self.mm[self.base + fo + o:self.base + fo + o + n]
        raise KeyError(hex(addr))


class DyldCache:
    def __init__(self, path):
        self.path = path
        self.f = open(path, "rb")
        self.mm = mmap.mmap(self.f.fileno(), 0, access=mmap.ACCESS_READ)
        assert self.mm[:7] == b"dyld_v1", "not a dyld v1 cache"
        mo, mc, io, ic = struct.unpack_from("<4I", self.mm, 16)
        self.maps = [struct.unpack_from("<QQQII", self.mm, mo + 32 * i) for i in range(mc)]
        self.image_list = []
        for i in range(ic):
            addr, mtime, ino, path_off, pad = struct.unpack_from("<QQQII", self.mm, io + 32 * i)
            p = self.mm[path_off:self.mm.find(b"\0", path_off)].decode()
            self.image_list.append((addr, p))
        self.local_syms_off, self.local_syms_size = struct.unpack_from("<QQ", self.mm, 0x48)
        self._ls = None

    def off(self, a):
        for s, sz, o, mp, ip in self.maps:
            if s <= a < s + sz:
                return o + (a - s)
        raise KeyError(hex(a))

    def slide_pages(self):
        """Slide info v1 (header @0x38 slideInfoOffset/Size): {page VM address: bitmap}.
        Bit k of a page's bitmap (byte k//8, bit k%8) marks the 32-bit word at page+4k
        as a pointer the loader adds the slide to. v1 covers the writable (__DATA)
        mapping only; __TEXT is never slid, so its literals hold unslid values."""
        if getattr(self, "_slide", None) is not None:
            return self._slide
        off, size = struct.unpack_from("<QQ", self.mm, 0x38)
        self._slide = {}
        if not off or not size:
            return self._slide
        ver, toc_off, toc_n, ent_off, ent_n, ent_size = struct.unpack_from("<6I", self.mm, off)
        assert ver == 1, f"slide info v{ver} not supported"
        data = [m for m in self.maps if m[3] & 2][0]   # the writable mapping
        for i in range(toc_n):
            e = struct.unpack_from("<H", self.mm, off + toc_off + 2 * i)[0]
            bm = self.mm[off + ent_off + ent_size * e: off + ent_off + ent_size * (e + 1)]
            if any(bm):
                self._slide[data[0] + 0x1000 * i] = bytes(bm)
        return self._slide

    def addr_of_off(self, fo):
        for s, sz, o, mp, ip in self.maps:
            if o <= fo < o + sz:
                return s + (fo - o)
        raise KeyError(fo)

    def read(self, a, n):
        o = self.off(a)
        return self.mm[o:o + n]

    def image(self, name_or_suffix):
        for a, p in self.image_list:
            if p == name_or_suffix or p.endswith("/" + name_or_suffix) or p.endswith(name_or_suffix):
                return Image(self.read, a, p, file_off_to_addr=self.addr_of_off)
        raise KeyError(name_or_suffix)

    def images(self):
        for a, p in self.image_list:
            yield Image(self.read, a, p, file_off_to_addr=self.addr_of_off)

    # --- local symbols (stripped into the cache's local symbols area) ---
    def local_symbols(self, image):
        """dict addr->name for one image, from the cache's local-symbols blob."""
        if not self.local_syms_off:
            return {}
        if self._ls is None:
            b = self.local_syms_off
            nlo, nlc, so, ss, eo, ec = struct.unpack_from("<6I", self.mm, b)
            ents = {}
            for i in range(ec):
                dyoff, start, cnt = struct.unpack_from("<3I", self.mm, b + eo + 12 * i)
                ents[dyoff] = (start, cnt)
            self._ls = (b, nlo, so, ents)
        b, nlo, so, ents = self._ls
        key = self.off(image.addr)
        if key not in ents:
            return {}
        start, cnt = ents[key]
        out = {}
        for i in range(start, start + cnt):
            strx, typ, sect, desc, val = struct.unpack_from("<IBBhI", self.mm, b + nlo + 12 * i)
            if typ & 0x0E == 0x0E and val:  # N_SECT
                e = self.mm.find(b"\0", b + so + strx)
                out[val & ~1] = self.mm[b + so + strx:e].decode(errors="replace")
        return out

    def exported_symbols(self, image):
        """dict addr->name from the image's own (global) symtab in shared linkedit."""
        out = {}
        if not image.symtab:
            return out
        symoff, nsyms, stroff, strsize = image.symtab
        sa, ss = image.linkedit_addr(symoff), image.linkedit_addr(stroff)
        tab = self.read(sa, nsyms * 12)
        strs = self.read(ss, strsize)
        for i in range(nsyms):
            strx, typ, sect, desc, val = struct.unpack_from("<IBBhI", tab, 12 * i)
            if typ & 0x0E == 0x0E and val and strx < len(strs):
                out[val & ~1] = strs[strx:strs.find(b"\0", strx)].decode(errors="replace")
        return out

    def symbols(self, image):
        d = self.exported_symbols(image)
        d.update(self.local_symbols(image))
        return d
