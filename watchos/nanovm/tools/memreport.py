#!/usr/bin/env python3
"""Summarise memory-profile.jsonl: per run and scenario peak/steady, top-10 consumers,
top-5 boot transients, reclaimable vs non-reclaimable, probe cost.

    python3 -I memreport.py memory-profile.jsonl > report.md

Consumers form a partition of the managed pages (they add up to `total` in every sample):
  proc:<comm>        user PSS (private + shared/n over the mappers)
  kernel:zones       zone memory (N31-ZONES total, cur size)
  kernel:kmem-other  kernel_object pages minus zones (kalloc_map large, kernel stacks, ...)
  kernel:noobj       pages with no VM object (page tables, pv tables, zpager pool pages, ...)
  kernel:wired-other wired pages that no user process maps (IOKit, mlock'd buffers)
  user:no-task-pmap  user-mapped pages mapped by no task's pmap (inferred: shared-region nested pmap)
  cache:file-unmapped  file pages nobody maps (page cache)
  anon:unmapped      anonymous pages nobody maps (pipes/shm/in-flight pageout)
  free
"""
import json, sys, statistics
from collections import defaultdict

def consumers(r):
    p = r["pages"]; out = {}
    for pr in r["procs"]:
        k = "proc:" + pr["comm"]
        out[k] = out.get(k, 0) + pr["pss16"] / 16.0
    zones = (r["zones"] or {}).get("total_kib", 0) / 4.0
    wired_user = max(0.0, p["pss_sum"] - p["user_mapped"])
    # user-mapped pages whose pmap is no task's (pss16_check == sum of task PSS, so these are pages the
    # probe saw mapped only by other pmaps: inferred to be the nested shared-region pmap of the dyld
    # shared cache; not verified). Only visible when it exceeds the wired user pages (they net out).
    out["user:no-task-pmap"] = max(0.0, p["user_mapped"] - p["pss_sum"])
    out["kernel:zones"] = zones
    out["kernel:kmem-other"] = p["kobj"] - zones
    out["kernel:noobj"] = p["noobj"]
    out["kernel:wired-other"] = p["wired"] - wired_user
    out["cache:file-unmapped"] = p["file_unmapped"]
    out["anon:unmapped"] = p["anon_unmapped"]
    out["free"] = p["free"]
    # residual: pages mapped by >8 pmaps make pss_sum differ slightly from user_mapped; keep the sum exact
    out["_residual"] = p["total"] - sum(out.values())
    return out

def main():
    recs = [json.loads(l) for l in open(sys.argv[1])]
    S = [r for r in recs if "pages" in r]
    runs = defaultdict(list)
    for r in S: runs[r["run"]].append(r)
    hb = defaultdict(list)
    for r in recs:
        if "heartbeat" in r: hb[r["run"]].append(r)
    mib = lambda pg: "%.1f" % (pg * 4 / 1024.0)
    print("All values in MiB of 4 KiB pages; emulator (NanoEmu nano7, 62 MiB XNU, %d managed pages).\n" % S[0]["pages"]["total"])
    for run, ss in runs.items():
        o = ss[0]
        print("## %s (watchOS %s, probe %s, %d samples, t=%.0f..%.0f s)\n" % (run, o["os"], "on" if o["probe"] else "off", len(ss), ss[0]["t"], ss[-1]["t"]))
        sc = defaultdict(list)
        for r in ss: sc[r["scenario"]].append(r)
        print("| scenario | n | used peak | used steady | reclaimable (clean file) steady | compressible (anon) steady | non-reclaimable steady | free steady | zram stored/slab pages steady |")
        print("|---|---|---|---|---|---|---|---|---|")
        for name, rs in sc.items():
            med = lambda k: statistics.median(r["pages"][k] for r in rs)
            print("| %s | %d | %s | %s | %s | %s | %s | %s | %d/%d |" % (name, len(rs), mib(max(r["pages"]["used"] for r in rs)),
                  mib(med("used")), mib(med("reclaimable_file_clean")), mib(med("compressible_anon")),
                  mib(med("non_reclaimable")), mib(med("free")), med("zram_stored"), med("zram_slabs")))
        # top 10 consumers, steady state of the last non-boot scenario (or all if none)
        steady_sc = [n for n in sc if n not in ("boot", "other")] or list(sc)
        pool = [r for n in steady_sc for r in sc[n]]
        cons = defaultdict(list)
        for r in pool:
            for k, v in consumers(r).items(): cons[k].append(v)
        top = sorted(((statistics.median(v), max(v), k) for k, v in cons.items() if not k.startswith("_") and k != "free"), reverse=True)[:10]
        print("\nTop 10 consumers (steady = median over %s; peak = max):\n" % "+".join(steady_sc))
        print("| # | consumer | steady MiB | peak MiB |"); print("|---|---|---|---|")
        for i, (m, pk, k) in enumerate(top, 1):
            print("| %d | %s | %s | %s |" % (i, k, mib(m), mib(pk)))
        res = [abs(v) for v in cons["_residual"]]
        print("\nPartition residual (pages): median %.1f, max %.1f (non-zero only where [NVMP-T] lines were lost to interleaved serial output)\n" % (statistics.median(res), max(res)))
        # top 5 boot transients: peak during boot minus steady after boot
        if "boot" in sc and pool:
            bc = defaultdict(list)
            for r in sc["boot"]:
                for k, v in consumers(r).items(): bc[k].append(v)
            tr = sorted(((max(bc[k]) - statistics.median(cons.get(k, [0])), k, max(bc[k]), statistics.median(cons.get(k, [0])))
                         for k in bc if not k.startswith("_") and k != "free"), reverse=True)[:5]
            print("Top 5 boot transients (boot peak minus later steady):\n")
            print("| # | consumer | boot peak MiB | steady MiB | transient MiB |"); print("|---|---|---|---|---|")
            for i, (d, k, pk, st) in enumerate(tr, 1):
                print("| %d | %s | %s | %s | %s |" % (i, k, mib(pk), mib(st), mib(d)))
        w = [r["walk_us"] for r in ss if r.get("walk_us") is not None]
        pu = [r["print_us"] for r in ss if r.get("print_us") is not None]
        if w:
            per = (ss[-1]["t"] - ss[0]["t"]) / max(1, len(ss) - 1)
            print("\nProbe cost: walk median %.1f ms (max %.1f), print median %.1f ms; sampling every %.1f s -> %.2f%% of one CPU (median)\n" % (
                statistics.median(w) / 1000, max(w) / 1000, statistics.median(pu) / 1000, per,
                100.0 * (statistics.median(w) + statistics.median(pu)) / 1e6 / per))
    if hb:
        print("## Heartbeat ([N31-HB], present with the probe on and off)\n")
        print("| run | probe | samples | free median | active median | inactive median | wire median |"); print("|---|---|---|---|---|---|---|")
        for run, hs in hb.items():
            m = lambda k: statistics.median(h["heartbeat"][k] for h in hs)
            print("| %s | %s | %d | %s | %s | %s | %s |" % (run, "on" if hs[0]["probe"] else "off", len(hs), mib(m("free")), mib(m("active")), mib(m("inactive")), mib(m("wire"))))

main()
