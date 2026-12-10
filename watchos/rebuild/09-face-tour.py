#!/usr/bin/env python3
"""Photograph every watch face watchOS 2.x ships, in one boot.

    python3 rebuild/09-face-tour.py --tag ftour [--image ...] [--bundle ...]

Why this exists
---------------
Photographing the faces one boot at a time does not work: a boot only
reaches a rendered screen about three times in four (06-boot-health.py
explains the stall), so fourteen faces would need five or six boots, each
of which can stall, and the evidence would be scattered over a dozen
tags.

The shim therefore walks the face list itself. It switches to the next
face, prints a machine readable marker on the serial console, and holds
it long enough to be photographed. This driver watches the console and
takes the screenshot when the marker appears, so the two sides stay in
step without sharing a clock.

The face list is not a guess: it is the FACE_STYLE_<n> keys of
NanoTimeKit.framework/en.lproj/ClockFaces.strings inside the 2.2.2 image,
and the style values match the ones the Carousel reports for the face
that is on screen.

Exit status
-----------
    0  every face in the list was photographed
    1  at least one face is missing
    2  usage error / the run never got far enough
"""
import argparse
import hashlib
import json
import os
import re
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
sys.path.insert(0, HERE)

import importlib.util
_spec = importlib.util.spec_from_file_location(
    "boot_health", os.path.join(HERE, "06-boot-health.py"))
health = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(health)

# The faces the system ships, from ClockFaces.strings in the 2.2.2 image.
FACES = [
    ("utility", "UTILITY"),
    ("simple", "SIMPLE"),
    ("chronograph", "CHRONOGRAPH"),
    ("color", "COLOR"),
    ("modular", "MODULAR"),
    ("photo", "PHOTO"),
    ("motion", "MOTION"),
    ("timelapse", "TIMELAPSE"),
    ("solar", "SOLAR"),
    ("astronomy", "ASTRONOMY"),
    ("mickey", "MICKEY MOUSE"),
    ("xlarge", "X-LARGE"),
    ("album", "PHOTO ALBUM"),
    ("zeus-analog", "HERMES"),
]


def screendump(tag, path):
    subprocess.run(["python3", "-I", os.path.join(ROOT, "run", "qmp.py"), tag,
                    "screendump",
                    '{"filename":"%s","format":"png"}' % path],
                   cwd=ROOT, capture_output=True)


def md5(path):
    h = hashlib.md5()
    with open(path, "rb") as fh:
        h.update(fh.read())
    return h.hexdigest()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--tag", required=True)
    ap.add_argument("--image", default=os.path.join(ROOT, "run", "images", "w222-face.hfs"))
    ap.add_argument("--bundle", default=os.path.join(ROOT, "run", "xnu_w221.bin"))
    ap.add_argument("--out", default=os.path.join(ROOT, "run", "faces"))
    ap.add_argument("--seconds", type=int, default=600,
                    help="how long to watch the console for the whole tour")
    ap.add_argument("--quiet", action="store_true")
    args = ap.parse_args()

    os.makedirs(args.out, exist_ok=True)
    ctl = os.path.join(ROOT, "run", "logs", args.tag + ".ctl")
    log = os.path.join(ROOT, "run", "logs", args.tag + ".serial.log")
    img = os.path.join(ROOT, "run", "images", args.tag + ".hfs")

    # The tour marker file lives inside the guest: the emulator's control
    # channel already carries files like this.
    subprocess.run(["rm", "-f", ctl])
    open(ctl, "w").write("")   # touch, so the guest sees the path exist

    # The crown press is injected by this driver, not by the timeline.
    #
    # A fixed timeline is a race: the press is enqueued in the kernel HID
    # queue long before the Carousel has connected to the HID service, and
    # it is then dropped (measured in w225r and w225s - "IOS7LEO BTN
    # enqueued page=0xc usage=0x40" in the log, but no "[CAP] HID KEY
    # DOWN" and no clock).  So the press is repeated until the guest
    # confirms that it arrived.
    script = "%d:quit" % (args.seconds - 5)
    proc = subprocess.Popen([os.path.join(ROOT, "run", "run-emu-ctl.sh"),
                             args.tag, args.bundle, args.image, script],
                            cwd=ROOT)

    seen = {}
    pending = None
    deadline = time.time() + args.seconds
    ready_re = re.compile(r"\[FACE\] ready (\S+)")

    last_press = 0.0
    pressed = False
    swiped = 0
    # The clock face and the app grid share the Carousel's window, and the
    # "home" gesture (a swipe in from the left edge) is what puts the clock
    # back in front.  The shim also asks the Carousel to show the clock
    # directly; the swipe is the belt to that pair of braces.
    while time.time() < deadline:
        if not os.path.exists(log):
            time.sleep(1.0)
            continue
        with open(log, errors="replace", newline="") as fh:
            raw = fh.read()

        if "enter_clock" in raw and swiped < 2:
            now = time.time()
            if now - last_press > 12:
                last_press = now
                swiped += 1
                try:
                    with open(ctl, "a") as fh:
                        fh.write("TCH 2 216 1" + chr(10) + "TCH 170 216 0" + chr(10))
                except OSError:
                    pass

        # Keep asking for the crown until the guest acts on it.
        if "enter_clock" not in raw and "HID KEY DOWN usage=0x00000040" not in raw:
            now = time.time()
            if now - last_press > 5.0:
                last_press = now
                try:
                    with open(ctl, "a") as fh:
                        fh.write("BTN 0x40 1\nBTN 0x40 0\n")
                    pressed = True
                except OSError:
                    pass
        for line in re.split(r"[\r\n]+", raw):
            m = ready_re.search(line)
            if not m:
                continue
            name = m.group(1)
            if name in seen:
                continue
            path = os.path.join(args.out, "%s-%s.png" % (args.tag, name))
            time.sleep(3.0)   # let the compositor settle on the new face
            screendump(args.tag, path)
            if os.path.exists(path):
                seen[name] = md5(path)
                if not args.quiet:
                    print("  photographed %-12s %s" % (name, seen[name][:12]))
            else:
                if not args.quiet:
                    print("  screenshot failed for %s" % name)
        if len(seen) >= len(FACES):
            break
        time.sleep(1.0)

    try:
        proc.wait(timeout=60)
    except Exception:
        proc.kill()

    if not pressed:
        print("== note: the crown press was never injected")
    res = health.analyze(args.tag)
    missing = [n for n, _ in FACES if n not in seen]
    print("== faces photographed: %d/%d" % (len(seen), len(FACES)))
    for name, label in FACES:
        if name in seen:
            print("   %-12s %-12s %s" % (name, label, seen[name]))
        else:
            print("   %-12s %-12s MISSING" % (name, label))
    print("== boot health: %s (%s)" % (res["verdict"], res["reason"]))
    if missing:
        print("== missing: %s" % ", ".join(missing))
    return 1 if missing else 0


if __name__ == "__main__":
    sys.exit(main())
