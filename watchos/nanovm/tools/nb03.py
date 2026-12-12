#!/usr/bin/env python3
"""NB-03 analysis of probe v2 lines in one serial log (plain or .gz).

    python3 -I tools/nb03.py LOG [--seq N]   -> markdown on stdout

[NVMP-R]  region dump of one task (fill_procregioninfo per region, like vmmap)
[NVMP-U]  user pmaps in pv lists that are no listed task's pmap
[NVMP-W]  clean-file eviction / file page-in / refault counters (cumulative)
[NVMP-T]  per-task line, v2 carries pm=<pmap>
"""
import gzip, re, sys, collections

TAGS = {1: "malloc", 2: "malloc_small", 3: "malloc_large", 4: "malloc_huge", 6: "realloc", 7: "malloc_tiny",
        8: "malloc_large_reusable", 9: "malloc_large_reused", 11: "malloc_nano", 20: "mach_msg", 21: "iokit",
        30: "stack", 31: "guard", 32: "shared_pmap", 33: "dylib", 34: "objc_dispatchers", 35: "unshared_pmap",
        41: "foundation", 42: "coregraphics", 43: "coreservices", 50: "ats(fonts)", 51: "layerkit(CA)",
        52: "cgimage", 54: "cg_data", 55: "cg_shared", 56: "cg_framebuffers", 57: "cg_backingstores",
        60: "dyld", 61: "dyld_malloc", 62: "sqlite", 63: "javascriptcore", 66: "glsl", 68: "coreimage",
        70: "imageio", 71: "coreprofile", 72: "assetsd"}
KV = re.compile(r"(\w+)=(\S*)")


def opener(p):
    return gzip.open(p, "rt", errors="replace") if p.endswith(".gz") else open(p, errors="replace")


def kv(line):
    return {k: v for k, v in KV.findall(line)}


def num(v):
    try:
        return int(v, 0)
    except ValueError:
        try:
            return float(v)
        except ValueError:
            return v


def main():
    log = sys.argv[1]
    want = int(sys.argv[sys.argv.index("--seq") + 1]) if "--seq" in sys.argv else None
    regions = collections.defaultdict(list)   # seq -> [dict]
    rend = {}
    unk = collections.defaultdict(list)
    ws = {}
    tasks = collections.defaultdict(dict)     # seq -> pm -> (pid, comm)
    tsec = {}
    unnest = []
    for line in opener(log):
        i = line.find("[NVMP")
        if i < 0:
            continue
        line = line[i:]
        d = {k: num(v) for k, v in kv(line).items()}
        if line.startswith("[NVMP] ") and isinstance(d.get("seq"), int):
            tsec[d["seq"]] = d.get("t")
        elif line.startswith("[NVMP-R] "):
            d["path"] = line.split(" path=", 1)[1].strip() if " path=" in line else "-"
            regions[d["seq"]].append(d)
        elif line.startswith("[NVMP-RE] "):
            rend[d["seq"]] = d
        elif line.startswith("[NVMP-U] "):
            unk[d["seq"]].append(d)
        elif line.startswith("[NVMP-N] "):
            unnest.append((max(tsec) if tsec else -1, d))
        elif line.startswith("[NVMP-W] "):
            ws[d["seq"]] = d
        elif line.startswith("[NVMP-T] ") and "pm" in d:
            tasks[d["seq"]][str(d["pm"])] = (d.get("pid"), d.get("comm"))

    print(f"# NB-03 probe v2: {log}\n")
    # ---------- item 1 ----------
    seqs = sorted(s for s in regions if s in rend)
    if seqs:
        s = want if want in regions else seqs[-1]
        rs = regions[s]
        print(f"## Item 1: Carousel regions, seq {s} (t={tsec.get(s)} s), pid {rend[s]['pid']}, "
              f"{rend[s]['regions']} regions, resident sum {rend[s]['res_sum']} pages\n")
        cat = collections.defaultdict(lambda: [0, 0, 0, 0, 0])   # res, dirty, priv, shr, regions
        for r in rs:
            if r["path"] != "-":
                p = r["path"]
                if "dyld_shared_cache" in p:
                    k = "file: dyld shared cache"
                elif p.endswith((".ttf", ".otf", ".ttc")) or "/Fonts/" in p:
                    k = "file: fonts"
                elif p.endswith(".car") or p.endswith(".png") or p.endswith(".jpg"):
                    k = "file: image assets (.car/.png)"
                else:
                    k = "file: " + p.rsplit("/", 1)[-1][:40]
            else:
                k = f"anon: {TAGS.get(r['tag'], 'tag ' + str(r['tag']))}"
            c = cat[k]
            c[0] += r["res"]; c[1] += r["dirty"]; c[2] += r["priv"]; c[3] += r["shr"]; c[4] += 1
        tot = sum(c[0] for c in cat.values()) or 1
        print("| category | regions | resident pages | MiB | % | dirty | private | shared |")
        print("|---|---|---|---|---|---|---|---|")
        for k, c in sorted(cat.items(), key=lambda kv_: -kv_[1][0])[:25]:
            print(f"| {k} | {c[4]} | {c[0]} | {c[0] / 256:.2f} | {100 * c[0] / tot:.1f} | {c[1]} | {c[2]} | {c[3]} |")
        print("\nLargest single regions:\n")
        print("| addr | size pages | tag | resident | dirty | private | shared | share mode | path |")
        print("|---|---|---|---|---|---|---|---|---|")
        for r in sorted(rs, key=lambda r: -r["res"])[:15]:
            print(f"| {r['a']:#010x} | {r['sz']} | {TAGS.get(r['tag'], r['tag'])} | {r['res']} | {r['dirty']} | "
                  f"{r['priv']} | {r['shr']} | {r['smode']} | {r['path'][-60:]} |")
        # trend of top categories over dumps
        print("\nResident pages by top category across dumps:\n")
        top = [k for k, _ in sorted(cat.items(), key=lambda kv_: -kv_[1][0])[:8]]
        print("| seq | t s | total | " + " | ".join(top) + " |")
        print("|---" * (3 + len(top)) + "|")
        for q in seqs:
            cc = collections.Counter()
            for r in regions[q]:
                if r["path"] != "-":
                    p = r["path"]
                    k = ("file: dyld shared cache" if "dyld_shared_cache" in p else
                         "file: fonts" if (p.endswith((".ttf", ".otf", ".ttc")) or "/Fonts/" in p) else
                         "file: image assets (.car/.png)" if p.endswith((".car", ".png", ".jpg")) else
                         "file: " + p.rsplit("/", 1)[-1][:40])
                else:
                    k = f"anon: {TAGS.get(r['tag'], 'tag ' + str(r['tag']))}"
                cc[k] += r["res"]
            print(f"| {q} | {tsec.get(q)} | {rend[q]['res_sum']} | " + " | ".join(str(cc[k]) for k in top) + " |")
        print()

    # ---------- item 2 ----------
    if ws:
        ks = sorted(ws)
        print("## Item 2: clean file pages, eviction and refault (cumulative counters, per-interval rates)\n")
        print("| seq | t s | evict | evict/s | file page-ins | refault | refault/s | refault % of page-ins | "
              "d<256 | d<1k | d<4k | d<16k | d<64k | more | mean page-in µs |")
        print("|---" * 15 + "|")
        prev = None
        for q in ks:
            w = ws[q]
            t = tsec.get(q) or 0
            if prev:
                pw, pt = prev
                dt = max(1e-9, (t - pt))
                ev = (w["evict"] - pw["evict"]) / dt
                rf = (w["refault"] - pw["refault"]) / dt
            else:
                ev = rf = 0
            mean = w["req_us"] / w["req"] if w["req"] else 0
            pct = 100 * w["refault"] / w["req"] if w["req"] else 0
            print(f"| {q} | {t} | {w['evict']} | {ev:.1f} | {w['req']} | {w['refault']} | {rf:.1f} | {pct:.1f} | "
                  f"{w['d256']} | {w['d1k']} | {w['d4k']} | {w['d16k']} | {w['d64k']} | {w['dmore']} | {mean:.0f} |")
            prev = (w, t)
        last = ws[ks[-1]]
        if last["evict"]:
            print(f"\nRefaults / evictions over the boot: {last['refault']} / {last['evict']} = "
                  f"{100 * last['refault'] / last['evict']:.1f}% (shadow table 4096 slots: a refault at distance "
                  f">4096 evictions is only caught if its slot was not overwritten, so long-distance counts are a "
                  f"lower bound)\n")

    # ---------- item 3 ----------
    if unnest or (ws and "nest" in ws[max(ws)]):
        allpm = {}
        for q in sorted(tasks):
            for pm, who in tasks[q].items():
                allpm[pm] = who
        last = ws[max(ws)] if ws else {}
        print(f"## Item 3: shared-region nesting\n\nnest calls {last.get('nest')}, unnest calls {last.get('unnest')}"
              f" (cumulative at the last sample)\n")
        if unnest:
            print("| after seq | pmap | task | start | end | pages |")
            print("|---|---|---|---|---|---|")
            for q, d in unnest[:60]:
                later = [tasks[k][str(d["pm"])] for k in sorted(tasks) if k > q and str(d["pm"]) in tasks[k]]
                who = later[0] if later else allpm.get(str(d["pm"]))
                print(f"| {q} | {d['pm']:#x} | {who[0] if who else '?'} {who[1] if who else ''} | {d['s']:#010x} | "
                      f"{d['e']:#010x} | {(d['e'] - d['s']) >> 12} |")
            print()
    if unk:
        everpm = {}
        for q in sorted(tasks):
            for pm, who in tasks[q].items():
                everpm.setdefault(pm, []).append((q, who))
        print("## Item 3: user pmaps that are no current task's pmap\n")
        print("| seq | t s | pmap | pages it maps | pm_refcnt | pm_shared | resident_count | was a task pmap? |")
        print("|---|---|---|---|---|---|---|---|")
        for q in sorted(unk):
            for u in unk[q]:
                if "pm" not in u:
                    print(f"| {q} | {tsec.get(q)} | overflow | {u.get('overflow_pages')} | | | | |")
                    continue
                pm = str(u["pm"])
                hist = everpm.get(pm, [])
                before = [h for h in hist if h[0] < q]
                after = [h for h in hist if h[0] > q]
                note = []
                if before:
                    note.append(f"last seen seq {before[-1][0]} as pid {before[-1][1][0]} {before[-1][1][1]}")
                if after:
                    note.append(f"reused seq {after[0][0]} by pid {after[0][1][0]} {after[0][1][1]}")
                print(f"| {q} | {tsec.get(q)} | {pm} | {u['pages']} | {u['refcnt']} | {u['shared']} | {u['resident']} | "
                      f"{'; '.join(note) or 'never seen as a task pmap'} |")
        print()


if __name__ == "__main__":
    main()
