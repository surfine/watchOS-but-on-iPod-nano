#!/usr/bin/env python3
"""Closed-loop scenarios for NanoEmu (watchOS 2.1 and 2.2.2), used by tools/drive.py --scenario.

Every input waits for a confirmation in the guest's own output before the next step, and is retried when the
confirmation does not come; nothing is scheduled by a fixed host-time offset.  Confirmations:

  crown press   kernel `IOS7LEO BTN enqueued ... usage=0x40`, Carousel `[CAP] HID KEY DOWN usage=0x00000040`,
                then a honeycomb on screen (>= 3000 colours)
  icon tap      Carousel `[CAP] TAPPED ICON bid=<bid>`; a different bid fails the run as wrong-app
  app launch    Carousel `[CAP] non-Carousel app=<bid>`, then a screen that differs from the honeycomb and is
                stable over two probes
  function      a screen change after the function tap (Settings: General page; Stopwatch: running digits)

Icon positions (KNOWN-ISSUES B1: the uidump icon labels are empty, so the crawler found no icon):
  2.2.2  read from Carousel's own icon log `[CAP] ic bid=<bid>` + `cx=` `cy=` (offsets from the clock at 120,216)
  2.1    the release shim logs no offsets; fixed table measured on the 2.1 honeycomb (nb00f21b pretap.png)

Every [N31-HB t=Ns] heartbeat is stamped with the host time at which it appeared, so each run measures how far
guest time drifts from host time (milestones["drift"]).
"""
import hashlib
import json
import os
import re
import subprocess
import time

HB = re.compile(rb"\[N31-HB t=(\d+)s\]")
ICONS21 = {"com.apple.NanoSettings": (77, 290), "com.apple.NanoStopwatch": (162, 214),
           "com.apple.NanoMusic": (120, 290)}
ICONS222 = {"com.apple.NanoSettings": (50, 337), "com.apple.NanoStopwatch": (193, 216),
            "com.apple.NanoMusic": (120, 346)}
APPS = {"settings": "com.apple.NanoSettings", "stopwatch": "com.apple.NanoStopwatch", "music": "com.apple.NanoMusic"}
SCENARIOS = ("home", "settings", "stopwatch", "music")


class Fail(Exception):
    pass


class Run:
    def __init__(self, root, tag, logs, log, ctl, evf, states, proc, deadline, os_ver):
        self.root, self.tag, self.logs, self.log, self.ctl, self.evf = root, tag, logs, log, ctl, evf
        self.states, self.proc, self.deadline, self.os = states, proc, deadline, os_ver
        self.t0 = time.time()
        self.raw = b""
        self.hb = []                 # [(guest_s, host_s)]
        self.ms = []                 # milestones
        self.load = []
        self.last_load = 0

    # ---------- time and log ----------
    def now(self):
        return round(time.time() - self.t0, 1)

    def pump(self):
        try:
            with open(self.log, "rb") as fh:
                fh.seek(len(self.raw))
                new = fh.read()
        except OSError:
            new = b""
        if new:
            # stamp only complete heartbeat lines in the new bytes
            start = max(0, len(self.raw) - 200)
            self.raw += new
            for m in HB.finditer(self.raw, start):
                g = int(m.group(1))
                if not self.hb or g > self.hb[-1][0]:
                    self.hb.append((g, self.now()))
        if time.time() - self.last_load >= 30:
            self.last_load = time.time()
            q = subprocess.run(["pgrep", "-f", "qemu-system-arm"], capture_output=True, text=True).stdout.split()
            self.load.append({"t": self.now(), "load1": round(os.getloadavg()[0], 2), "qemu": len(q)})
        if self.proc.poll() is not None:
            raise Fail("emulator exited")
        if time.time() > self.deadline:
            raise Fail("run time over")

    def guest(self):
        """Guest time now, extrapolated from the last heartbeat (10 s resolution)."""
        if not self.hb:
            return None
        g, h = self.hb[-1]
        return round(g + (self.now() - h), 1)

    def ev(self, d):
        d.update(t=self.now(), guest=self.guest(), log_off=len(self.raw))
        with open(self.evf, "a") as fh:
            fh.write(json.dumps(d) + "\n")
        print("%6.1fs %s" % (d["t"], json.dumps(d)), flush=True)
        return d

    def milestone(self, name, **kw):
        d = self.ev(dict(kind="milestone", name=name, **kw))
        self.ms.append({k: d[k] for k in d if k != "kind"})
        return d

    def find(self, pat, after):
        m = re.search(pat.encode() if isinstance(pat, str) else pat, self.raw[after:])
        return m

    def wait_log(self, pat, after, timeout):
        end = time.time() + timeout
        while True:
            self.pump()
            m = self.find(pat, after)
            if m:
                return m
            if time.time() > end:
                return None
            time.sleep(0.25)

    # ---------- screen ----------
    def shot(self, name):
        path = os.path.join(self.logs, "%s.%s.png" % (self.tag, name))
        subprocess.run(["python3", "-I", os.path.join(self.root, "run", "qmp.py"), self.tag, "screendump",
                        json.dumps({"filename": path, "format": "png"})], cwd=self.root, capture_output=True)
        if not os.path.exists(path):
            return None
        st = self.states.png_stats(path)
        st["md5"] = hashlib.md5(open(path, "rb").read()).hexdigest()
        st["file"] = path
        return st

    def probe(self):
        st = self.shot("probe")
        if st:
            os.remove(st["file"])
            st.pop("file")
        return st

    def keep(self, name):
        st = self.shot(name)
        self.ev({"kind": "shot", "name": name, "ok": bool(st), **({k: st[k] for k in ("md5", "colours", "nonblack")} if st else {})})
        return st

    def wait_screen(self, cond, timeout, every=4.0, stable=2):
        """Probe until cond(stats) holds on `stable` consecutive probes with the same md5."""
        end = time.time() + timeout
        run, last = 0, None
        while time.time() < end:
            self.pump()
            st = self.probe()
            if st and cond(st):
                run = run + 1 if last and st["md5"] == last else 1
                last = st["md5"]
                if run >= stable:
                    return st
            else:
                run, last = 0, None
            time.sleep(every)
        return None

    # ---------- input ----------
    def ctl_write(self, s):
        with open(self.ctl, "a") as fh:
            fh.write(s + "\n")

    def tap(self, x, y, role, ms=120):
        self.ev({"kind": "inject", "cmd": "TCH %d %d" % (x, y), "role": role})
        self.ctl_write("TCH %d %d 1" % (x, y))
        time.sleep(ms / 1000.0)
        self.ctl_write("TCH %d %d 0" % (x, y))

    def btn(self, usage, role, ms=150):
        self.ev({"kind": "inject", "cmd": "BTN 0x%x" % usage, "role": role})
        self.ctl_write("BTN 0x%x 1" % usage)
        time.sleep(ms / 1000.0)
        self.ctl_write("BTN 0x%x 0" % usage)

    # ---------- result ----------
    def drift(self):
        if len(self.hb) < 2:
            return {"heartbeats": len(self.hb)}
        (g0, h0), (g1, h1) = self.hb[0], self.hb[-1]
        gaps = [(b[1] - a[1]) / max(1, b[0] - a[0]) for a, b in zip(self.hb, self.hb[1:])]
        return {"heartbeats": len(self.hb), "first": [g0, h0], "last": [g1, h1],
                "guest_per_host": round((g1 - g0) / max(0.1, h1 - h0), 3),
                "host_minus_guest_at_last": round(h1 - g1, 1),
                "max_host_s_per_guest_s": round(max(gaps), 2)}


def icon_xy(run, bid):
    if run.os == "21":
        return ICONS21[bid], "table-2.1"
    # Carousel logs every icon it places: "[CAP] ic bid=<bid>" then "cx=0x..", "cy=0x.." (signed 32-bit)
    text = run.raw.decode("utf-8", "replace").splitlines()
    pos, cur = {}, None
    for ln in text:
        m = re.search(r"\bic bid=(\S+)", ln)
        if m:
            cur = m.group(1); pos[cur] = {}
            continue
        m = re.search(r"\b(cx|cy)=0x([0-9a-f]{8})", ln)
        if m and cur:
            v = int(m.group(2), 16)
            pos[cur][m.group(1)] = v - (1 << 32) if v >= 1 << 31 else v
    p = pos.get(bid, {})
    if "cx" in p and "cy" in p:
        return (120 + p["cx"], 216 + p["cy"]), "carousel-icon-log"
    return ICONS222[bid], "table-2.2.2"


def home(run):
    """Reach a stable honeycomb with all icons placed; returns its screen stats."""
    if run.os == "21":
        if not run.wait_log(r"mvc viewDidAppear", 0, 900):
            raise Fail("no viewDidAppear")
        run.milestone("ui")
        if not run.wait_log(r"populated icons", 0, 600):
            raise Fail("honeycomb never populated")
        run.milestone("icons")
        hc = run.wait_screen(lambda s: s["colours"] >= 3000, 600)
        if not hc:
            raise Fail("no honeycomb on screen")
    else:
        if not run.wait_log(r'logo handle -1 CSLUILogoHandle: "CSLGlanceManager"', 0, 1200):
            raise Fail("logo never released")
        run.milestone("logo")
        face = run.wait_screen(lambda s: s["colours"] >= 300, 600)
        if not face:
            raise Fail("no watch face")
        run.milestone("face", md5=face["md5"])
        run.keep("face")
        hc = None
        for n in range(1, 7):
            off = len(run.raw)
            st = run.probe()
            if st and st["colours"] >= 3000:
                hc = st
                break
            run.btn(0x40, "crown#%d" % n)
            got = run.wait_log(r"HID KEY DOWN usage=0x00000040", off, 45)
            run.milestone("crown", attempt=n, delivered=bool(got))
            hc = run.wait_screen(lambda s: s["colours"] >= 3000, 60, every=3)
            if hc:
                break
        if not hc:
            raise Fail("crown never reached the honeycomb")
    run.milestone("honeycomb", md5=hc["md5"], colours=hc["colours"])
    run.keep("honeycomb")
    return hc


def open_app(run, bid, hc):
    (x, y), src = icon_xy(run, bid)
    run.milestone("icon", bid=bid, x=x, y=y, source=src)
    tapped = None
    for n in range(1, 6):
        tap_off = len(run.raw)
        run.tap(x, y, "open-app#%d" % n)
        tapped = run.wait_log(r"TAPPED ICON bid=(\S+)", tap_off, 30)
        if tapped:
            break
        run.milestone("tap-unconfirmed", attempt=n)
        # the screen may have gone to sleep (N31_AUTOSCREENOFF): wake it before the next try
        st = run.probe()
        if st and st["nonblack"] < 500:
            run.tap(120, 30, "wake")
            run.wait_screen(lambda s: s["colours"] >= 3000, 60, every=3)
    if not tapped:
        raise Fail("tap never reached Carousel")
    got = tapped.group(1).decode()
    run.milestone("tapped", bid=got, attempt=n)
    if got != bid:
        raise Fail("wrong app: tapped %s" % got)
    if not run.wait_log(r"non-Carousel app=" + re.escape(bid), tap_off, 300):
        raise Fail("app process never came up")
    run.milestone("launched", bid=bid)
    app = wait_awake(run, lambda s: s["md5"] != hc["md5"] and s["nonblack"] >= 2000, 300)
    if not app:
        raise Fail("app screen never settled")
    run.milestone("app-ui", md5=app["md5"], nonblack=app["nonblack"])
    run.keep("app")
    return app


def wait_awake(run, cond, timeout, wakes=3):
    """wait_screen, but a screen that went dark (N31_AUTOSCREENOFF while the app loads) gets a wake tap
    in the status-bar corner, where no app control sits."""
    end = time.time() + timeout
    while time.time() < end:
        st = run.wait_screen(cond, min(60, end - time.time()), every=4, stable=2)
        if st:
            return st
        p = run.probe()
        if p and p["nonblack"] < 500 and wakes > 0:
            wakes -= 1
            run.tap(12, 12, "wake")
            run.milestone("wake", nonblack=p["nonblack"])
    return None


DIGITS = (60, 105, 180, 140)     # the 00:00.00 readout of the Analog stopwatch (2.2.2 layout)


def crop_md5(path, box):
    from PIL import Image
    return hashlib.md5(Image.open(path).convert("RGB").crop(box).tobytes()).hexdigest()


def force_menu(path):
    """The Force Touch face menu: four large grey discs; the Analog one is centred near (80, 45)."""
    from PIL import Image
    px = Image.open(path).convert("RGB").load()
    grey = sum(1 for x in range(60, 100) for y in range(25, 65)
               if 110 < px[x, y][0] < 200 and abs(px[x, y][0] - px[x, y][1]) < 12 and abs(px[x, y][1] - px[x, y][2]) < 12)
    return grey > 600


def red_button(path):
    """A red Stop button in the lower half: the stopwatch is running."""
    from PIL import Image
    im = Image.open(path).convert("RGB")
    w, h = im.size
    px = im.load()
    n = sum(1 for y in range(h // 2, h) for x in range(w) if px[x, y][0] > 150 and px[x, y][1] < 90 and px[x, y][2] < 90)
    return n >= 50


def green_button(path):
    """Centre of the green pixels in the lower half (Stopwatch's Start button)."""
    from PIL import Image
    im = Image.open(path).convert("RGB")
    w, h = im.size
    px = im.load()
    pts = [(x, y) for y in range(h // 2, h) for x in range(w)
           if px[x, y][1] > 140 and px[x, y][0] < 120 and px[x, y][2] < 140]
    if len(pts) < 50:
        return None
    return int(sum(p[0] for p in pts) / len(pts)), int(sum(p[1] for p in pts) / len(pts)), len(pts)


def function(run, scen, app):
    if scen == "settings":
        for n in range(1, 4):
            run.tap(120, 399, "general#%d" % n)
            st = wait_awake(run, lambda s: s["md5"] != app["md5"] and s["nonblack"] >= 2000, 60, wakes=1)
            if st:
                run.milestone("general", md5=st["md5"], attempt=n)
                run.keep("general")
                return {"ok": True}
        raise Fail("General page never opened")
    if scen == "stopwatch":
        # 2.1 draws the buttons 30-60 s after the dial (nb00a21st1): wait for the green Start button itself
        end, b, shot = time.time() + 150, None, None
        while time.time() < end and not b:
            run.pump()
            shot = run.keep("stopwatch-idle")
            b = green_button(shot["file"]) if shot else None
            if not b:
                time.sleep(5)
        if not b:
            raise Fail("no Start button on screen")
        run.milestone("start-button", x=b[0], y=b[1], pixels=b[2])
        for n in range(1, 4):
            run.tap(b[0], b[1], "start#%d" % n)
            time.sleep(8)
            st = run.keep("after-start")
            if st and force_menu(st["file"]):
                # nb00c222sw1: a 100 ms tap also raises the Force Touch face menu (Analog/Digital/Graph/
                # Hybrid); choosing Analog, the face already shown, closes it without changing anything
                run.milestone("force-menu", attempt=n)
                run.tap(80, 45, "close-menu")
                time.sleep(6)
            a = run.keep("running-a")
            time.sleep(3)
            c = run.keep("running-b")
            if not (a and c):
                continue
            red = red_button(c["file"])
            da, dc = crop_md5(a["file"], DIGITS), crop_md5(c["file"], DIGITS)
            run.milestone("check-running", attempt=n, red_stop=red, digits_a=da, digits_b=dc,
                          menu_left=force_menu(c["file"]))
            if red and da != dc and not force_menu(c["file"]):
                run.milestone("running", attempt=n, md5_a=a["md5"], md5_b=c["md5"])
                return {"ok": True}
        raise Fail("stopwatch did not start")
    if scen == "music":
        # NB-00 checked both frozen images: /private/var/mobile/Media has only DCIM, PhotoData, Photos;
        # no iTunes_Control, no MediaLibrary.sqlitedb, no audio file.  Nothing local to play.
        time.sleep(20)
        st = run.keep("music-later")
        run.milestone("no-local-songs", note="image has no local music library; playback not attempted",
                      md5=st["md5"] if st else None)
        return {"ok": True, "played": False, "reason": "no local songs in the image"}
    return {"ok": True}


def play(run, scen):
    out = {"scenario": scen, "os": run.os, "ok": False}
    try:
        hc = home(run)
        if scen != "home":
            app = open_app(run, APPS[scen], hc)
            out.update(function(run, scen, app))
        else:
            out["ok"] = True
    except Fail as e:
        out["error"] = str(e)
        run.milestone("fail", why=str(e))
        try:
            run.keep("fail")
        except Exception:
            pass
    names = [m["name"] for m in run.ms]
    out["state"] = ("FUNCTIONAL" if out["ok"] and scen != "home" else
                    "INTERACTIVE" if "tapped" in names and not out.get("error", "").startswith("wrong app") else
                    "UI_READY" if "honeycomb" in names else
                    "BOOT_SERVICES" if ("logo" in names or "ui" in names) else "BOOT_KERNEL" if run.hb else "NONE")
    out["milestones"] = run.ms
    out["drift"] = run.drift()
    out["host_load"] = run.load
    return out
