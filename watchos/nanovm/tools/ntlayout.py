#!/usr/bin/env python3
"""Working-set estimate for translated code under different layouts (T8).

Input: NanoEmu block counts from a watchOS 2.2.2 boot (NanoTranslate
results/ntb-w222.tsv: pc(slid) ninsn count bytes) and the dyld cache.

For every layout it counts the 4 KiB pages of code that the boot touches:
  orig      : original cache __TEXT order (what a straight 1:1 translation
              in the same order would touch, scaled by the size factor)
  func-hot  : executed functions packed together, hottest first
  block-hot : executed basic blocks only (hot/cold split inside functions),
              hottest first
and how many pages cover 50/90/99 % of dynamic instructions.
Code growth from translation is a factor (default 1.75, NanoTranslate
DESIGN.md section 9); it is applied to byte sizes, not measured per block.
"""
import argparse, bisect, json, math, os, sys
from collections import defaultdict
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "NanoTranslate"))
from nt.macho import DyldCache

PG = 4096

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("cache"); ap.add_argument("tsv"); ap.add_argument("hotspots_json")
    ap.add_argument("--grow", type=float, default=1.75)
    a = ap.parse_args()
    slide = int(json.load(open(a.hotspots_json))["slide"])
    c = DyldCache(a.cache)
    # executable mapping range
    tx = [m for m in c.maps if m[4] & 4][0]
    tlo, thi = tx[0], tx[0] + tx[1]
    blocks = []
    for line in open(a.tsv):
        pc, n, cnt, size = line.split("\t")
        pc = (int(pc, 16) - slide) & ~1
        if tlo <= pc < thi:
            blocks.append((pc, int(n), int(cnt), int(size)))
    total_dyn = sum(n * k for _, n, k, _ in blocks)
    # function index
    fst, fend = [], {}
    for im in c.images():
        t = im.section("__TEXT", "__text")
        if not t:
            continue
        ss = sorted({x & ~1 for x in im.function_starts_raw() if t.addr <= (x & ~1) < t.addr + t.size})
        for k, s in enumerate(ss):
            fend[s] = ss[k + 1] if k + 1 < len(ss) else t.addr + t.size
            fst.append(s)
    fst.sort()
    fheat, fsize = defaultdict(int), {}
    for pc, n, k, size in blocks:
        i = bisect.bisect_right(fst, pc) - 1
        if i < 0:
            continue
        f = fst[i]
        if pc >= fend[f]:
            continue
        fheat[f] += n * k
        fsize[f] = fend[f] - f
    out = {}
    # orig layout: pages of the original __TEXT touched by any executed block
    pages = set()
    for pc, n, k, size in blocks:
        for p in range(pc // PG, (pc + max(size, 1) - 1) // PG + 1):
            pages.add(p)
    out["orig_pages_touched"] = len(pages)
    out["orig_pages_touched_scaled"] = math.ceil(len(pages) * a.grow)
    out["exec_functions"] = len(fheat)
    out["exec_function_bytes"] = sum(fsize.values())
    out["exec_block_bytes"] = sum(s for *_, s in blocks)
    out["func_hot_pages"] = math.ceil(out["exec_function_bytes"] * a.grow / PG)
    out["block_hot_pages"] = math.ceil(out["exec_block_bytes"] * a.grow / PG)
    out["total_dyn_insn"] = total_dyn
    # pages needed to cover X % of dynamic instructions
    def cover(items, total=None):  # items: list of (heat, bytes)
        tot = total or total_dyn
        items = sorted(items, key=lambda x: -x[0] / max(x[1], 1))
        res, acc, by = {}, 0, 0
        goals = [0.5, 0.9, 0.99, 0.999]
        for h, b in items:
            acc += h; by += b
            while goals and acc >= goals[0] * tot:
                res[f"{goals[0]*100:g}%"] = math.ceil(by * a.grow / PG); goals.pop(0)
        return res
    out["func_hot_cover"] = cover([(fheat[f], fsize[f]) for f in fheat], sum(fheat.values()))
    out["block_hot_cover"] = cover([(n * k, s) for _, n, k, s in blocks])
    # original order coverage: hottest original pages first
    pheat = defaultdict(int)
    for pc, n, k, size in blocks:
        pheat[pc // PG] += n * k
    res, acc, cnt = {}, 0, 0
    goals = [0.5, 0.9, 0.99, 0.999]
    for p, h in sorted(pheat.items(), key=lambda x: -x[1]):
        acc += h; cnt += 1
        while goals and acc >= goals[0] * total_dyn:
            res[f"{goals[0]*100:g}%"] = math.ceil(cnt * a.grow); goals.pop(0)
    out["orig_cover_scaled"] = res
    # original __TEXT pages that would carry an entry stub for an executed
    # function (patched pages: dirty COW copies unless patched at page-in)
    out["orig_pages_with_exec_entry"] = len({f // PG for f in fheat})
    out["dyn_insn_in_functions"] = sum(fheat.values())
    out["grow"] = a.grow
    print(json.dumps(out, indent=1))

if __name__ == "__main__":
    main()
