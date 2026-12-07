#!/usr/bin/env python3
"""Resolve vmaddrs of a legacy dyld shared cache to image, offset and nearest symbol.

Usage: python3 -I dsc_where.py <dyld_shared_cache> <split-dir> [--slide <hex>] <hexaddr> [...]
(--slide subtracts the runtime shared-cache slide before resolving)
The split-dir holds `ipsw dyld split` output (one Mach-O per image, symbols kept);
when an image has a split file the nearest exported/local symbol at or below the
address is appended.
"""
import bisect
import struct
import sys
from pathlib import Path

argv = sys.argv[1:]
slide = 0
if "--slide" in argv:
    slide = int(argv[argv.index("--slide") + 1], 16)
    del argv[argv.index("--slide"): argv.index("--slide") + 2]
cache, split_dir = Path(argv[0]), Path(argv[1])
addrs = [int(a, 16) - slide for a in argv[2:]]
with cache.open("rb") as fh:
    head = fh.read(0x4000)
    mapping_offset, mapping_count, images_offset, images_count = struct.unpack_from("<4I", head, 16)
    fh.seek(images_offset)
    table = fh.read(32 * images_count)
    images = []
    for i in range(images_count):
        address, _, _, path_offset, _ = struct.unpack_from("<QQQII", table, 32 * i)
        # pathFileOffset is a file offset into the cache itself
        fh.seek(path_offset)
        images.append((address, fh.read(160).split(b"\0", 1)[0].decode()))
images.sort()
starts = [a for a, _ in images]

sym_cache = {}


def symbols(path):
    if path in sym_cache:
        return sym_cache[path]
    out = []
    try:
        data = path.read_bytes()
        ncmds = struct.unpack_from("<I", data, 16)[0]
        off = 28
        for _ in range(ncmds):
            cmd, size = struct.unpack_from("<II", data, off)
            if cmd == 0x2:
                symoff, nsyms, stroff, strsize = struct.unpack_from("<4I", data, off + 8)
                for i in range(nsyms):
                    strx, typ, sect, desc, value = struct.unpack_from("<IBBhI", data, symoff + 16 * i)
                    if value and (typ & 0x0E) == 0x0E and (typ & 0xE0) != 0x40:  # defined, not debug
                        end = data.find(b"\0", stroff + strx)
                        out.append((value & ~1, data[stroff + strx:end].decode()))
                break
            off += size
        out.sort()
    except OSError:
        pass
    sym_cache[path] = ([v for v, _ in out], out)
    return sym_cache[path]


for a in addrs:
    i = bisect.bisect_right(starts, a) - 1
    if i < 0:
        print(f"{a:08x}  <not in cache>")
        continue
    base, path = images[i]
    name = Path(path).name
    line = f"{a:08x}  {name}+0x{a - base:x}"
    split = split_dir / path.lstrip("/")
    if split.is_file():
        vals, syms = symbols(split)
        j = bisect.bisect_right(vals, a) - 1
        if j >= 0 and a - syms[j][0] < 0x4000:
            line += f"  ({syms[j][1]}+0x{a - syms[j][0]:x})"
    print(line)
