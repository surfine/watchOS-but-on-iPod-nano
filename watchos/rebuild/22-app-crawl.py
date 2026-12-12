#!/usr/bin/env python3
"""Walk every reachable screen of every kept watch app, screenshot each one, record a video.

    NGLR_DRIVER=22-app-crawl.py NGLR_NOBTN=1 bash rebuild/18-nglr-run.sh <tag> "nglr img2x uidump" <secs>

Needs the uidump flag: each injected process prints "[UID:<pid>] screen/e/scroll/end" blocks
describing the tappable elements of its key window (ng_route.c, install_uidump).

What it does:
  * boots like 17-nglr-boot.py (run/run-emu-ctl.sh owns the qemu PID; no global pkill);
  * records the screen at ~4 fps into run/frames/<tag> and encodes run/videos/<tag>-full.mp4 at the end
    (the PNG frames are deleted after a good encode: the Mac disk is small);
  * presses the crown to reach the honeycomb, taps each app icon in turn, and inside each app walks
    the element tree depth-first (tap, wait for a new stable screen, screenshot, go back);
  * long-presses each new screen once (the Force Touch stand-in) to reach menus;
  * never taps an element whose label looks destructive (reset, erase, unpair, delete, ...);
  * on a crash (EXC_BAD_ACCESS / "crash bt" in the log) it saves the last screens, notes the step,
    and goes on with the next app: every crash is a finding for FAILURES.md, not a stop.
Output: run/crawl/<tag>/NNN-<app>-<path>.png, run/crawl/<tag>/crawl.jsonl (one line per step).
"""
import argparse
import importlib.util
import json
import os
import re
import shutil
import subprocess
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
spec = importlib.util.spec_from_file_location("nglr_boot", os.path.join(HERE, "17-nglr-boot.py"))
boot = importlib.util.module_from_spec(spec)
spec.loader.exec_module(boot)

APPS = [  # (bundle id, accessibility label as the honeycomb shows it; matched case-insensitively)
    ("com.apple.NanoSettings", "Settings"),
    ("com.apple.NanoStopwatch", "Stopwatch"),
    ("com.apple.private.NanoTimer", "Timer"),
    ("com.apple.NanoAlarm", "Alarm"),
    ("com.apple.NanoWorldClock", "World Clock"),
    ("com.apple.NanoCalendar", "Calendar"),
    ("com.apple.NanoMusic", "Music"),
    ("com.apple.NanoPhotos", "Photos"),
    ("com.apple.ActivityMonitorApp", "Activity"),
]
# D-013: switches are flipped once and flipped back; these stay untouched
DANGER = re.compile(r"reset|erase|unpair|delete|remove|restart|power off|shut ?down|sign out|clear|passcode", re.I)
UID_RE = re.compile(r"\[UID:(\d+)\] (screen|e|scroll|end)\b(.*)")
HEX_RE = re.compile(r"\[NGLR\] hexpack: at (\S+) (-?\d+) (-?\d+)")
CRASH_RE = re.compile(r"N31 user crash bt|EXC_BAD_ACCESS|EXC_CRASH")


class Emu:
    def __init__(self, tag, ctl, log):
        self.hexpos = {}   # bundle id -> axial hex (q, r), from the hexpack log (clock at 0, 0)
        self.tag, self.ctl, self.log = tag, ctl, log
        self.pos = 0
        self.screens = {}      # pid -> latest complete screen dict
        self.cur = {}          # pid -> screen being parsed
        self.seq = 0           # bumps on every complete screen from any pid
        self.crashes = []
        self.buf = ""

    def poll(self):
        if not os.path.exists(self.log):
            return
        with open(self.log, "rb") as fh:
            fh.seek(self.pos)
            data = fh.read()
        self.pos += len(data)
        self.buf += data.decode("latin1").replace("\r", "")
        *lines, self.buf = self.buf.split("\n")
        for line in lines:
            hm = HEX_RE.search(line)
            if hm:
                self.hexpos[hm.group(1)] = (int(hm.group(2)), int(hm.group(3)))
            if CRASH_RE.search(line):
                self.crashes.append(line.strip()[:240])
            m = UID_RE.search(line)
            if not m:
                continue
            pid, kind, rest = int(m.group(1)), m.group(2), m.group(3).strip()
            if kind == "screen":
                kv = dict(x.split("=", 1) for x in rest.split()[1:] if "=" in x)
                self.cur[pid] = {"pid": pid, "app": kv.get("app"), "vc": kv.get("vc"), "els": [], "scroll": []}
            elif kind == "e" and pid in self.cur:
                head, _, text = rest.partition(" |")
                f = head.split()
                if len(f) >= 6 and all(v.lstrip("-").isdigit() for v in f[1:5]):   # c9: kernel output can land mid-line
                    self.cur[pid]["els"].append({"x": int(f[1]), "y": int(f[2]), "w": int(f[3]), "h": int(f[4]),
                                                 "cls": f[5], "text": text.strip()})
            elif kind == "scroll" and pid in self.cur:
                f = rest.split()
                self.cur[pid]["scroll"].append({"x": int(f[0]), "y": int(f[1]), "w": int(f[2]), "h": int(f[3]),
                                                "content": int(f[5]), "offset": int(f[7])})
            elif kind == "end" and pid in self.cur:
                self.screens[pid] = self.cur.pop(pid)
                self.screens[pid]["t"] = time.time()
                self.seq += 1

    def send(self, *lines):
        with open(self.ctl, "a") as fh:
            fh.write("".join(l + "\n" for l in lines))

    def tap(self, x, y, ms=120):
        self.send("TCH %d %d 1" % (x, y)); time.sleep(ms / 1000.0); self.send("TCH %d %d 0" % (x, y))

    def hold(self, x, y, ms=1300):
        self.tap(x, y, ms)

    def swipe(self, x1, y1, x2, y2, ms=400, steps=8):
        self.send("TCH %d %d 1" % (x1, y1))
        for i in range(1, steps + 1):
            time.sleep(ms / 1000.0 / steps)
            self.send("TCH %d %d 1" % (x1 + (x2 - x1) * i // steps, y1 + (y2 - y1) * i // steps))
        self.send("TCH %d %d 0" % (x2, y2))

    def crown(self):
        self.send("BTN 0x40 1"); time.sleep(0.15); self.send("BTN 0x40 0")

    def front(self, app=None):
        """the most recent complete screen (of app, if given)"""
        cand = [s for s in self.screens.values() if app is None or s["app"] == app]
        return max(cand, key=lambda s: s["t"]) if cand else None

    def wait_screen(self, app=None, after=0.0, timeout=25.0, settle=1.6):
        """wait for a screen dumped after `after` and then quiet for `settle` s"""
        end = time.time() + timeout
        while time.time() < end:
            self.poll()
            s = self.front(app)
            if s and s["t"] > after and time.time() - s["t"] >= settle:
                return s
            time.sleep(0.25)
        self.poll()
        s = self.front(app)
        return s if s and s["t"] > after else None


def sig(s):
    return (s["app"], s["vc"], tuple(sorted((e["cls"], e["text"]) for e in s["els"])))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--tag", required=True)
    ap.add_argument("--image", required=True)
    ap.add_argument("--bundle", default=os.path.join(ROOT, "run", "xnu_w221_all.bin"))
    ap.add_argument("--seconds", type=int, default=2400)
    ap.add_argument("--hold", default="")      # accepted for 18-nglr-run.sh compatibility; unused
    ap.add_argument("--out", default="")
    ap.add_argument("--apps", default=os.environ.get("CRAWL_APPS", ""))
    ap.add_argument("--depth", type=int, default=int(os.environ.get("CRAWL_DEPTH", "3")))
    ap.add_argument("--fps", type=float, default=float(os.environ.get("CRAWL_FPS", "4")))
    # CRAWL_ROUTE="Bluetooth,nano7": at depth i only tap elements whose label matches the i-th
    # regex (case-insensitive); deeper levels tap everything as usual
    ap.add_argument("--route", default=os.environ.get("CRAWL_ROUTE", ""))
    args = ap.parse_args()

    out = os.path.join(ROOT, "run", "crawl", args.tag)
    frames = os.path.join(ROOT, "run", "frames", args.tag)
    for d in (out, frames):
        shutil.rmtree(d, ignore_errors=True); os.makedirs(d)
    ctl = os.path.join(ROOT, "run", "logs", args.tag + ".ctl")
    log = os.path.join(ROOT, "run", "logs", args.tag + ".serial.log")
    for p in (ctl, log):
        if os.path.exists(p):
            os.remove(p)
    open(ctl, "w").write("")
    env = dict(os.environ, KEEP_IMG="1")
    env.setdefault("NANO7_POWER", "battery")
    if "NANO7_GRAVITY_FILE" not in env:
        env.setdefault("NANO7_GRAVITY", "0,-1,0")
    proc = subprocess.Popen([os.path.join(ROOT, "run", "run-emu-ctl.sh"), args.tag, args.bundle, args.image,
                             "%d:quit" % (args.seconds - 5)], cwd=ROOT, env=env)
    t0 = time.time()
    emu = Emu(args.tag, ctl, log)
    journal = open(os.path.join(out, "crawl.jsonl"), "w")
    nshot = [0]

    # --- recorder: QMP screendumps at a steady rate; one connection per frame (qmp.py) ---
    stop = threading.Event()

    def recorder():
        n = 0
        while not stop.is_set() and proc.poll() is None:
            t = time.time()
            if os.path.exists(os.path.join(ROOT, "run", "logs", args.tag + ".qmp")):
                n += 1
                boot.screendump(args.tag, os.path.join(frames, "f_%06d.png" % n))
            time.sleep(max(0.0, 1.0 / args.fps - (time.time() - t)))
    rec = threading.Thread(target=recorder, daemon=True)
    rec.start()

    def note(kind, **kw):
        kw.update(kind=kind, t=round(time.time() - t0, 1))
        journal.write(json.dumps(kw, ensure_ascii=False) + "\n"); journal.flush()
        print("%5.0fs %s %s" % (time.time() - t0, kind, json.dumps(kw, ensure_ascii=False)[:200]), flush=True)

    last_stats = [None]

    def shot(label, screen=None):
        nshot[0] += 1
        name = "%03d-%s.png" % (nshot[0], re.sub(r"[^A-Za-z0-9._-]+", "_", label)[:80])
        path = os.path.join(out, name)
        boot.screendump(args.tag, path)
        st = boot.png_stats(path) if os.path.exists(path) else None
        note("shot", file=name, label=label, vc=screen and screen["vc"], app=screen and screen["app"],
             colours=st and st["colours"], nonblack=st and st["nonblack"])
        last_stats[0] = st
        return name

    def screen_stats():
        p = os.path.join(out, ".probe.png")
        boot.screendump(args.tag, p)
        st = boot.png_stats(p) if os.path.exists(p) else None
        try:
            os.remove(p)
        except OSError:
            pass
        return st or {"colours": 0, "nonblack": 0}

    def crashed_since(n0):
        emu.poll()
        return emu.crashes[n0:]

    # --- boot: wait for the boot logo to go and a stable Carousel screen ---
    # the boot logo goes when its last holder lets go: CSLGlanceManager in most boots,
    # CSLUIMainViewController in others (c1); either one means touches reach the face
    logos = ('logo handle -1 CSLUILogoHandle: "CSLGlanceManager"', 'logo handle -1 CSLUILogoHandle: "CSLUIMainViewController"')
    ok = False
    while time.time() - t0 < 600 and not ok:
        emu.poll()
        raw_tail = open(log, errors="replace").read() if os.path.exists(log) else ""
        ok = any(m in raw_tail for m in logos)
        time.sleep(1)
    note("logo", ok=ok)
    time.sleep(12)
    emu.tap(120, 216)                       # wake / dismiss anything on the face
    time.sleep(2)
    shot("face")

    def is_honeycomb(s):
        return s and s["app"] == "com.apple.Carousel" and sum(1 for e in s["els"] if "IconView" in e["cls"] and e["w"] > 40) >= 5

    def to_honeycomb():
        emu.poll()
        cur = emu.front()
        if is_honeycomb(cur) and time.time() - cur["t"] < 30 and cur is emu.front("com.apple.Carousel"):
            return cur
        # One crown press, then wait for the honeycomb itself: on this emulator the zoom and the
        # stable dump take 20-40 s (c2: the dump came 37 s after the first press), and pressing
        # again meanwhile zooms back to the face.
        for _ in range(3):
            pressed = time.time()
            emu.crown()
            end = pressed + 60
            while time.time() < end:
                emu.poll()
                s = emu.front("com.apple.Carousel")
                if s and s["t"] > pressed and is_honeycomb(s):
                    return s
                if emu.hexpos and time.time() - pressed > 12 and screen_stats()["colours"] > 4000:
                    # the full honeycomb has thousands of colours, a face a few hundred to ~2000
                    time.sleep(3)
                    return {"app": "com.apple.Carousel", "vc": "honeycomb(colours)", "els": [], "scroll": [], "t": time.time()}
                if s and s["t"] > pressed + 25 and not is_honeycomb(s) and time.time() - s["t"] > 10:
                    break                     # settled on something else (the face): press again
                time.sleep(0.5)
        return emu.front("com.apple.Carousel")

    if screen_stats()["nonblack"] < 500:      # asleep (c4): wake it with a tap, as a wrist raise would
        emu.tap(120, 216)
        time.sleep(4)
    hc = to_honeycomb()
    if hc:
        note("honeycomb", icons=[(e["text"], e["x"] + e["w"] // 2, e["y"] + e["h"] // 2)
                                 for e in hc["els"] if "IconView" in e["cls"]])
        time.sleep(6)                          # let the zoom finish before the reference shot
        shot("honeycomb", hc)
        time.sleep(20)
        shot("honeycomb-after20s", hc)         # does the honeycomb ever come to rest? (c5: icons overlap)

    wanted = [a for a in APPS if not args.apps or a[0] in args.apps.split(",") or a[1] in args.apps.split(",")]
    seen = set()

    def back(app, screen):
        """go back one level.  On watchOS 2 the blue title at the top left is the back button
        (c5: an edge swipe from x=3 did not pop General).  Try, in order: a top-left control from
        the dump, the title area, an edge swipe; stop as soon as the screen changes."""
        key = sig(screen)
        tries = []
        btns = [e for e in screen["els"] if e["y"] < 50 and e["x"] < 80 and e["w"] < 120
                and ("Button" in e["cls"] or "Back" in e["text"])]
        if btns:
            b = min(btns, key=lambda e: e["x"])
            tries.append(lambda: emu.tap(b["x"] + b["w"] // 2, b["y"] + b["h"] // 2))
        tries.append(lambda: emu.tap(30, 10))
        tries.append(lambda: emu.swipe(6, 200, 220, 200, ms=350))
        for t in tries:
            before = time.time()
            t()
            r = emu.wait_screen(app, after=before, timeout=18, settle=2.0)
            if r and sig(r) != key:
                return r
        return None

    def explore(app, label, path, depth):
        s = emu.wait_screen(app, after=0, timeout=4, settle=1.0) or emu.front(app)
        if not s:
            return
        # a route step may name a row that appears late (a Bluetooth device found by inquiry):
        # keep re-reading the screen until it shows up or CRAWL_ROUTE_WAIT seconds pass
        route = [r for r in args.route.split(",") if r]
        if depth < len(route) and depth > 0:
            t_end = time.time() + float(os.environ.get("CRAWL_ROUTE_WAIT", "60"))
            while time.time() < t_end and not any(re.search(route[depth], e["text"], re.I) for e in s["els"]):
                s2 = emu.wait_screen(app, after=time.time(), timeout=5, settle=1.0)
                s = s2 or s
            note("route-wait", app=app, path=path, want=route[depth],
                 found=any(re.search(route[depth], e["text"], re.I) for e in s["els"]))
        # at the end of a route, stay CRAWL_ROUTE_DWELL seconds (a pairing takes a while), shooting
        # the screen every 15 s, before exploring it
        if route and len(path) == len(route) and os.environ.get("CRAWL_ROUTE_DWELL"):
            t_end = time.time() + float(os.environ["CRAWL_ROUTE_DWELL"])
            k = 0
            while time.time() < t_end:
                time.sleep(15)
                k += 1
                s = emu.wait_screen(app, after=0, timeout=4, settle=0.5) or s
                shot("%s-%s-dwell%02d" % (label, "-".join(path), k), s)
        key = sig(s)
        if key in seen:
            return
        seen.add(key)
        shot("%s-%s" % (label, "-".join(path) or "root"), s)
        note("screen", app=app, path=path, vc=s["vc"], els=[(e["cls"], e["text"], e["x"], e["y"], e["w"], e["h"])
                                                            for e in s["els"]], scroll=s["scroll"])
        # reveal the rest of a long list: page through it with upward swipes, shot each page
        for sc in s["scroll"]:
            pages = min(6, max(0, (sc["content"] - sc["h"]) // max(1, sc["h"] - 60)))
            for k in range(pages):
                emu.swipe(120, 330, 120, 120, ms=500)
                s2 = emu.wait_screen(app, after=time.time(), timeout=6, settle=1.2)
                shot("%s-%s-page%d" % (label, "-".join(path) or "root", k + 2), s2)
                if s2:
                    for e in s2["els"]:
                        if (e["cls"], e["text"]) not in [(x["cls"], x["text"]) for x in s["els"]]:
                            s["els"].append(e)
            for _ in range(pages):
                emu.swipe(120, 120, 120, 330, ms=300)
            if pages:
                emu.wait_screen(app, after=time.time(), timeout=6, settle=1.0)
        # Force Touch stand-in: long press the middle of the screen once per screen
        n0 = len(emu.crashes)
        before = time.time()
        emu.hold(120, 230)
        m = emu.wait_screen(app, after=before, timeout=5, settle=1.2)
        if m and sig(m) != key:
            shot("%s-%s-longpress" % (label, "-".join(path) or "root"), m)
            note("menu", app=app, path=path, els=[(e["cls"], e["text"]) for e in m["els"]])
            back(app, m)
            emu.wait_screen(app, after=time.time(), timeout=6, settle=1.0)
        if crashed_since(n0):
            note("crash", app=app, path=path + ["longpress"], lines=crashed_since(n0))
            return
        if depth >= args.depth:
            return
        for e in list(s["els"]):
            text = e["text"] or e["cls"]
            if DANGER.search(text):
                note("skip", app=app, path=path, element=text, why="destructive label")
                continue
            route = [r for r in args.route.split(",") if r]
            if depth < len(route) and not re.search(route[depth], text, re.I):
                continue
            if e["y"] < 50 and e["x"] < 80 and e["w"] < 120:
                continue                                     # the back button itself
            cy = e["y"] + e["h"] // 2
            if cy < 0 or cy > 432:
                continue
            n0 = len(emu.crashes)
            before = time.time()
            emu.tap(e["x"] + e["w"] // 2, cy)
            # a push takes 10-15 s on this emulator (c6: General was taken for a toggle at 8 s)
            t = emu.wait_screen(app, after=before, timeout=22, settle=2.0)
            if crashed_since(n0):
                shot("%s-%s-CRASH" % (label, "-".join(path + [text])))
                note("crash", app=app, path=path + [text], lines=crashed_since(n0))
                return
            if not t or sig(t) == key:
                # a toggle or a control that changed nothing structural: shot once, then tap it
                # again to put it back (D-013).  A switch inside a table cell is dumped as the
                # cell (c5: Nightstand Mode stayed off), so do this for every such tap.
                shot("%s-%s" % (label, "-".join(path + [text])), t)
                if True:
                    before = time.time()
                    emu.tap(e["x"] + e["w"] // 2, cy)
                    emu.wait_screen(app, after=before, timeout=8, settle=1.2)
                    note("toggled", app=app, path=path, element=text, restored=True)
                continue
            explore(app, label, path + [text], depth + 1)
            if "Switch" in e["cls"] and t["app"] == app and any(x["cls"] == e["cls"] and abs(x["y"] - e["y"]) < 8 for x in t["els"]):
                # a switch that revealed or hid rows: flip it back where it was (D-013)
                emu.tap(e["x"] + e["w"] // 2, cy)
                note("toggled", app=app, path=path, element=text, restored=True)
            else:
                back(app, t)
            r = emu.wait_screen(app, after=time.time(), timeout=8, settle=1.2)
            if not r or sig(r) != key:
                note("lost", app=app, path=path, after=text)
                return                                       # could not get back: leave this branch

    launched_any = False
    for bid, name in wanted:
        hc = to_honeycomb()
        if launched_any:
            # c12: back from an app, Carousel keeps the honeycomb centred on that app and the
            # lattice no longer starts at the clock.  Crown to the face and back, as on the watch:
            # the honeycomb then opens centred on the clock again.
            emu.crown(); time.sleep(30)
            hc = to_honeycomb()
        launched_any = True
        icons = [e for e in (hc or {"els": []})["els"] if "IconView" in e["cls"] and e["w"] > 40
                 and (e["text"] == bid or name.lower() == e["text"].lower())]
        if not icons and bid in emu.hexpos:
            # The icon views carry no bundle id.  Place the app's hex cell on the lattice fitted to
            # 240x432 (N31_WARPFIT, c9: 73 pt across, 64 pt down, clock at 120,215), then take the
            # nearest icon the uidump saw: the fisheye pulls outer cells inwards, so snap, don't trust.
            q, r = emu.hexpos[bid]
            els = (hc or {"els": []})["els"]
            # c11: after an app returns, Carousel re-centres the honeycomb on that app, so anchor the
            # lattice on where the clock icon is now, not on the screen centre.
            clk = [e for e in els if "IconView" in e["cls"] and e["text"] == "Clock"]
            ox, oy = (clk[0]["x"] + clk[0]["w"] / 2.0, clk[0]["y"] + clk[0]["h"] / 2.0) if clk else (120, 215)
            cx, cy0 = ox + 73 * (q + r / 2.0), oy + 64 * r
            vis = [e for e in els if "IconView" in e["cls"] and e["w"] > 30 and e["text"] != "Clock"
                   and (e["x"] + e["w"] / 2.0 - cx) ** 2 + (e["y"] + e["h"] / 2.0 - cy0) ** 2 < 40 ** 2]
            if vis:
                e = min(vis, key=lambda e: (e["x"] + e["w"] / 2.0 - cx) ** 2 + (e["y"] + e["h"] / 2.0 - cy0) ** 2)
                icons = [dict(e, cls="hexsnap", text=bid)]
            else:
                icons = [{"x": int(cx) - 30, "y": int(cy0) - 30, "w": 60, "h": 60, "cls": "hexpos", "text": bid}]
            note("iconpick", app=bid, hex=[q, r], at=[icons[0]["x"] + icons[0]["w"] // 2, icons[0]["y"] + icons[0]["h"] // 2])
        if not icons:
            note("noicon", app=bid, label=name)
            continue
        ic = icons[0]
        n0 = len(emu.crashes)
        before = time.time()
        emu.tap(ic["x"] + ic["w"] // 2, ic["y"] + ic["h"] // 2)
        s = emu.wait_screen(bid, after=before, timeout=150, settle=2.0)   # c11: Settings needed >60 s with 4 emulators up
        if crashed_since(n0) or not s:
            shot("%s-launch-%s" % (name, "CRASH" if crashed_since(n0) else "noscreen"))
            note("launchfail", app=bid, crash=crashed_since(n0))
            continue
        explore(bid, name.replace(" ", ""), [], 0)
        if time.time() - t0 > args.seconds - 120:
            note("timeout", at=bid)
            break

    to_honeycomb()
    shot("end-honeycomb")
    note("done", shots=nshot[0], crashes=len(emu.crashes))
    stop.set()
    rec.join(timeout=5)
    subprocess.run(["python3", "-I", os.path.join(ROOT, "run", "qmp.py"), args.tag, "quit"], cwd=ROOT, capture_output=True)
    try:
        proc.wait(timeout=90)
    except subprocess.TimeoutExpired:
        kids = subprocess.run(["pgrep", "-P", str(proc.pid)], capture_output=True, text=True).stdout.split()
        for k in kids:
            subprocess.run(["kill", k])
        proc.kill()

    # --- video: frames -> mp4 (real time at the capture rate), then free the disk ---
    vdir = os.path.join(ROOT, "run", "videos"); os.makedirs(vdir, exist_ok=True)
    mp4 = os.path.join(vdir, args.tag + "-full.mp4")
    nfr = len([f for f in os.listdir(frames) if f.endswith(".png")])
    if nfr:
        r = subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-framerate", str(args.fps), "-i",
                            os.path.join(frames, "f_%06d.png"), "-vf", "scale=480:864:flags=neighbor,format=yuv420p",
                            "-c:v", "libx264", "-crf", "20", "-movflags", "+faststart", mp4])
        if r.returncode == 0 and os.path.getsize(mp4) > 10000:
            shutil.rmtree(frames, ignore_errors=True)
            print("== video %s (%d frames, frames deleted)" % (mp4, nfr))
        else:
            print("== video encode FAILED; frames kept in", frames)
    print("== crawl shots: %d, crashes: %d, journal %s" % (nshot[0], len(emu.crashes), os.path.join(out, "crawl.jsonl")))


if __name__ == "__main__":
    main()
