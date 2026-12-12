#!/usr/bin/env python3
"""Extract 4 KiB page corpora from a watchOS root filesystem.

Categories (each written as <outdir>/<cat>.pages = concatenated 4096-byte pages):
  cache_data : the writable mapping of the dyld shared cache (all __DATA of the cache)
  cache_text : random sample of the read-only mapping (__TEXT/__LINKEDIT)
  nt_text    : NanoTranslate output blobs (*.bin) -- translated ARMv6 code
  frames     : screen captures decoded to 32-bit BGRA -- graphics buffers
  files      : random sample of small regular files (plist/strings/car) read as pages
Heap (anonymous) pages are NOT available from firmware; they need a DRAM dump.
Pages are sampled with a fixed seed, so the corpus is reproducible.
"""
import argparse, glob, json, os, random, struct, sys, zlib, hashlib
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "..", "NanoTranslate"))
from nt.macho import DyldCache

PG = 4096

def write(outdir, cat, pages, manifest):
    p = os.path.join(outdir, cat + ".pages")
    with open(p, "wb") as f:
        for pg in pages:
            assert len(pg) == PG
            f.write(pg)
    h = hashlib.sha1(open(p, "rb").read()).hexdigest()
    manifest[cat] = {"pages": len(pages), "sha1": h}
    print(cat, len(pages), h, file=sys.stderr)

def from_cache(path, rng, nmax_text):
    c = DyldCache(path)
    data, text = [], []
    for s, sz, o, mp, ip in c.maps:
        n = sz // PG
        idx = list(range(n))
        if ip & 2:      # writable -> all pages
            data += [c.mm[o + i * PG:o + (i + 1) * PG] for i in idx]
        elif ip & 4:    # executable mapping
            rng.shuffle(idx)
            text += [c.mm[o + i * PG:o + (i + 1) * PG] for i in idx[:nmax_text]]
    return data, text

def png_to_bgra(path):
    # minimal PNG decoder (8-bit RGB/RGBA, non-interlaced), no third-party deps
    b = open(path, "rb").read()
    assert b[:8] == b"\x89PNG\r\n\x1a\n"
    i, idat, w = 8, b"", None
    while i < len(b):
        ln, typ = struct.unpack(">I4s", b[i:i + 8]); d = b[i + 8:i + 8 + ln]; i += 12 + ln
        if typ == b"IHDR":
            w, h, bd, ct, _, _, il = struct.unpack(">IIBBBBB", d)
            if bd != 8 or ct not in (2, 6) or il:
                return None
            bpp = 3 if ct == 2 else 4
        elif typ == b"IDAT":
            idat += d
    raw = zlib.decompress(idat); stride = w * bpp
    out, prev, p = bytearray(), bytearray(stride), 0
    for y in range(h):
        ft = raw[p]; line = bytearray(raw[p + 1:p + 1 + stride]); p += 1 + stride
        for x in range(stride):
            a = line[x - bpp] if x >= bpp else 0; up = prev[x]; c = prev[x - bpp] if x >= bpp else 0
            if ft == 1: line[x] = (line[x] + a) & 255
            elif ft == 2: line[x] = (line[x] + up) & 255
            elif ft == 3: line[x] = (line[x] + ((a + up) >> 1)) & 255
            elif ft == 4:
                pa, pb, pc = abs(up - c), abs(a - c), abs(a + up - 2 * c)
                pr = a if pa <= pb and pa <= pc else (up if pb <= pc else c)
                line[x] = (line[x] + pr) & 255
        for x in range(w):
            r, g, bl = line[x * bpp:x * bpp + 3]
            out += bytes((bl, g, r, 255 if bpp == 3 else line[x * bpp + 3]))
        prev = line
    return bytes(out)

def paginate(blob):
    n = len(blob) // PG
    return [blob[i * PG:(i + 1) * PG] for i in range(n)]

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--nt", nargs="*", default=[])
    ap.add_argument("--frames", nargs="*", default=[])
    ap.add_argument("--text-pages", type=int, default=8192)
    ap.add_argument("--file-pages", type=int, default=8192)
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    rng = random.Random(20261212)
    man = {"root": a.root}
    cache = os.path.join(a.root, "System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv7k")
    data, text = from_cache(cache, rng, a.text_pages)
    write(a.out, "cache_data", data, man)
    write(a.out, "cache_text", text, man)
    nt = []
    for p in a.nt:
        nt += paginate(open(p, "rb").read())
    if nt: write(a.out, "nt_text", nt, man)
    fr = []
    for p in a.frames:
        try:
            px = png_to_bgra(p)
        except Exception as e:
            print("skip", p, e, file=sys.stderr); continue
        if px: fr += paginate(px)
    if fr: write(a.out, "frames", fr, man)
    files = []
    allf = []
    for dp, dn, fn in os.walk(a.root):
        if "dyld" in dp: continue
        for f in fn:
            fp = os.path.join(dp, f)
            if os.path.islink(fp) or not os.path.isfile(fp): continue
            ext = os.path.splitext(f)[1].lower()
            if ext in (".plist", ".strings", ".car", ".png", ".ttf", ".otf", ".json", ".nib", ".caar", ".dat", ".db"):
                allf.append(fp)
    allf.sort(); rng.shuffle(allf)
    for fp in allf:
        try: b = open(fp, "rb").read()
        except OSError: continue
        if len(b) % PG: b += bytes(PG - len(b) % PG)
        files += paginate(b)
        if len(files) >= a.file_pages: break
    write(a.out, "files", files[:a.file_pages], man)
    json.dump(man, open(os.path.join(a.out, "manifest.json"), "w"), indent=1)

if __name__ == "__main__":
    main()
