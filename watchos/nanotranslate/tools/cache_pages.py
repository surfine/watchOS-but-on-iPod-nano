#!/usr/bin/env python3
"""Count distinct 4 KiB shared-cache pages that executed code touched in one NanoEmu boot
(tools/qemu-plugin ntblocks TSV, cache window). This is a lower bound on the cache pages
a boot needs resident: it sees only instruction fetches, not data reads of __TEXT
(constants, strings, ObjC metadata) or any __DATA page.

usage: cache_pages.py CACHE BLOCKS.tsv[.gz] SLIDE
"""
import collections, gzip, os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from nt.macho import DyldCache

cache = DyldCache(sys.argv[1])
slide = int(sys.argv[3], 0)
op = gzip.open if sys.argv[2].endswith(".gz") else open
pages = set()
for line in op(sys.argv[2], "rt"):
    pc, n, cnt, size = line.split("\t")
    a = int(pc, 16) - slide
    for p in range(a >> 12, ((a + int(size) - 1) >> 12) + 1):
        pages.add(p)
ranges = []
for im in cache.images():
    for seg in im.segments:
        name, va, vs = seg[0], seg[1], seg[2]
        if name == "__TEXT":
            ranges.append((va, va + vs, im.path))
ranges.sort()
import bisect
starts = [r[0] for r in ranges]
per = collections.Counter()
inside = 0
for p in pages:
    a = p << 12
    k = bisect.bisect_right(starts, a) - 1
    if k >= 0 and a < ranges[k][1]:
        per[ranges[k][2].split("/")[-1]] += 1
        inside += 1
total_text = sum((e - s + 0xFFF) >> 12 for s, e, _ in ranges)
print(f"executed 4 KiB pages: {len(pages):,} ({len(pages) * 4 / 1024:.1f} MiB); inside cache __TEXT: {inside:,} "
      f"of {total_text:,} __TEXT pages ({inside / total_text:.2%})")
for name, n in per.most_common(15):
    print(f"  {n:6,} pages  {name}")

# executed functions and their original byte size (translated code is ~1.75x of it, E-05/E-09)
fstarts, fend = [], {}
for im in cache.images():
    t = im.section("__TEXT", "__text")
    if not t:
        continue
    ss = sorted({a & ~1 for a in im.function_starts_raw() if t.addr <= (a & ~1) < t.addr + t.size})
    for k, s in enumerate(ss):
        fend[s] = ss[k + 1] if k + 1 < len(ss) else t.addr + t.size
        fstarts.append(s)
fstarts.sort()
hit = set()
for line in op(sys.argv[2], "rt"):
    a = int(line.split("\t")[0], 16) - slide
    k = bisect.bisect_right(fstarts, a) - 1
    if k >= 0 and a < fend[fstarts[k]]:
        hit.add(fstarts[k])
nbytes = sum(fend[s] - s for s in hit)
fn_pages = set()
for s in hit:
    for p in range(s >> 12, ((fend[s] - 1) >> 12) + 1):
        fn_pages.add(p)
print(f"executed functions: {len(hit):,}, original bytes {nbytes:,} ({nbytes / 2**20:.2f} MiB); "
      f"x1.75 translated ~ {1.75 * nbytes / 2**20:.2f} MiB; pages spanned by these functions {len(fn_pages):,}")
