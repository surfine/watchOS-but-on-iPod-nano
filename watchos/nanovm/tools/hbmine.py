#!/usr/bin/env python3
"""Mine the N31 kernel heartbeat lines ([N31-HB ...]) from NanoEmu serial
logs into a memory time series and a per-run summary.

  [N31-HB t=180s] free=283 act=4566 inact=4738 wire=5191 thr=0
                  z=4160/1310(339e,0=145,po=24179,pi=17332) proc=...

All counts are 4 KiB pages. 'z=a/b(ce,0=d,po=e,pi=f)': a stored pages,
b slab pages (c of them in N31 external DRAM windows), d zero pages,
e/f cumulative pageouts/pageins.

Accounting check: free+act+inact+wire + (slab pages not in external DRAM)
should be close to memSize/4096. Slab pages come from vm_page_grab() and
sit on no queue, so the kernel's own counters do not show them.
"""
import glob, os, re, sys, json

HB = re.compile(r"\[N31-HB t=(\d+)s\] free=(\d+) act=(\d+) inact=(\d+) wire=(\d+) thr=(\d+) "
                r"z=(\d+)/(\d+)\((\d+)e,0=(\d+),po=(\d+),pi=(\d+)\)")
MEMSIZE = re.compile(r"memSize:\s+0x([0-9a-f]+)")

def parse(path):
    rows, mem = [], None
    with open(path, errors="replace") as f:
        for line in f:
            m = HB.search(line)
            if m:
                rows.append(tuple(int(x) for x in m.groups()))
            elif mem is None:
                mm = MEMSIZE.search(line)
                if mm:
                    mem = int(mm.group(1), 16) // 4096
    return mem, rows

def summarise(path):
    mem, rows = parse(path)
    if len(rows) < 3:
        return None
    last = rows[-1]
    t, free, act, inact, wire, thr, st, slabs, ext, zero, po, pi = last
    acct = free + act + inact + wire + (slabs - ext)
    eff = st / slabs if slabs else 0
    return dict(log=os.path.relpath(path), memsize=mem, t=t, free=free, act=act, inact=inact,
                wire=wire, stored=st, slabs=slabs, ext=ext, zero=zero, po=po, pi=pi,
                refault=pi / po if po else 0, eff=eff,
                min_free=min(r[1] for r in rows), acct=acct,
                unaccounted=(mem - acct) if mem else None,
                net_saved=st - slabs)

def main():
    logs = sys.argv[1:]
    out = []
    for p in logs:
        s = summarise(p)
        if s:
            out.append(s)
    out.sort(key=lambda s: s["t"], reverse=True)
    hdr = ("log", "t", "free", "minfree", "act", "inact", "wire", "stored", "slabs", "ext",
           "netsav", "eff", "po", "pi", "refault", "unacct")
    print("\t".join(hdr))
    for s in out:
        print("\t".join(str(x) for x in (s["log"][-40:], s["t"], s["free"], s["min_free"], s["act"], s["inact"],
                                          s["wire"], s["stored"], s["slabs"], s["ext"], s["net_saved"],
                                          f'{s["eff"]:.2f}', s["po"], s["pi"], f'{s["refault"]:.2f}',
                                          s["unaccounted"])))
    json.dump(out, open(os.environ.get("HB_JSON", "/dev/null"), "w"), indent=1)

if __name__ == "__main__":
    main()
