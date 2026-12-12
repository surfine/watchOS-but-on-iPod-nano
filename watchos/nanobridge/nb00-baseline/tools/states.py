#!/usr/bin/env python3
"""Judge the NB-00 states (STATES.md) for one emulator run.

    python3 -B tools/states.py --log <serial.log> [--events <events.jsonl>] [--crawl <crawl.jsonl>]
                               [--shots-dir <dir>] [--logo-md5 <prefix>] [--uptime-min 150]
                               --out <states.json>

events.jsonl comes from tools/drive.py (one object per injection or screenshot, with the serial
log byte offset at that moment). crawl.jsonl comes from 22-app-crawl.py. Every verdict carries the
log lines or screenshot md5s it rests on, so a reader can check it without rerunning anything.
"""
import argparse
import hashlib
import json
import os
import re
import struct
import sys
import zlib


def md5(path):
    with open(path, "rb") as fh:
        return hashlib.md5(fh.read()).hexdigest()


def png_stats(path):
    data = open(path, "rb").read()
    pos, w, h, ct, idat = 8, 0, 0, 0, b""
    while pos < len(data):
        ln = struct.unpack(">I", data[pos:pos + 4])[0]
        typ = data[pos + 4:pos + 8]
        body = data[pos + 8:pos + 8 + ln]
        if typ == b"IHDR":
            w, h, _bd, ct = struct.unpack(">IIBB", body[:10])
        elif typ == b"IDAT":
            idat += body
        pos += 12 + ln
    bpp = {2: 3, 6: 4}.get(ct, 3)
    raw = zlib.decompress(idat)
    stride = w * bpp
    prev = bytearray(stride)
    colours, nonblack = set(), 0
    i = 0
    for _y in range(h):
        f = raw[i]; i += 1
        line = bytearray(raw[i:i + stride]); i += stride
        for x in range(stride):
            a = line[x - bpp] if x >= bpp else 0
            b = prev[x]
            c = prev[x - bpp] if x >= bpp else 0
            if f == 1: line[x] = (line[x] + a) & 255
            elif f == 2: line[x] = (line[x] + b) & 255
            elif f == 3: line[x] = (line[x] + ((a + b) >> 1)) & 255
            elif f == 4:
                p = a + b - c; pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        prev = line
        for x in range(w):
            px = bytes(line[x * bpp:x * bpp + 3])
            colours.add(px)
            if max(px) > 8:
                nonblack += 1
    return {"w": w, "h": h, "colours": len(colours), "nonblack": nonblack}


def lines_with_offsets(raw):
    out, pos = [], 0
    for m in re.finditer(r"[^\r\n]+", raw):
        out.append((m.start(), m.group(0)))
    return out


PROC_RES = [re.compile(r"proc=([A-Za-z0-9_.\-]+)\((\d+)\)"),
            re.compile(r"\[N31-SPJ\] ([A-Za-z0-9_.\-]+)\((\d+)\)"),
            re.compile(r"^([A-Za-z0-9_.\-]+)\[(\d+)(?::[0-9a-f]+)?\]"),
            re.compile(r"PROC-EXIT pid=(\d+) comm=([A-Za-z0-9_.\-]+)")]
CRASH_RE = re.compile(r"crash bt|EXC_BAD_ACCESS|PROC-EXIT pid=\d+ comm=\S+ rv=\S+ sig=[1-9]|Terminating app|UNCAUGHT")


def procs_seen(lines):
    """name -> (first offset, first line) for every process name the kernel or the process itself logged"""
    seen = {}
    for off, l in lines:
        for i, rx in enumerate(PROC_RES[:3]):
            for m in rx.finditer(l):
                name, pid = m.group(1), int(m.group(2))
                if name not in seen:
                    seen[name] = (off, pid, l[:200])
        m = re.search(r"N31-PROCS(.*)", l)
        if m:
            for name in re.findall(r"([A-Za-z][A-Za-z0-9_.\-]+)", m.group(1)):
                seen.setdefault(name, (off, -1, l[:200]))
    return seen


def first(lines, needle, after=0):
    for off, l in lines:
        if off >= after and needle in l:
            return off, l[:240]
    return None


def count(lines, needle):
    return sum(1 for _o, l in lines if needle in l)


def shot_ok(st, logo):
    return st and st["colours"] >= 32 and not (logo and st["md5"].startswith(logo))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--log", required=True)
    ap.add_argument("--events")
    ap.add_argument("--crawl")
    ap.add_argument("--shots-dir")
    ap.add_argument("--logo-md5", default="")
    ap.add_argument("--uptime-min", type=int, default=150)
    ap.add_argument("--function", default="", help="name of the FUNCTIONAL(f) step expected in events/crawl")
    ap.add_argument("--expect-bid", default="",
                    help="bundle id the open-app tap must hit (from `TAPPED ICON bid=`); a different bid fails FUNCTIONAL")
    ap.add_argument("--out", required=True)
    a = ap.parse_args()

    raw = open(a.log, errors="replace", newline="").read()
    L = lines_with_offsets(raw)
    res = {"log": a.log, "log_md5": md5(a.log), "serial_lines": len(L), "states": {}}
    S = res["states"]

    hb = [int(m.group(1)) for m in re.finditer(r"N31-HB t=(\d+)s", raw)]
    res["guest_uptime_s"] = hb[-1] if hb else None

    # BOOT_KERNEL
    ba, init = first(L, "Kernel boot args:"), first(L, "attempting to start init of /sbin/launchd")
    pan = first(L, "panic(")
    S["BOOT_KERNEL"] = {"ok": bool(ba and init and not pan),
                        "evidence": {"boot_args": ba, "init": init, "panic": pan}}

    # BOOT_LAUNCHD
    banner = first(L, "Darwin Bootstrapper Version")
    seen = procs_seen(L)
    kids = {n: v for n, v in seen.items() if v[1] >= 2}
    S["BOOT_LAUNCHD"] = {"ok": bool(S["BOOT_KERNEL"]["ok"] and banner and kids),
                         "evidence": {"banner": banner, "child_processes": len(kids),
                                      "first_child": min(kids.items(), key=lambda kv: kv[1][0])[1][2] if kids else None}}

    # BOOT_SERVICES
    exits = [l[:200] for _o, l in L if "PROC-EXIT" in l]
    need = ["backboardd", "Carousel"]
    have = {n: seen[n][2] for n in need if n in seen}
    died = [e for e in exits if any("comm=%s" % n in e for n in need)]
    S["BOOT_SERVICES"] = {"ok": bool(S["BOOT_LAUNCHD"]["ok"] and len(have) == len(need) and not died),
                          "evidence": {"seen": have, "exits": died[:6], "all_exits": len(exits),
                                       "processes_seen": sorted(seen)}}

    # screenshots
    shots = []
    if a.events and os.path.exists(a.events):
        for ln in open(a.events):
            e = json.loads(ln)
            if e.get("kind") == "shot" and e.get("file") and os.path.exists(e["file"]):
                st = png_stats(e["file"]); st["md5"] = md5(e["file"])
                shots.append(dict(e, **st))
    crawl = []
    if a.crawl and os.path.exists(a.crawl):
        cdir = os.path.dirname(a.crawl)
        for ln in open(a.crawl):
            e = json.loads(ln)
            crawl.append(e)
            if e.get("kind") == "shot":
                p = os.path.join(cdir, e["file"])
                if os.path.exists(p):
                    st = png_stats(p); st["md5"] = md5(p)
                    shots.append(dict(e, file=p, **st))
    if a.shots_dir and os.path.isdir(a.shots_dir):
        known = {s["file"] for s in shots}
        for f in sorted(os.listdir(a.shots_dir)):
            p = os.path.join(a.shots_dir, f)
            if f.endswith(".png") and p not in known:
                st = png_stats(p); st["md5"] = md5(p)
                shots.append({"kind": "shot", "file": p, "label": f, **st})
    res["shots"] = [{k: s.get(k) for k in ("file", "label", "t", "md5", "colours", "nonblack", "app", "vc", "log_off")}
                    for s in shots]

    # UI_READY
    mvc, pick = first(L, "mvc viewDidAppear"), count(L, "NONBLACK-PICK")
    good = [s for s in shots if shot_ok(s, a.logo_md5)]
    window_ok = (res["guest_uptime_s"] or 0) >= a.uptime_min or bool(good)
    S["UI_READY"] = {"ok": bool(S["BOOT_SERVICES"]["ok"] and mvc and pick and good),
                     "judged": window_ok,
                     "evidence": {"mvc_viewDidAppear": mvc, "NONBLACK-PICK": pick,
                                  "first_good_shot": {k: good[0].get(k) for k in ("file", "md5", "colours")} if good else None}}

    # INTERACTIVE
    inter = {"ok": False, "evidence": {}}
    if crawl:
        app_shots = [s for s in shots if s.get("app") and s.get("app") != "com.apple.Carousel"]
        hc = [s for s in shots if s.get("label") == "honeycomb"]
        if app_shots and hc:
            s0, s1 = hc[0], app_shots[0]
            inter["ok"] = bool(S["UI_READY"]["ok"] and s1["md5"] != s0["md5"] and s1["colours"] >= 32)
            inter["evidence"] = {"before": {"file": s0["file"], "md5": s0["md5"]},
                                 "after": {"file": s1["file"], "md5": s1["md5"], "app": s1["app"], "vc": s1.get("vc"),
                                           "colours": s1["colours"]}}
        inter["evidence"]["crawl_events"] = [{k: e.get(k) for k in ("kind", "app", "label", "t")}
                                             for e in crawl if e.get("kind") in ("noicon", "launchfail", "lost", "logo")]
    elif a.events and os.path.exists(a.events):
        ev = [json.loads(x) for x in open(a.events)]
        inj = [e for e in ev if e.get("kind") == "inject" and e.get("role") == "open-app"]
        if inj:
            T = inj[0]["log_off"]
            before = [s for s in shots if (s.get("log_off") or 0) <= T]
            after = [s for s in shots if (s.get("log_off") or 0) > T]
            new = {n: v for n, v in seen.items() if v[0] > T and v[1] >= 2}
            act = first(L, "tap activate ok=0x00000001", after=T)
            changed = [s for s in after if before and s["md5"] != before[-1]["md5"] and s["colours"] >= 32]
            inter["ok"] = bool(S["UI_READY"]["ok"] and (new or act) and changed)
            inter["evidence"] = {"inject": inj[0], "new_processes_after_T": {n: v[2] for n, v in new.items()},
                                 "tap_activate_after_T": act,
                                 "tapped_icon_after_T": first(L, "TAPPED ICON", after=T),
                                 "before": {k: before[-1].get(k) for k in ("file", "md5")} if before else None,
                                 "after_changed": [{k: s.get(k) for k in ("file", "md5", "colours")} for s in changed[:3]]}
    S["INTERACTIVE"] = inter

    # FUNCTIONAL(f)
    fn = {"name": a.function, "ok": False, "evidence": {}}
    crashes = [l[:200] for _o, l in L if CRASH_RE.search(l)]
    if crawl and a.function:
        tgt = [s for s in shots if s.get("label") == a.function]
        parent = [s for s in shots if s.get("label") == a.function.rsplit("-", 1)[0] + "-root"]
        if tgt:
            t1 = tgt[0]
            fn["ok"] = bool(S["INTERACTIVE"]["ok"] and t1["colours"] >= 32 and
                            (not parent or parent[0]["md5"] != t1["md5"]) and not crashes)
            fn["evidence"] = {"page": {"file": t1["file"], "md5": t1["md5"], "colours": t1["colours"]},
                              "parent": {"file": parent[0]["file"], "md5": parent[0]["md5"]} if parent else None}
    elif a.events and a.function and os.path.exists(a.events):
        ev = [json.loads(x) for x in open(a.events)]
        steps = [e for e in ev if e.get("kind") == "inject" and e.get("role") == "function"]
        if steps:
            T = steps[-1]["log_off"]
            before = [s for s in shots if (s.get("log_off") or 0) <= T]
            after = [s for s in shots if (s.get("log_off") or 0) > T]
            changed = [s for s in after if before and s["md5"] != before[-1]["md5"] and s["colours"] >= 32]
            # which App did the open-app tap actually hit? a changed screenshot alone cannot tell
            tapped = (S["INTERACTIVE"].get("evidence") or {}).get("tapped_icon_after_T")
            bid = re.search(r"bid=(\S+)", tapped[1]).group(1) if tapped and "bid=" in tapped[1] else None
            bid_ok = (not a.expect_bid) or bid == a.expect_bid
            fn["ok"] = bool(S["INTERACTIVE"]["ok"] and changed and not crashes and bid_ok)
            fn["evidence"] = {"last_step": steps[-1], "after_changed": [{k: s.get(k) for k in ("file", "md5", "colours")} for s in changed[:3]],
                              "expected_bid": a.expect_bid or None, "tapped_bid": bid}
            if not bid_ok:
                fn["evidence"]["why_not"] = f"open-app tap hit {bid}, expected {a.expect_bid}"
    fn["evidence"]["crash_lines"] = crashes[:8]
    fn["evidence"]["crash_count"] = len(crashes)
    S["FUNCTIONAL"] = fn

    order = ["BOOT_KERNEL", "BOOT_LAUNCHD", "BOOT_SERVICES", "UI_READY", "INTERACTIVE", "FUNCTIONAL"]
    reached = None
    for k in order:
        if S[k]["ok"]:
            reached = k
        else:
            break
    res["reached"] = reached
    json.dump(res, open(a.out, "w"), indent=1, ensure_ascii=False)
    print("reached:", reached)
    for k in order:
        print("  %-14s %s" % (k, "PASS" if S[k]["ok"] else "no"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
