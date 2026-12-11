#!/usr/bin/env python3
"""Boot one NanoGLES-routed image (ADR-007) and collect evidence.

    python3 rebuild/17-nglr-boot.py --tag nglr1 --image run/images/nglr1.hfs [--seconds 600]

The image must carry libn31ui_nglr.dylib (rebuild/16-build-nglroute.sh) and
/var/mobile/n31_probe = "makeface=<style> nglr".

What it does, and what it deliberately does not do:
  * starts the emulator through run/run-emu-ctl.sh (which owns and kills its
    own qemu PID) and presses the crown until the clock is up;
  * echoes [MF]/[NGLR]/[MODE] lines and Jet assertions as they appear;
  * screenshots every "[MF] ready <step>" at +3 s, +15 s and +30 s, and the
    first "[NGLR] present" at +5 s and +30 s (HANDOFF §21.5: one shot right
    after a ready marker is not evidence of a rendered face);
  * decodes every PNG with plain Python and prints distinct colours, non-black
    pixel count and the non-black row range, so a uniform frame cannot pass for
    a face;
  * never runs a global pkill: if the emulator outlives the run it kills only
    qemu processes whose parent is this run's run-emu-ctl.sh.
"""
import argparse
import hashlib
import os
import re
import struct
import subprocess
import sys
import time
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))

MARKERS = ("[MODE]", "[MF]", "[NGLR]", "[NGL]", "Assertion failed", "rv=0x", "[CAP] enter_clock")


def md5(path):
    with open(path, "rb") as fh:
        return hashlib.md5(fh.read()).hexdigest()


def png_stats(path):
    """distinct colours, non-black pixels (any channel > 8), first/last non-black row"""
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
    colours, nonblack, rows = set(), 0, []
    i = 0
    for y in range(h):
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
        row_nb = 0
        for x in range(w):
            px = bytes(line[x * bpp:x * bpp + 3])
            colours.add(px)
            if max(px) > 8:
                row_nb += 1
        if row_nb:
            rows.append(y)
        nonblack += row_nb
    return {"w": w, "h": h, "colours": len(colours), "nonblack": nonblack,
            "rows": (rows[0], rows[-1]) if rows else None}


def screendump(tag, path):
    subprocess.run(["python3", "-I", os.path.join(ROOT, "run", "qmp.py"), tag,
                    "screendump", '{"filename":"%s","format":"png"}' % path],
                   cwd=ROOT, capture_output=True)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--tag", required=True)
    ap.add_argument("--image", required=True)
    # xnu_w221_all.bin = build/2.1-kernel + patches 0016-0019 (bbinj, memory pressure, oslock
    # thread_switch, armv7k mk_timer_arm), bootargs of xnu_w221.bin + n31_bbinj=1. Without 0019 no
    # CFRunLoop timer / NSTimer ever fires in a watchOS process (F-021).
    ap.add_argument("--bundle", default=os.path.join(ROOT, "run", "xnu_w221_all.bin"))
    ap.add_argument("--out", default=os.path.join(ROOT, "run", "faces"))
    ap.add_argument("--seconds", type=int, default=600)
    ap.add_argument("--hold", default="", help="T:X:Y[:MS] - press and hold the screen at X,Y "
                    "T s after start for MS ms (default 1500): the long press that stands in for "
                    "Force Touch (INTENT-LEDGER U37); shots at +1/+3/+8/+20 s after release")
    args = ap.parse_args()
    if os.path.basename(args.image).rsplit(".", 1)[0] == args.tag:
        print("tag must differ from the image name (run-emu-ctl copies the image to run/images/<tag>.hfs)")
        return 2

    os.makedirs(args.out, exist_ok=True)
    ctl = os.path.join(ROOT, "run", "logs", args.tag + ".ctl")
    log = os.path.join(ROOT, "run", "logs", args.tag + ".serial.log")
    for p in (ctl, log):
        if os.path.exists(p):
            os.remove(p)
    open(ctl, "w").write("")

    env = dict(os.environ, KEEP_IMG="1")
    # Product default (charging-alert plan step 3): the watch runs unplugged and held upright, the
    # way a nano 7 is used. NANO7_POWER=ac simulates plugging in (charging alert, Nightstand).
    env.setdefault("NANO7_POWER", "battery")
    if "NANO7_GRAVITY_FILE" not in env:
        env.setdefault("NANO7_GRAVITY", "0,-1,0")   # device frame -y = portrait (UIDevice 1)
    proc = subprocess.Popen([os.path.join(ROOT, "run", "run-emu-ctl.sh"), args.tag, args.bundle,
                             args.image, "%d:quit" % (args.seconds - 5)], cwd=ROOT, env=env)
    t0 = time.time()
    ready_re = re.compile(r"\[MF\] ready (\S+)")
    pending = []          # (due, name)
    scheduled = set()
    shots = {}
    seen_bytes, last_press, printed = 0, 0.0, 0
    deadline = t0 + args.seconds
    done_at = None
    # --hold takes one or more comma-separated presses, done in order; each one arms only after the
    # previous one is released. Shots are hold+NN for a single press, holdK+NN for press K of several.
    holds = []
    for k, spec in enumerate(filter(None, args.hold.split(","))):
        hs = spec.split(":")
        # "T:btn:0xNN[:MS]" presses a hardware button instead, held MS ms (default 150; 0x40 = home / crown press)
        # "T:swipe:X1:Y1:X2:Y2[:MS]" drags the finger from X1,Y1 to X2,Y2 over MS ms (default 400)
        swipe = hs[1] == "swipe"
        if swipe:
            sv = [int(v) for v in hs[2:]]
            hp = [sv[0], sv[1], sv[4] if len(sv) > 4 else 400]
        else:
            hp = [0, 0, int(hs[3]) if len(hs) > 3 else 150] if hs[1] == "btn" else [int(v) for v in hs[1:]]
        # T is seconds after start, or "<ready-step>+<s>" = s seconds after "[MF] ready <ready-step>",
        # or "logo+<s>" = s seconds after the glance manager releases the boot logo
        after, t = (hs[0].split("+")[0], int(hs[0].split("+")[1])) if "+" in hs[0] else (None, int(hs[0]))
        holds.append({"t": t, "after": after, "x": hp[0], "y": hp[1], "ms": hp[2] if len(hp) > 2 else 1500,
                      "stage": 0, "name": "hold" if args.hold.count(",") == 0 else "hold%d" % (k + 1),
                      "btn": int(hs[2], 0) if hs[1] == "btn" else None,
                      "to": (sv[2], sv[3]) if swipe else None})
    hold = holds[0] if holds else None

    while time.time() < deadline and proc.poll() is None:
        now = time.time()
        raw = ""
        if os.path.exists(log):
            with open(log, errors="replace", newline="") as fh:
                raw = fh.read()
        if len(raw) != seen_bytes:
            seen_bytes = len(raw)
            lines = re.split(r"[\r\n]+", raw)
            for line in lines[printed:]:
                if any(m in line for m in MARKERS):
                    print("%5.0fs %s" % (now - t0, line[:230]), flush=True)
            printed = max(len(lines) - 1, printed)
        for m in ready_re.finditer(raw):
            step = m.group(1)
            if step not in scheduled:
                scheduled.add(step)
                for d in (3, 15, 30):
                    pending.append((now + d, "%s+%02d" % (step, d)))
        if "[NGLR] present #1 " in raw and "present" not in scheduled:
            scheduled.add("present")
            pending += [(now + 5, "present1+05"), (now + 30, "present1+30")]
        if "[MF] makeface complete" in raw and done_at is None:
            done_at = now
        for item in sorted(pending):
            due, name = item
            if due <= now:
                path = os.path.join(args.out, "%s-%s.png" % (args.tag, name))
                screendump(args.tag, path)
                if os.path.exists(path):
                    st = png_stats(path)
                    shots[name] = (md5(path), st)
                    print("  shot %-22s %s colours=%d nonblack=%d rows=%s" % (
                        name, shots[name][0][:12], st["colours"], st["nonblack"], st["rows"]), flush=True)
                else:
                    print("  shot %s FAILED" % name, flush=True)
                pending.remove(item)
        # "logo+<s>": s seconds after Carousel's glance manager releases the boot-logo handle
        # (F-018: before that, every touch goes to the logo window).
        # "chgoff+<s>": s seconds after the boot logo is released AND the native charging alert has
        # gone away by itself (needs the chglog flag; the alert takes every touch while it is up).
        logo_m = 'logo handle -1 CSLUILogoHandle: "CSLGlanceManager"'
        markers = ([logo_m] if hold and hold["after"] == "logo"
                   else [logo_m, "CSLChargingAlertProvider chargingAlertDidDisappear:"] if hold and hold["after"] == "chgoff"
                   else ["[MF] ready " + hold["after"]] if hold and hold["after"] else [])
        if hold and hold["after"] and "base" not in hold and all(m in raw for m in markers):
            hold["base"] = now - t0
            print("%5.0fs hold armed: %s seen, press in %d s" % (now - t0, hold["after"], hold["t"]), flush=True)
        if hold and hold["stage"] == 0 and (not hold["after"] or "base" in hold) and now - t0 >= hold["t"] + hold.get("base", 0):
            with open(ctl, "a") as fh:
                fh.write("BTN 0x%x 1\n" % hold["btn"] if hold["btn"] is not None else
                         "TCH %d %d 1\n" % (hold["x"], hold["y"]))
            hold["stage"], hold["down"] = 1, now
            print("%5.0fs hold DOWN %s" % (now - t0, "BTN 0x%x" % hold["btn"] if hold["btn"] is not None
                                           else "at %d,%d" % (hold["x"], hold["y"])), flush=True)
        if hold and hold["stage"] == 1 and hold["to"] and now - hold["down"] < hold["ms"] / 1000.0:
            f = (now - hold["down"]) / (hold["ms"] / 1000.0)      # finger still down: move it
            with open(ctl, "a") as fh:
                fh.write("TCH %d %d 1\n" % (hold["x"] + (hold["to"][0] - hold["x"]) * f,
                                             hold["y"] + (hold["to"][1] - hold["y"]) * f))
        if hold and hold["stage"] == 1 and now - hold["down"] >= hold["ms"] / 1000.0:
            ux, uy = hold["to"] if hold["to"] else (hold["x"], hold["y"])
            with open(ctl, "a") as fh:
                if hold["to"]:
                    fh.write("TCH %d %d 1\n" % (ux, uy))
                fh.write("BTN 0x%x 0\n" % hold["btn"] if hold["btn"] is not None else
                         "TCH %d %d 0\n" % (ux, uy))
            hold["stage"] = 2
            print("%5.0fs hold UP after %d ms" % (now - t0, int((now - hold["down"]) * 1000)), flush=True)
            pending += [(now + d, "%s+%02d" % (hold["name"], d)) for d in (1, 3, 8, 20)]
            nxt = holds.index(hold) + 1
            if nxt < len(holds):
                hold = holds[nxt]
                # a later press counts its T (anchor ignored) from the previous release
                hold["base"], hold["after"] = now - t0, None
        if hold and hold["stage"] < 2:
            pass
        elif done_at and not pending and now - done_at > 35 and not os.environ.get("NGLR_STAY"):
            break
        # Legacy CAP harness: press home every 2 s until caprobe reports enter_clock. NGLR_NOBTN=1
        # leaves the buttons alone so Carousel boots to the face the native way.
        if now - last_press > 2.0 and "enter_clock" not in raw and not os.environ.get("NGLR_NOBTN"):
            last_press = now
            with open(ctl, "a") as fh:
                fh.write("BTN 0x40 1\nBTN 0x40 0\n")
        time.sleep((0.04 if hold["to"] else 0.1) if hold and hold["stage"] == 1 else 0.5)

    subprocess.run(["python3", "-I", os.path.join(ROOT, "run", "qmp.py"), args.tag, "quit"],
                   cwd=ROOT, capture_output=True)
    try:
        proc.wait(timeout=90)
    except subprocess.TimeoutExpired:
        kids = subprocess.run(["pgrep", "-P", str(proc.pid)], capture_output=True, text=True).stdout.split()
        for k in kids:
            subprocess.run(["kill", k])
        proc.kill()
        print("== emulator did not exit; killed own PIDs", [proc.pid] + kids)

    raw = open(log, errors="replace").read() if os.path.exists(log) else ""
    print("== serial lines: %d" % raw.count("\n"))
    print("== makeface complete: %s" % ("yes" if "[MF] makeface complete" in raw else "no"))
    print("== Jet shader assertion: %s" % ("YES" if "xglCompileShader" in raw else "no"))
    print("== NGLR presents logged: %d" % raw.count("[NGLR] present #"))
    print("== shots: %d" % len(shots))
    return 0


if __name__ == "__main__":
    sys.exit(main())
