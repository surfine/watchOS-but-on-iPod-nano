#!/usr/bin/env python3
"""Make every catalog record of a raw HFS+/HFSX image owned by uid:gid (default: current user).

Lets a non-root user edit an image whose files are root-owned. Pair with the upstream
n31/tools/hfs_fix_owners.py afterwards to restore the owners iOS expects.
Usage: hfs_chown_me.py <raw.hfs> [uid gid]
"""
import os
import struct
import sys


def main():
    if len(sys.argv) not in (2, 4):
        sys.exit(__doc__)
    uid = int(sys.argv[2]) if len(sys.argv) == 4 else os.getuid()
    gid = int(sys.argv[3]) if len(sys.argv) == 4 else os.getgid()
    with open(sys.argv[1], "r+b") as f:
        f.seek(1024)
        vh = f.read(512)
        assert vh[:2] in (b"H+", b"HX"), "not HFS+/HFSX"
        blksize = struct.unpack_from(">I", vh, 40)[0]
        cat_size = struct.unpack_from(">Q", vh, 272)[0]
        extents = [struct.unpack_from(">II", vh, 272 + 16 + i * 8) for i in range(8)]
        extents = [(s, c) for (s, c) in extents if c > 0]
        cat = bytearray()
        for start, cnt in extents:
            f.seek(start * blksize)
            cat += f.read(cnt * blksize)
        cat = cat[:cat_size]
        node_size, _max_key, total_nodes = struct.unpack_from(">HHI", cat, 32)
        n = 0
        for i in range(total_nodes):
            base = i * node_size
            if cat[base + 8] != 0xFF:  # leaf node only
                continue
            num_recs = struct.unpack_from(">H", cat, base + 10)[0]
            for r in range(num_recs):
                rec_off = struct.unpack_from(">H", cat, base + node_size - 2 * (r + 1))[0]
                p = base + rec_off
                key_len = struct.unpack_from(">H", cat, p)[0]
                data_off = p + 2 + key_len
                if data_off & 1:
                    data_off += 1
                if struct.unpack_from(">H", cat, data_off)[0] in (1, 2):
                    struct.pack_into(">II", cat, data_off + 32, uid, gid)
                    n += 1
        pos = 0
        for start, cnt in extents:
            nbytes = min(cnt * blksize, len(cat) - pos)
            if nbytes <= 0:
                break
            f.seek(start * blksize)
            f.write(cat[pos:pos + nbytes])
            pos += nbytes
    print(f"chowned {n} records -> {uid}:{gid}")


if __name__ == "__main__":
    main()
