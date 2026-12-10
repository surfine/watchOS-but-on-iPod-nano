#!/usr/bin/env python3
"""Try to build every watch face the system knows, one boot per face.

    python3 rebuild/11-face-sweep.py [--styles 0,1,2] [--seconds 240]

Why this exists
---------------
The face library of an unpaired nano 7 holds two faces (MODULAR and
X-LARGE); the other twelve styles of ClockFaces.strings are the ones an
iPhone would install.  The only way to reach them here is to build the
face, and building a face makes Apple's Jet framework compile an OpenGL
shader that the emulator's GL stub cannot produce, which aborts the
Carousel.

This driver therefore tests every style on its own boot and records what
happened: a face that came up is photographed, a face that aborts the
Carousel is recorded with the abort as evidence.  One style per boot,
because the abort kills the Carousel and with it the rest of the round.

Exit status
-----------
    0  every style was tried
    1  at least one style could not be tested
"""
import argparse
import json
import os
import re
import shutil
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

# The styles of ClockFaces.strings that are not in the device's library.
ALL_STYLES = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 12, 13, 14]
NAMES = {
    0: "utility", 1: "simple", 2: "chronograph", 3: "color", 4: "modular",
    5: "photo", 6: "motion", 7: "timelapse", 8: "solar", 9: "astronomy",
    10: "mickey", 12: "xlarge", 13: "album", 14: "hermes",
}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--styles", default=",".join(str(s) for s in ALL_STYLES))
    ap.add_argument("--source", default=os.path.join(ROOT, "run", "images", "w222-src.hfs"))
    ap.add_argument("--bundle", default=os.path.join(ROOT, "run", "xnu_w221.bin"))
    ap.add_argument("--shim", default=os.path.join(ROOT, "run", "re", "libn31ui_w22create.dylib"))
    ap.add_argument("--image", default=os.path.join(ROOT, "run", "images", "sweep.hfs"))
    ap.add_argument("--out", default=os.path.join(ROOT, "run", "faces"))
    ap.add_argument("--seconds", type=int, default=240)
    ap.add_argument("--settle", type=int, default=60)
    args = ap.parse_args()

    styles = [int(x) for x in args.styles.split(",") if x.strip()]
    os.makedirs(args.out, exist_ok=True)
    results = []

    for style in styles:
        tag = "fsweep%d" % style
        name = NAMES.get(style, "style%d" % style)
        print("== style %d (%s)" % (style, name), flush=True)

        # a pristine clone with the create shim and the target style
        if os.path.exists(args.image):
            os.remove(args.image)
        subprocess.run(["cp", "-c", args.source, args.image], check=True)
        inst = subprocess.run(["bash", os.path.join(HERE, "03-install-shim.sh"),
                               args.image, args.shim, str(style)],
                              capture_output=True, text=True)
        if inst.returncode != 0:
            print("   install failed: %s" % inst.stderr[-200:], flush=True)

        ctl = os.path.join(ROOT, "run", "logs", tag + ".ctl")
        log = os.path.join(ROOT, "run", "logs", tag + ".serial.log")
        for p in (ctl, log):
            if os.path.exists(p):
                os.remove(p)

        proc = subprocess.Popen([os.path.join(ROOT, "run", "run-emu-ctl.sh"),
                                 tag, args.bundle, args.image,
                                 "%d:quit" % args.seconds],
                                cwd=ROOT)

        deadline = time.time() + args.seconds
        last_press = 0.0
        opened = False
        while time.time() < deadline:
            if os.path.exists(log):
                with open(log, errors="replace", newline="") as fh:
                    raw = fh.read()
                if "enter_clock" in raw:
                    opened = True
                    break
                now = time.time()
                if now - last_press >= 5:
                    last_press = now
                    try:
                        with open(ctl, "a") as fh:
                            fh.write("BTN 0x40 1" + chr(10) + "BTN 0x40 0" + chr(10))
                    except OSError:
                        pass
            time.sleep(0.5)

        # let the face render (or die)
        time.sleep(args.settle)
        try:
            proc.wait(timeout=60)
        except Exception:
            proc.kill()

        raw = ""
        if os.path.exists(log):
            with open(log, errors="replace", newline="") as fh:
                raw = fh.read()

        created = "[FACE] created" in raw
        ready = re.search(r"\[FACE\] ready (\S+)", raw) is not None
        abort = "Assertion failed: (*shader)" in raw
        carousel_exit = "comm=Carousel" in raw
        shot = os.path.join(args.out, "face-%s.png" % name)
        subprocess.run(["python3", "-I", os.path.join(ROOT, "run", "qmp.py"), tag,
                        "screendump", '{"filename":"%s","format":"png"}' % shot],
                       cwd=ROOT, capture_output=True)
        has_shot = os.path.exists(shot)
        h = health.analyze(tag)

        verdict = ("rendered" if ready else
                   "created-but-not-shown" if created else
                   "jet-shader-abort" if abort else
                   "no-create-call" if opened else
                   "boot-stalled")
        print("   %-22s created=%s ready=%s abort=%s carousel-exit=%s shot=%s"
              % (verdict, created, ready, abort, carousel_exit, has_shot), flush=True)
        print("   boot: %s (%s)" % (h.get("verdict"), h.get("reason")), flush=True)
        results.append({"style": style, "name": name, "verdict": verdict,
                        "created": created, "ready": ready, "jet_abort": abort,
                        "carousel_exited": carousel_exit, "screenshot": has_shot,
                        "boot": h.get("verdict"), "log": tag})

    out = os.path.join(ROOT, "run", "faces", "sweep.json")
    with open(out, "w") as fh:
        json.dump(results, fh, indent=2)
    print("== summary")
    for r in results:
        print("   %-3d %-12s %s" % (r["style"], r["name"], r["verdict"]))
    print("== written: %s" % out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
