#!/usr/bin/env python3
"""A/B summary of probe v2.1 runs: python3 -I tools/nb03ab.py LOG...  (plain or .gz)
Per run: file evictions, page-ins, refaults, rescues, page-in wait, zpager page-outs, free/active/wired medians
(over t >= FROM s, default 250), and the same over the interaction window (crown press onward, t >= 300)."""
import gzip, re, sys, statistics
KV = re.compile(r"(\w+)=([-0-9.x]+)")
def op(p): return gzip.open(p, "rt", errors="replace") if p.endswith(".gz") else open(p, errors="replace")
FROM = 250.0
print("| run | wsback | evict | file page-ins | refault | refault % | rescue | rdeny | page-in wait s | wait s, t>=300 | "
      "refault t>=300 | z page-outs | z page-ins | free med | active med | inactive med | wire med |")
print("|---" * 17 + "|")
for log in sys.argv[1:]:
    t = None; W = []; S = []
    for line in op(log):
        i = line.find("[NVMP")
        if i < 0: continue
        line = line[i:]
        d = dict(KV.findall(line))
        if line.startswith("[NVMP] ") and "t" in d:
            t = float(d["t"]); S.append((t, d))
        elif line.startswith("[NVMP-W] ") and t is not None:
            W.append((t, {k: int(v) for k, v in d.items() if k != "t"}))
    if not W: continue
    last = W[-1][1]
    w300 = next((w for tt, w in W if tt >= 300), W[-1][1])
    z = [(tt, d) for tt, d in S]
    def med(k): 
        v = [int(d[k]) for tt, d in z if tt >= FROM and k in d]
        return statistics.median(v) if v else "-"
    zl = z[-1][1]
    name = log.rsplit("/", 1)[-1].split(".")[0]
    print(f"| {name} | {last.get('wsback', 0)} | {last['evict']} | {last['req']} | {last['refault']} | "
          f"{100 * last['refault'] / max(1, last['req']):.1f} | {last.get('rescue', 0)} | {last.get('rdeny', 0)} | "
          f"{last['req_us'] / 1e6:.1f} | {(last['req_us'] - w300['req_us']) / 1e6:.1f} | {last['refault'] - w300['refault']} | "
          f"{zl.get('z_po', '-')} | {zl.get('z_pi', '-')} | {med("vm_free")} | {med("vm_active")} | {med("vm_inactive")} | {med("vm_wire")} |")
