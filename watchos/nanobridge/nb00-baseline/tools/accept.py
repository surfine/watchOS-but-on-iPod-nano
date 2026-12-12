#!/usr/bin/env python3
"""Acceptance for the closed-loop scenarios: boot one scenario again and again (one qemu of ours at a time,
drive.py waits while 4 or more qemu run) until it has passed --need times in a row, or --max boots are used.

    python3 -B tools/accept.py <2.2.2|2.1> <scenario> [--need 3] [--max 6] [--prefix nb00a]

Writes runs/accept-<os>-<scenario>.json: per boot the tag, state, error, screenshot md5s, drift and host load.
"""
import argparse
import json
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
BASE = os.path.dirname(HERE)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("os", choices=["2.2.2", "2.1"])
    ap.add_argument("scenario")
    ap.add_argument("--need", type=int, default=3)
    ap.add_argument("--max", type=int, default=6)
    ap.add_argument("--prefix", default="nb00a")
    a = ap.parse_args()
    ver = "21" if a.os == "2.1" else "222"
    out = os.path.join(BASE, "runs", "accept-%s-%s.json" % (ver, a.scenario))
    rows = json.load(open(out))["boots"] if os.path.exists(out) else []
    streak = 0
    for r in rows:
        streak = streak + 1 if r["ok"] else 0
    n = len(rows)
    while streak < a.need and n < a.max:
        n += 1
        tag = "%s%s%s%d" % (a.prefix, ver, a.scenario[:2], n)
        t = time.time()
        p = subprocess.run([sys.executable, "-B", os.path.join(HERE, "drive.py"), tag, a.scenario, "--os", a.os],
                           capture_output=True, text=True)
        open(os.path.join(BASE, "runs", tag + ".accept.log"), "w").write(p.stdout[-20000:] + p.stderr[-5000:])
        mf = os.path.join(BASE, "runs", tag, tag + ".milestones.json")
        res = json.load(open(mf)) if os.path.exists(mf) else {"ok": False, "error": "no milestones", "milestones": []}
        shots = {}
        for ev in open(os.path.join(BASE, "runs", tag, tag + ".events.jsonl")) if os.path.exists(
                os.path.join(BASE, "runs", tag, tag + ".events.jsonl")) else []:
            e = json.loads(ev)
            if e.get("kind") == "shot" and e.get("ok"):
                shots[e["name"]] = e["md5"]
        row = {"tag": tag, "ok": bool(res.get("ok")), "state": res.get("state"), "error": res.get("error"),
               "wall_s": int(time.time() - t), "waited_for_qemu_s": res.get("waited_for_qemu_s"),
               "shots": shots, "drift": res.get("drift"),
               "qemu_max": max([l["qemu"] for l in res.get("host_load", [])] or [0]),
               "load1_max": max([l["load1"] for l in res.get("host_load", [])] or [0]),
               "milestones": {m["name"]: [m["t"], m.get("guest")] for m in res.get("milestones", [])}}
        rows.append(row)
        streak = streak + 1 if row["ok"] else 0
        json.dump({"os": a.os, "scenario": a.scenario, "need": a.need, "streak": streak, "boots": rows},
                  open(out, "w"), indent=1)
        print("== %s ok=%s state=%s err=%s streak=%d qemu_max=%s" % (tag, row["ok"], row["state"], row["error"],
                                                                   streak, row["qemu_max"]), flush=True)
    print("== %s %s: %s (%d in a row, %d boots)" % (a.os, a.scenario, "PASS" if streak >= a.need else "FAIL",
                                                     streak, len(rows)), flush=True)
    return 0 if streak >= a.need else 1


if __name__ == "__main__":
    sys.exit(main())
