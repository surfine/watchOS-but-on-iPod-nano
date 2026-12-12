#!/usr/bin/env python3
"""Offline evaluation of codec policies from per-page sizes (pagebench CSV)
and ARM1176-emulator instruction costs (results/compress/arm1176-emu-*.txt).

Policies (cap = largest stored size; larger pages stay resident):
  lz4        : LZ4 only
  wkdm       : WKdm only
  wk>lz4     : WKdm first; if result > T bytes, also try LZ4 and keep the smaller
               (xnu-3789 vm_compressor_algorithms.c does WKdm, then LZ4 at >= 2048)
  samefill+X : same-filled pages cost a 1-pass scan and 0 bytes
Cost model: instructions per page = comp cost of codecs tried; decompression
cost of the codec chosen. Costs are per-category averages, not per page.
"""
import csv, re, sys, collections
arm = {}
cat = None
for line in open(sys.argv[1]):
    m = re.match(r"# corpus=(\S+)", line)
    if m: cat = m.group(1); continue
    f = line.split()
    if len(f) == 12 and f[0] == cat:
        arm[(cat, f[1])] = (float(f[9]), float(f[10]))
SCAN = 1100  # insns to test a page for same-fill (1024 words, early exit is rare on hits)
def run(cat, path, cap=3264, T=2048):
    rows = list(csv.DictReader(open(path)))
    out = {}
    for pol in ("lz4", "wkdm", "wk>lz4", "sf+lz4", "sf+wk>lz4"):
        b = c = d = stored = 0
        for r in rows:
            same = int(r["same"]); lz, wk = int(r["lz4"]), int(r["wkdm"])
            cc = 0
            if pol.startswith("sf"):
                cc += SCAN
                if same:
                    stored += 1; c += cc; continue
            if pol.endswith("wk>lz4"):
                cc += arm[(cat, "wkdm")][0]; size, dec = wk, arm[(cat, "wkdm")][1]
                if wk > T:
                    cc += arm[(cat, "lz4")][0]
                    if lz < wk: size, dec = lz, arm[(cat, "lz4")][1]
            elif pol.endswith("lz4"):
                cc += arm[(cat, "lz4")][0]; size, dec = lz, arm[(cat, "lz4")][1]
            else:
                cc += arm[(cat, "wkdm")][0]; size, dec = wk, arm[(cat, "wkdm")][1]
            c += cc
            if size <= cap:
                b += size; d += dec; stored += 1
        n = len(rows)
        out[pol] = (stored / n * 1000, b / n * 1000 / 4096, c / n / 1000, d / max(stored, 1) / 1000)
    return out
print(f"# per 1000 input pages: stored pages, compressed payload (pages), avg comp kinsn/page tried, avg decomp kinsn/stored page  [ARM1176 emu]")
for cat, path in zip(sys.argv[2::2], sys.argv[3::2]):
    for pol, (st, pay, c, d) in run(cat, path).items():
        print(f"{cat:<11} {pol:<10} stored={st:6.0f} payload={pay:6.1f} saved={st - pay:6.0f} comp={c:5.1f}k decomp={d:5.1f}k")
