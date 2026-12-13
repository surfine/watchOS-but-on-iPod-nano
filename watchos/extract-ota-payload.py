#!/usr/bin/env python3
"""Extract a watchOS 2.2-era full OTA (pbzx payload of 0x10010000/0x10020000 records)."""
import lzma
import os
import struct
import sys
import zipfile

def main():
    zip_path, out_dir = sys.argv[1], sys.argv[2]
    os.makedirs(out_dir, exist_ok=True)
    zf = zipfile.ZipFile(zip_path)
    raw = zf.open("AssetData/payloadv2/payload")
    if raw.read(4) != b"pbzx":
        sys.exit("not pbzx")
    raw.read(8)  # block size

    buf = bytearray()
    eof = False

    def fill(n):
        nonlocal eof
        while len(buf) < n and not eof:
            hdr = raw.read(16)
            if len(hdr) < 16:
                eof = True
                break
            _unc, comp = struct.unpack(">QQ", hdr)
            blob = raw.read(comp)
            if len(blob) < comp:
                eof = True
            if blob[:6] == b"\xfd7zXZ\x00":
                buf.extend(lzma.decompress(blob))
            else:
                buf.extend(blob)

    def take(n):
        fill(n)
        if len(buf) < n:
            raise EOFError(f"need {n} have {len(buf)}")
        out = bytes(buf[:n])
        del buf[:n]
        return out

    files = dirs = 0
    while True:
        fill(4)
        if len(buf) < 4:
            break
        typ = struct.unpack_from(">I", buf, 0)[0]
        if typ not in (0x10010000, 0x10020000, 0x10030000):
            sys.exit(f"bad type {typ:#x} after {files} files")
        hdr = take(30)
        path_len = struct.unpack_from(">H", hdr, 22)[0]
        hi = struct.unpack_from(">I", hdr, 4)[0]
        lo = struct.unpack_from(">H", hdr, 8)[0]
        size = (hi << 16) | lo
        mode = struct.unpack_from(">H", hdr, 28)[0] & 0o777
        path = take(path_len).decode("utf-8", "surrogateescape")
        if path.startswith("/") or ".." in path.split("/"):
            sys.exit(f"unsafe path {path}")
        dest = os.path.join(out_dir, path)
        if typ == 0x10020000:
            os.makedirs(dest, exist_ok=True)
            if mode:
                os.chmod(dest, mode)
            dirs += 1
            continue
        if typ == 0x10030000:
            target = take(size).decode("utf-8", "surrogateescape")
            os.makedirs(os.path.dirname(dest), exist_ok=True)
            if os.path.lexists(dest):
                os.remove(dest)
            os.symlink(target, dest)
            dirs += 1
            continue
        os.makedirs(os.path.dirname(dest), exist_ok=True)
        left = size
        with open(dest, "wb") as out:
            while left:
                chunk = take(min(left, 1024 * 1024))
                out.write(chunk)
                left -= len(chunk)
        if mode:
            os.chmod(dest, mode)
        files += 1
        if files % 2000 == 0:
            print(f"files {files} {path}", flush=True)
        if path.endswith("SystemVersion.plist"):
            print("FOUND", path, flush=True)
    link_n = 0
    if "AssetData/payloadv2/links.txt" in zf.namelist():
        current = None
        for line in zf.read("AssetData/payloadv2/links.txt").decode().splitlines():
            if not line:
                continue
            kind, rel = line[0], line[1:]
            if kind == "=":
                current = rel
                continue
            if kind != "+" or not current:
                continue
            dest = os.path.join(out_dir, rel)
            link_to = os.path.relpath(current, os.path.dirname(rel))
            os.makedirs(os.path.dirname(dest), exist_ok=True)
            if os.path.lexists(dest):
                os.remove(dest)
            os.symlink(link_to, dest)
            link_n += 1
    print(f"EXTRACT_DONE files={files} dirs={dirs} links={link_n}", flush=True)

if __name__ == "__main__":
    main()
