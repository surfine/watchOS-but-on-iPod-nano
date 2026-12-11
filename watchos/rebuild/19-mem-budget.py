#!/usr/bin/env python3
"""Memory budget and stall classification for one N31 boot (MEMORY-PLAN P0).

    python3 rebuild/19-mem-budget.py <tag> [<tag> ...]    # reads run/logs/<tag>.serial.log
    python3 rebuild/19-mem-budget.py --table <tag>         # also print the 10 s table

Every boot is put in exactly one class:
  ok            the face was made ([MF] ready m2-selected) and the guest kept running
  thrash        refaults >= 300/s for >= 30 s, or the pager stayed at its 12,286-entry cap
  spin          CPU idle 0 % for >= 60 s, with low page faults (a user process busy-loops)
  idle-stall    CPU idle >= 95 % for >= 60 s before the face was made (something waits forever)
  carousel-sigN Carousel died with signal N before the face was made
  incomplete    none of the above, and the face was not made
Thresholds are the ones named in MEMORY-PLAN.md; they are meant to be revised with data.
"""
import os, re, sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
ZCAP = 12286

HB = re.compile(r"\[N31-HB t=(\d+)s\] free=(\d+) act=(\d+) inact=(\d+) wire=(\d+) thr=\d+ "
                r"z=(\d+)/(\d+)\((\d+)e,0=(\d+),po=(\d+),pi=(\d+)\) proc=(\S+)")
PROF = re.compile(r"\[N31-PROF\] cpu=\d+MHz idle:(\d+)% usr:(\d+)% krn:(\d+)% \| flt=(\d+).*top=(\S+?):(\d+)%")
PROCS = re.compile(r"N31-PROCS\(t=(\d+)s\): (.*)")
MP = re.compile(r"\[N31-MP\] level (\w+) -> (\w+) used=(\d+)% stored=(\d+) slabs=(\d+) refault/s=(\d+) knotes=(\d+)")
MPATT = re.compile(r"\[N31-MP\] attach #(\d+) pid=(-?\d+) comm=(\S+) sfflags=(\S+)")
MSC = re.compile(r"\[N31-MSC\] #\d+ caller=(\S+)\((\d+)\) cmd=(\d+) pid=(-?\d+) flags=(\S+) buf=\S+ size=(\d+) prio=(-?\d+)")
READY = re.compile(r"\[MF\] ready (\S+)")
JS = re.compile(r"\[N31-JS\] kill #\d+ pid=(\d+) (\S+) band=(-?\d+) resident=(\d+)K")
SPJ = re.compile(r"\[N31-SPJ\] (\S+)\((\d+)\) jetsam_flags=(\S+) band=(-?\d+) limit=(-?\d+)MB")
EXIT = re.compile(r"PROC-EXIT pid=(\d+) ppid=\d+ comm=(\S+) rv=(\S+) sig=(\d+)")


def analyse(tag):
    path = os.path.join(ROOT, "run", "logs", f"{tag}.serial.log")
    hb, prof, procs, mp, att, msc, ready, exits, js, spj = [], [], [], [], [], [], [], [], [], []
    with open(path, "rb") as f:
        for raw in f:
            line = raw.decode("utf-8", "replace").replace("\r", "")
            if (m := HB.search(line)):
                t, free, act, inact, wire, zs, zsl, ze, z0, po, pi, proc = m.groups()
                hb.append(dict(t=int(t), free=int(free), act=int(act), inact=int(inact), wire=int(wire),
                               z=int(zs), slabs=int(zsl), ext=int(ze), po=int(po), pi=int(pi), proc=proc))
            elif (m := PROF.search(line)):
                prof.append(dict(idle=int(m[1]), usr=int(m[2]), krn=int(m[3]), flt=int(m[4]), top=m[5], toppct=int(m[6])))
            elif (m := PROCS.search(line)):
                procs.append((int(m[1]), m[2].strip()))
            elif (m := MP.search(line)):
                mp.append((hb[-1]["t"] if hb else 0,) + m.groups())
            elif (m := MPATT.search(line)):
                att.append(m.groups())
            elif (m := MSC.search(line)):
                msc.append(m.groups())
            elif (m := READY.search(line)):
                ready.append((hb[-1]["t"] if hb else 0, m[1]))
            elif (m := JS.search(line)):
                js.append((hb[-1]["t"] if hb else 0,) + m.groups())
            elif (m := SPJ.search(line)):
                spj.append(m.groups())
            elif (m := EXIT.search(line)):
                exits.append((hb[-1]["t"] if hb else 0,) + m.groups())
    if not hb:
        return dict(tag=tag, cls="no-heartbeat")

    # refault rate per heartbeat interval (pages/s)
    for a, b in zip(hb, hb[1:]):
        dt = max(1, b["t"] - a["t"])
        b["pi_s"] = (b["pi"] - a["pi"]) / dt
        b["po_s"] = (b["po"] - a["po"]) / dt
    hb[0]["pi_s"] = hb[0]["po_s"] = 0.0

    made = any(s == "m2-selected" for _, s in ready)
    made_t = next((t for t, s in ready if s == "m2-selected"), None)
    period = hb[1]["t"] - hb[0]["t"] if len(hb) > 1 else 10

    def longest(pred, rows):
        best = cur = 0
        for r in rows:
            cur = cur + 1 if pred(r) else 0
            best = max(best, cur)
        return best

    thrash_s = longest(lambda r: r["pi_s"] >= 300, hb) * period
    at_cap = longest(lambda r: r["z"] >= ZCAP - 64, hb) * period
    # One PROF line per heartbeat period (10 s); before the face only, for the stall classes.
    pre = prof[: (made_t // period) if made_t else len(prof)]
    spin_s = longest(lambda r: r["idle"] == 0 and r["flt"] < 2000, pre) * period
    idle_s = longest(lambda r: r["idle"] >= 95, pre) * period
    carousel_abort = [e for e in exits if e[2] == "Carousel" and e[4] != "0"]
    log_end = hb[-1]["t"]

    if carousel_abort and not made:
        cls = f"carousel-sig{carousel_abort[0][4]}"
    elif made and thrash_s < 30 and at_cap == 0:
        cls = "ok"
    elif thrash_s >= 30 or at_cap >= 30:
        cls = "thrash"
    elif spin_s >= 60:
        cls = "spin"
    elif idle_s >= 60 and not made:
        cls = "idle-stall"
    elif made:
        cls = "ok-with-pressure"
    else:
        cls = "incomplete"

    peak = max(hb, key=lambda r: r["z"])
    return dict(tag=tag, cls=cls, made_t=made_t, log_end=log_end,
                peak_z=peak["z"], peak_z_t=peak["t"], peak_slabs=max(r["slabs"] for r in hb),
                peak_wire=max(r["wire"] for r in hb), min_free=min(r["free"] for r in hb),
                max_pi_s=max(r["pi_s"] for r in hb), thrash_s=thrash_s, spin_s=spin_s, idle_s=idle_s,
                mp=mp, att=att, msc=msc, js=js, spj=spj, exits=exits, procs=procs, hb=hb)


def kb(pages):
    return f"{pages * 4 / 1024:.1f}MB"


def main():
    args = sys.argv[1:]
    table = "--table" in args
    tags = [a for a in args if not a.startswith("--")]
    if not tags:
        print(__doc__)
        return 2
    print(f"{'tag':10} {'class':16} {'face@':>6} {'end':>5} {'peak z':>14} {'slabs':>8} {'wire':>8} "
          f"{'minfree':>7} {'max refault/s':>13} {'MP changes':>10} {'MP attach':>9} {'kills':>5}")
    for tag in tags:
        r = analyse(tag)
        if "hb" not in r:
            print(f"{tag:10} {r['cls']}")
            continue
        print(f"{tag:10} {r['cls']:16} {str(r['made_t'] or '-'):>6} {r['log_end']:>5} "
              f"{r['peak_z']:>6}@{r['peak_z_t']:<4}s {kb(r['peak_slabs']):>8} {kb(r['peak_wire']):>8} "
              f"{r['min_free']:>7} {r['max_pi_s']:>13.0f} {len(r['mp']):>10} {len(r['att']):>9} {len(r['js']):>5}")
        if table:
            print("   t   free    act  inact   wire      z  slabs  po/s  pi/s  proc")
            for h in r["hb"]:
                print(f"{h['t']:4} {h['free']:6} {h['act']:6} {h['inact']:6} {h['wire']:6} {h['z']:6} "
                      f"{h['slabs']:6} {h['po_s']:5.0f} {h['pi_s']:5.0f}  {h['proc']}")
            for m in r["mp"]:
                print(f"   MP t~{m[0]}s {m[1]}->{m[2]} used={m[3]}% stored={m[4]} refault/s={m[6]} knotes={m[7]}")
            if r["att"]:
                comms = {}
                for _, pid, comm, sf in r["att"]:
                    comms[comm] = comms.get(comm, 0) + 1
                print("   MP attach by process:", ", ".join(f"{c}x{n}" for c, n in sorted(comms.items())))
            if r["msc"]:
                cmds = {}
                for caller, cpid, cmd, pid, flags, size, prio in r["msc"]:
                    cmds[cmd] = cmds.get(cmd, 0) + 1
                print("   memorystatus_control cmds:", ", ".join(f"cmd{c}x{n}" for c, n in sorted(cmds.items(), key=lambda x: int(x[0]))))
            for k in r["js"]:
                print(f"   JETSAM t~{k[0]}s kill pid={k[1]} {k[2]} band={k[3]} resident={k[4]}K")
            if r["spj"]:
                print("   spawn bands:", ", ".join(f"{c}={b}" + (f"/{l}MB" if int(l) > 0 else "") for c, _, f, b, l in r["spj"]))
            for e in r["exits"]:
                if e[2] not in ("xpcproxy",):
                    print(f"   exit t~{e[0]}s pid={e[1]} {e[2]} rv={e[3]} sig={e[4]}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
