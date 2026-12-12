#!/usr/bin/env python3
"""Compact, page-indexed reverse table for .nt units (T8, "NTR2").

The v1 reverse table (docs/NTFORMAT.md in NanoTranslate) stores 8 bytes per
row: u32 nt_off, u32 orig. It is ~1.6x the size of __NT_TEXT and is read only
on exceptions, backtraces and dladdr. NTR2 keeps the same answers in a form
that can stay on flash and be paged in one 4 KiB NT page at a time:

  header  : "NTR2" u32 n_pages
  index   : n_pages+1 x u32  byte offset of each page's stream (last = end)
  stream  : per NT page, rows whose nt_off falls in that page:
            first row : uleb(nt_off & 0xfff) sleb(orig - 0)        + kind
            next rows : one byte when nt_delta in 4..32 (step 4) and
                        orig_delta in {+2,+4} and kind unchanged:
                          bit7=1, bits6..4 = nt_delta/4-1, bit3 = (orig_delta==4)
                        else an escape: 0x00, uleb(nt_delta), sleb(orig_delta), kind
A lookup decodes one page stream; the row in effect at the start of a page is
repeated as the page's first row (nt_off 0) when no row starts exactly there,
so every page is self-contained. A page with no rows stores count 0.

Kinds: 0 translated instruction (orig even), 1 replacement (orig odd in v1),
2 helper (orig 0).
"""
import bisect, os, struct, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "NanoTranslate"))
from nt import ntformat

PAGE = 4096

def uleb(v):
    out = bytearray()
    while True:
        b = v & 0x7F; v >>= 7
        out.append(b | (0x80 if v else 0))
        if not v:
            return bytes(out)

def sleb(v):
    out = bytearray()
    while True:
        b = v & 0x7F; v >>= 7
        done = (v == 0 and not b & 0x40) or (v == -1 and b & 0x40)
        out.append(b | (0 if done else 0x80))
        if done:
            return bytes(out)

def rd_uleb(b, i):
    v = s = 0
    while True:
        c = b[i]; i += 1; v |= (c & 0x7F) << s; s += 7
        if not c & 0x80:
            return v, i

def rd_sleb(b, i):
    v = s = 0
    while True:
        c = b[i]; i += 1; v |= (c & 0x7F) << s; s += 7
        if not c & 0x80:
            if c & 0x40:
                v -= 1 << s
            return v, i

def rows_v1(unit):
    """[(nt_off, orig, kind)] from a ntformat.read() unit."""
    base = unit["base"]
    return [(r[0] - base, r[1], r[2]) for r in unit["reverse"]]

def encode(rows, text_size):
    npages = (text_size + PAGE - 1) // PAGE
    offs = [r[0] for r in rows]
    stream, index = bytearray(), []
    for p in range(npages):
        index.append(len(stream))
        lo, hi = p * PAGE, (p + 1) * PAGE
        i = bisect.bisect_right(offs, lo) - 1      # row in effect at page start
        j = bisect.bisect_left(offs, hi)
        page_rows = []
        if i >= 0 and offs[i] < lo:
            page_rows.append((lo, rows[i][1], rows[i][2]))
            i += 1
        i = max(i, 0)
        page_rows += rows[i:j]
        if not page_rows:
            stream += b"\x00"                       # count 0: no rows on this page
            continue
        n0, o0, k0 = page_rows[0]
        stream += uleb(len(page_rows)) + uleb(n0 - lo) + sleb(o0) + bytes([k0])
        pn, po, pk = n0, o0, k0
        for n, o, k in page_rows[1:]:
            dn, do = n - pn, o - po
            if k == pk and dn % 4 == 0 and 4 <= dn <= 32 and do in (2, 4):
                # 1 byte: bit7=1, bits6..4 = dn/4-1 (0..7), bit3 = do==4
                stream.append(0x80 | ((dn // 4 - 1) << 4) | (8 if do == 4 else 0))
            else:
                stream += b"\x00" + uleb(dn) + sleb(do) + bytes([k])
            pn, po, pk = n, o, k
    index.append(len(stream))
    return b"NTR2" + struct.pack("<I", npages) + struct.pack(f"<{npages + 1}I", *index) + bytes(stream)

def lookup(blob, nt_off):
    npages = struct.unpack_from("<I", blob, 4)[0]
    p = nt_off // PAGE
    if p >= npages:
        return None
    base = 8 + 4 * (npages + 1)
    s = base + struct.unpack_from("<I", blob, 8 + 4 * p)[0]
    cnt, i = rd_uleb(blob, s)
    if cnt == 0:
        return None
    d, i = rd_uleb(blob, i); o, i = rd_sleb(blob, i); k = blob[i]; i += 1
    n = p * PAGE + d
    if nt_off < n:
        return None
    best = (n, o, k)
    for _ in range(cnt - 1):
        c = blob[i]
        if c & 0x80:
            n += (((c >> 4) & 7) + 1) * 4; o += 4 if c & 8 else 2; i += 1
        else:
            i += 1
            dn, i = rd_uleb(blob, i); do, i = rd_sleb(blob, i); k = blob[i]; i += 1
            n += dn; o += do
        if n > nt_off:
            break
        best = (n, o, k)
    return best

def main():
    for path in sys.argv[1:]:
        u = ntformat.read(path)
        rows = rows_v1(u)
        blob = encode(rows, len(u["text"]))
        v1 = 8 * len(rows)
        # exhaustive check: every 2-byte-aligned pc in __NT_TEXT
        offs = [r[0] for r in rows]
        bad = 0
        for pc in range(0, len(u["text"]), 2):
            k = bisect.bisect_right(offs, pc) - 1
            want = rows[k][1:] if k >= 0 else None
            got = lookup(blob, pc)
            got = got[1:] if got else None
            if want != got:
                bad += 1
        print(f"{os.path.basename(path)}: text={len(u['text'])} rows={len(rows)} v1={v1} B "
              f"({v1 / len(u['text']):.2f}x text) NTR2={len(blob)} B ({len(blob) / len(u['text']):.3f}x text, "
              f"{v1 / len(blob):.1f}x smaller) mismatches={bad}")

if __name__ == "__main__":
    main()
