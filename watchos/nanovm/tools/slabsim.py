#!/usr/bin/env python3
"""Pool-occupancy model for compressed-page allocators, driven by real
per-page compressed sizes (CSV from bench/pagebench.c).

For N input pages it reports how many 4 KiB physical pages each allocator
needs, and the net saving (input pages - pool pages - pages left in RAM
because they were rejected - metadata pages).

Allocators:
  n31      : n31_zpager classes 128/256/512/816/1360/2048, cap 2046 B,
             rejected pages stay resident (current kernel behaviour),
             metadata 20 B/entry + 20 B/slab (+315 KiB fixed, reported apart)
  n31+cap3k: same classes + a 3072-B class (1 per page => no gain) -- shows
             that raising the cap alone does not help with these classes
  zs16     : zsmalloc-like, 16-B class spacing, zspage of 1..4 pages chosen
             to minimise waste, cap = huge threshold (pages above it stay
             resident), same-filled pages cost 0 B
  zs16+sf  : zs16 with same-filled pages detected (cost 0 B, 1 word meta)
  ideal    : sum of compressed bytes / 4096 (lower bound)

Two packing modes: 'packed' (every slab full: best case) and 'churn'
(random insert/delete to a steady state, measuring partially filled slabs).
"""
import csv, math, random, sys, argparse
from collections import defaultdict

PG = 4096

def n31_classes():
    return [(128, 32), (256, 16), (512, 8), (816, 5), (1360, 3), (2048, 2)]

def zs_classes(step=16, lo=32, cap=3264, max_pages=4):
    out = []
    s = lo
    while s <= cap:
        best = None
        for k in range(1, max_pages + 1):
            objs = (k * PG) // s
            waste = k * PG - objs * s
            if best is None or waste / (k * PG) < best[2]:
                best = (k, objs, waste / (k * PG))
        out.append((s, best[1], best[0]))  # size, objs per zspage, pages per zspage
        s += step
    return out

def class_for(size, classes):
    for c in classes:
        if size <= c[0]:
            return c
    return None

def model(rows, codec, alloc, cap, same_zero=True, churn=False, seed=1):
    """returns dict with pool_pages, resident_rejects, meta_bytes, n"""
    if alloc.startswith("n31"):
        classes = [(s, n, 1) for s, n in n31_classes()]
        if alloc == "n31+cap3k":
            classes.append((3072, 1, 1))
        meta_entry, meta_slab = 20, 20
    elif alloc.startswith("zs"):
        classes = zs_classes(cap=cap)
        meta_entry, meta_slab = 8, 32   # zram table entry ~8 B (handle+flags), zspage struct
    else:
        classes = None
        meta_entry, meta_slab = 0, 0
    sizes = []
    rejects = 0
    sf_pages = 0
    for r in rows:
        same = int(r["same"])
        s = int(r[codec])
        if same == 1 and alloc.startswith("n31"):
            sizes.append(0); continue                 # n31 stores zero pages in 0 B
        if same and alloc in ("zs16+sf", "ideal"):
            sizes.append(0); sf_pages += 1; continue
        if alloc.startswith("n31"):
            lim = 3072 if alloc == "n31+cap3k" else 2046
            if s > lim:
                rejects += 1; continue
        elif alloc.startswith("zs") and s > cap:
            rejects += 1; continue
        elif alloc == "ideal" and s >= PG:
            rejects += 1; continue
        sizes.append(s)
    n_stored = len(sizes)
    if classes is None:
        pool = math.ceil(sum(sizes) / PG)
        return dict(pool=pool, rejects=rejects, meta=0, n=len(rows), stored=n_stored)
    # objects per class
    per = defaultdict(int)
    for s in sizes:
        if s == 0:
            continue
        c = class_for(s, classes)
        per[c] += 1
    pool = 0
    nslabs = 0
    if not churn:
        for (sz, objs, pgs), cnt in per.items():
            z = math.ceil(cnt / objs)
            nslabs += z
            pool += z * pgs
    else:
        # churn: fill, then free a random 50 % of objects (pageins / exits);
        # a slab page returns only when it is empty (no compaction), as in n31.
        # Reported per 1000 *original* pages, with the live set halved.
        rng = random.Random(seed)
        for (sz, objs, pgs), cnt in per.items():
            slabs = [objs] * (cnt // objs) + ([cnt % objs] if cnt % objs else [])
            occ = []
            for i, u in enumerate(slabs):
                occ += [i] * u
            rng.shuffle(occ)
            for i in occ[: len(occ) // 2]:
                slabs[i] -= 1
            used = sum(1 for u in slabs if u > 0)
            nslabs += used
            pool += used * pgs
        n_stored = n_stored // 2          # same-filled (0 B) entries halve too
    meta = n_stored * meta_entry + nslabs * meta_slab
    return dict(pool=pool, rejects=rejects, meta=meta, n=len(rows), stored=n_stored)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("csv", nargs="+")
    ap.add_argument("--codec", default="lz4")
    ap.add_argument("--cap", type=int, default=3264)
    a = ap.parse_args()
    print(f"# codec={a.codec} zs-cap={a.cap}; numbers are 4 KiB pages per 1000 input pages")
    print(f"{'corpus':<12} {'alloc':<10} {'mode':<7} {'pool':>6} {'resid':>6} {'meta':>6} {'stored':>6} {'net_saved':>9} {'eff_ratio':>9}")
    for path in a.csv:
        rows = list(csv.DictReader(open(path)))
        name = path.split("/")[-1].replace(".sizes.csv", "")
        for alloc, codec in (("n31", "n31lz4"), ("n31+cap3k", a.codec), ("zs16", a.codec), ("zs16+sf", a.codec), ("ideal", a.codec)):
            for churn in (False, True):
                if alloc == "ideal" and churn:
                    continue
                m = model(rows, codec, alloc, a.cap, churn=churn)
                k = 1000.0 / m["n"]
                pool, resid, meta = m["pool"] * k, m["rejects"] * k, m["meta"] / PG * k
                stored = m["stored"] * k
                net = stored - pool - meta
                eff = (stored / (pool + meta)) if pool + meta else float("inf")
                print(f"{name:<12} {alloc:<10} {'half' if churn else 'packed':<7} {pool:6.0f} {resid:6.0f} {meta:6.1f} {stored:6.0f} {net:9.0f} {eff:9.2f}")

if __name__ == "__main__":
    main()
