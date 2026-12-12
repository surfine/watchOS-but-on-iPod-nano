"""Find which dyld-shared-cache image contains a byte string (watchOS 2.2.2 13V604, armv7k).
Used by build_corpus.py to attribute captured shader sources to a framework."""
import mmap, struct, bisect

class DSC:
    def __init__(self, path):
        self.f = open(path, 'rb')
        self.m = mmap.mmap(self.f.fileno(), 0, access=mmap.ACCESS_READ)
        m = self.m
        mapoff, mapcnt, imgoff, imgcnt = struct.unpack_from('<IIII', m, 0x10)
        self.maps = [struct.unpack_from('<QQQII', m, mapoff + 32 * i) for i in range(mapcnt)]
        imgs = []
        for i in range(imgcnt):
            addr, mt, ino, poff, pad = struct.unpack_from('<QQQII', m, imgoff + 32 * i)
            end = m.find(b'\0', poff)
            imgs.append((addr, m[poff:end].decode()))
        imgs.sort()
        self.addrs = [a for a, _ in imgs]
        self.paths = [p for _, p in imgs]

    def off2addr(self, off):
        for addr, size, foff, maxp, initp in self.maps:
            if foff <= off < foff + size:
                return addr + off - foff
        return None

    def image_of(self, needle):
        """(image path, file offset) of the first occurrence, or (None, None)."""
        off = self.m.find(needle)
        if off < 0:
            return None, None
        a = self.off2addr(off)
        if a is None:
            return None, off
        i = bisect.bisect_right(self.addrs, a) - 1
        return (self.paths[i] if i >= 0 else None), off
