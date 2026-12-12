#!/usr/bin/env python3
"""Turn NanoVM probe output in serial logs into memory-profile.jsonl + memory-attribution.csv.

    python3 -I nvmp2json.py --out DIR RUN.json [RUN.json ...]
RUN.json: {"run": "nvp222a", "os": "2.2.2", "probe": true, "log": "<serial.log>",
           "windows": [["boot",0,180],["idle",180,300],["app",310,420]]}
Windows are kernel seconds (probe t=); samples outside every window get scenario "other".

Accounting (all in 4 KiB pages, every physical page in exactly one global class):
  total = free + noobj + kobj + wired + anon_{priv,shared,unmapped} + file_{priv,shared,unmapped}
Per process: pss = private + shared/n (from the probe's pss16, 1/16-page units), so the sum
of process PSS equals the user-mapped pages exactly (no double counting); "shared" pages are
counted once in the global class. Reclaimable = file pages that are clean and not wired
(dropped and re-read from flash) + free; compressible = anon pages not wired (the zpager can
take them, not free); everything else non-reclaimable.
"""
import argparse, csv, json, os, re, statistics

LINE = re.compile(r"\[NVMP\] t=(\d+)\.(\d+) seq=(\d+)((?: \w+=\d+)+)")
TLINE = re.compile(r"\[NVMP-T\] seq=(\d+) pid=(-?\d+) comm=(\S*) ap=(\d+) apd=(\d+) fp=(\d+) sh=(\d+) pss16=(\d+)")
ZLINE = re.compile(r"N31-ZONES: total=(\d+)KiB\(used=(\d+)KiB\)(.*)")
ELINE = re.compile(r"\[NVMP-END\] seq=(\d+) walk_us=(\d+) print_us=(\d+)")
HB = re.compile(r"\[N31-HB t=(\d+)s\] free=(\d+) act=(\d+) inact=(\d+) wire=(\d+)")
CLASSES = ["free", "noobj", "kobj", "wired", "anon_priv", "anon_shared", "anon_unmapped",
           "file_priv", "file_shared", "file_unmapped"]

def parse(run):
    import gzip
    lp = run["log"] if os.path.isabs(run["log"]) else os.path.join(os.path.dirname(os.path.abspath(run["_path"])), run["log"])
    raw = (gzip.open(lp) if lp.endswith(".gz") else open(lp, "rb")).read().decode("latin-1")
    lines = re.split(r"[\r\n]+", raw)
    samples, by_seq, cur = [], {}, None
    hb = []
    for ln in lines:
        m = LINE.search(ln)
        if m:
            kv = dict((k, int(v)) for k, v in re.findall(r"(\w+)=(\d+)", m.group(4)))
            cur = {"t": int(m.group(1)) + int(m.group(2)) / 1000.0, "seq": int(m.group(3)), "g": kv,
                   "procs": [], "zones": None, "walk_us": None, "print_us": None}
            samples.append(cur); by_seq[cur["seq"]] = cur; continue
        m = TLINE.search(ln)
        if m and int(m.group(1)) in by_seq:
            s = by_seq[int(m.group(1))]
            s["procs"].append({"pid": int(m.group(2)), "comm": m.group(3), "anon_priv": int(m.group(4)),
                               "anon_priv_dirty": int(m.group(5)), "file_priv": int(m.group(6)),
                               "shared_mapped": int(m.group(7)), "pss16": int(m.group(8))})
            continue
        m = ZLINE.search(ln)
        if m and cur is not None and cur["zones"] is None:
            top = [(n.strip(), int(u), int(c)) for n, u, c in re.findall(r" ([^=]+?)=(\d+)/(\d+)K", m.group(3))]
            cur["zones"] = {"total_kib": int(m.group(1)), "used_kib": int(m.group(2)),
                            "top": [{"zone": n, "used_kib": u, "cur_kib": c} for n, u, c in top]}
            continue
        m = ELINE.search(ln)
        if m and int(m.group(1)) in by_seq:
            by_seq[int(m.group(1))]["walk_us"] = int(m.group(2)); by_seq[int(m.group(1))]["print_us"] = int(m.group(3))
            continue
        m = HB.search(ln)
        if m:
            hb.append({"t": int(m.group(1)), "free": int(m.group(2)), "active": int(m.group(3)),
                       "inactive": int(m.group(4)), "wire": int(m.group(5))})
    return samples, hb

def scenario(run, t):
    for name, a, b in run.get("windows", []):
        if a <= t < b:
            return name
    return "other"

def derive(s):
    g = s["g"]
    d = {c: g.get(c, 0) for c in CLASSES}
    d["total"] = g.get("total", 0)
    d["class_sum"] = sum(d[c] for c in CLASSES)
    d["used"] = d["total"] - d["free"]
    d["reclaimable_file_clean"] = g.get("file_clean", 0)
    d["compressible_anon"] = d["anon_priv"] + d["anon_shared"] + d["anon_unmapped"]
    d["non_reclaimable"] = d["used"] - d["reclaimable_file_clean"] - d["compressible_anon"]
    d["zram_slabs"] = g.get("z_slabs", 0); d["zram_stored"] = g.get("z_stored", 0)
    d["user_mapped"] = d["anon_priv"] + d["anon_shared"] + d["file_priv"] + d["file_shared"]
    d["pss_sum"] = sum(p["pss16"] for p in s["procs"]) / 16.0
    return d

def main():
    ap = argparse.ArgumentParser(); ap.add_argument("--out", required=True); ap.add_argument("runs", nargs="+")
    a = ap.parse_args(); os.makedirs(a.out, exist_ok=True)
    jl = open(os.path.join(a.out, "memory-profile.jsonl"), "w")
    rows = []
    summary = []
    for rp in a.runs:
        run = json.load(open(rp)); run["_path"] = rp
        samples, hb = parse(run)
        for s in samples:
            d = derive(s)
            rec = {"run": run["run"], "os": run["os"], "probe": run["probe"], "t": s["t"], "seq": s["seq"],
                   "scenario": scenario(run, s["t"]), "pages": d, "raw": s["g"], "walk_us": s["walk_us"],
                   "print_us": s["print_us"], "zones": s["zones"],
                   "procs": sorted(s["procs"], key=lambda p: -p["pss16"])}
            jl.write(json.dumps(rec, sort_keys=True) + "\n")
        for h in hb:
            jl.write(json.dumps({"run": run["run"], "os": run["os"], "probe": run["probe"], "t": h["t"],
                                 "scenario": scenario(run, h["t"]), "heartbeat": h}, sort_keys=True) + "\n")
        # attribution rows: per scenario, per consumer, peak and steady (median of the window)
        scen = {}
        for s in samples:
            scen.setdefault(scenario(run, s["t"]), []).append(s)
        for sc, ss in scen.items():
            cons = {}
            def add(key, kind, v):
                cons.setdefault((key, kind), []).append(v)
            for s in ss:
                d = derive(s)
                for c in CLASSES:
                    add("class:" + c, "global", d[c])
                add("kernel:zones", "kernel", (s["zones"] or {}).get("total_kib", 0) / 4.0)
                add("user:no-task-pmap", "user_unattributed", max(0.0, d["user_mapped"] - d["pss_sum"]))
                for z in (s["zones"] or {}).get("top", []):
                    add("zone:" + z["zone"], "kernel", z["cur_kib"] / 4.0)
                seen = set()
                for p in s["procs"]:
                    k = "proc:" + p["comm"]
                    if k in seen: k += "#%d" % p["pid"]
                    seen.add(k)
                    add(k, "user_pss", p["pss16"] / 16.0)
                    add(k + ":anon_priv", "user_private", p["anon_priv"])
            for (k, kind), v in cons.items():
                rows.append({"run": run["run"], "os": run["os"], "probe": run["probe"], "scenario": sc,
                             "consumer": k, "kind": kind, "samples": len(v), "peak_pages": max(v),
                             "steady_pages": round(statistics.median(v), 2),
                             "peak_kib": round(max(v) * 4, 1), "steady_kib": round(statistics.median(v) * 4, 1)})
    jl.close()
    with open(os.path.join(a.out, "memory-attribution.csv"), "w", newline="") as fh:
        w = csv.DictWriter(fh, fieldnames=list(rows[0].keys()) if rows else ["run"])
        w.writeheader(); [w.writerow(r) for r in rows]
    print("wrote", len(rows), "attribution rows")

if __name__ == "__main__":
    main()
