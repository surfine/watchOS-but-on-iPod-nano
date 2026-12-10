#!/usr/bin/env python3
"""Undo the pre-applied slide in the 12S34501f armv7k dyld shared cache, in place.

The cache in the 12S34501f root filesystem was written back from memory: about half of the
pointers that slide info v1 marks already carry a slide of 0xF598000, the rest do not.
dyld slides the cache again at boot, so the pre-slid pointers end up outside the shared
region. This subtracts the slide only from marked words whose value, minus the slide, lands
inside the cache's address range.

    python3 unslide_dsc_12s34501f.py <root>/System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv7k

Input md5 a6098fa906ab155426c79358c99f25d3, output md5 a5eb7b7121bd50b00a87580519e9ce1b.
"""
import mmap
import struct
import sys

SLIDE = 0xF598000
LOW, HIGH = 0x20000000, 0x2D4F4000

path = sys.argv[1]
with open(path, "r+b") as f, mmap.mmap(f.fileno(), 0) as m:
    if not m[:16].startswith(b"dyld_v1  armv7k"):
        raise SystemExit("not an armv7k dyld shared cache")
    mapping_offset, mapping_count = struct.unpack_from("<II", m, 0x10)
    slide_info_offset, slide_info_size = struct.unpack_from("<QQ", m, 0x38)
    # mappings: address, size, file offset, max prot, init prot; the data mapping is the second
    maps = [struct.unpack_from("<QQQII", m, mapping_offset + 32 * i) for i in range(mapping_count)]
    data_fileoff = maps[1][2]
    version, toc_off, toc_count, ent_off, ent_count, ent_size = struct.unpack_from("<6I", m, slide_info_offset)
    if version != 1 or ent_size != 128:
        raise SystemExit(f"unexpected slide info v{version} entry size {ent_size}")
    toc = struct.unpack_from(f"<{toc_count}H", m, slide_info_offset + toc_off)
    marked = changed = 0
    for page, entry in enumerate(toc):
        bitmap = m[slide_info_offset + ent_off + entry * ent_size:][:ent_size]
        base = data_fileoff + page * 4096
        for byte_index, byte in enumerate(bitmap):
            while byte:
                bit = (byte & -byte).bit_length() - 1
                byte &= byte - 1
                at = base + (byte_index * 8 + bit) * 4
                marked += 1
                v = struct.unpack_from("<I", m, at)[0]
                if v >= SLIDE and LOW <= v - SLIDE < HIGH:
                    struct.pack_into("<I", m, at, v - SLIDE)
                    changed += 1
    m.flush()
print(f"marked {marked} words, unslid {changed}")
