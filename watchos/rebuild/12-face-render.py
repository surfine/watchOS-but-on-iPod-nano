#!/usr/bin/env python3
"""Photograph one watch face that the device's library does not hold.

    python3 rebuild/12-face-render.py --tag fr0 --style 0 --name utility

Why this exists
---------------
watchOS 2.2.2 keeps the code for every watch face on the watch itself
(NTKUtilitarianFace, NTKChronographFace, NTKColorAnalogFace,
NTKDigitalModularFace, NTKAlbumPhotoFace, NTKTimelapseFace, NTKSolarFace,
NTKAstronomyFace, NTKCharacterFace, NTKVideoFace, NTKUserPhotoFace,
NTKExtraLargeFace, NTKZeusAnalogFace) but only two faces in the library of
an unpaired device, and the only public way to get a third face -
PPTCreateFaceOfStyle: - ends in Apple's Jet framework compiling an OpenGL
shader, which cannot work on this emulator (no GL context can be created
here, so glCreateShader returns 0 and Jet asserts).

So the face is built directly: the face object is allocated, handed to the
clock controller's _newFaceControllerForFace:withConfiguration:, and the
view controller that comes back is pushed on screen.  The shim prints
"[FR] ready <style>" when the face is on screen; this driver photographs
it then.

Exit status
-----------
    0  the face was photographed
    1  the face did not come up
    2  usage error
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

# The launcher grid (four app icons on a black background).  It is what the
# screen shows before the clock is up, and it is not a watch face.
GRID_MD5 = "3b141c95a0a9a8ce0b784944c0c31fbb"

NAMES = {
    0: "utility", 1: "simple", 2: "chronograph", 3: "color", 4: "modular",
    5: "photo", 6: "motion", 7: "timelapse", 8: "solar", 9: "astronomy",
    10: "mickey", 12: "xlarge", 13: "album", 14: "hermes",
}


def md5(path):
    h = hashlib.md5()
    with open(path, "rb") as fh:
        h.update(fh.read())
    return h.hexdigest()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--tag", required=True)
    ap.add_argument("--style", type=int, required=True)
    ap.add_argument("--name", default=None)
    ap.add_argument("--image", default=os.path.join(ROOT, "run", "images", "sweep.hfs"))
    ap.add_argument("--bundle", default=os.path.join(ROOT, "run", "xnu_w221.bin"))
    ap.add_argument("--out", default=os.path.join(ROOT, "run", "faces"))
    ap.add_argument("--seconds", type=int, default=420)
    ap.add_argument("--attempts", type=int, default=3)
    args = ap.parse_args()

    name = args.name or NAMES.get(args.style, "style%d" % args.style)
    os.makedirs(args.out, exist_ok=True)
    ctl = os.path.join(ROOT, "run", "logs", args.tag + ".ctl")
    log = os.path.join(ROOT, "run", "logs", args.tag + ".serial.log")
    for p in (ctl, log):
        if os.path.exists(p):
            os.remove(p)

    shot = None
    # A boot reaches the clock about three times in four (06-boot-health.py
    # measures the stall), so the round is repeated until the face comes up.
    for attempt in range(1, args.attempts + 1):
        tag = args.tag if attempt == 1 else "%s-r%d" % (args.tag, attempt)
        shot = run_round(tag, args, name)
        if shot:
            break
        print("== attempt %d did not reach the face" % attempt, flush=True)
        time.sleep(20)
    print("== result: %s" % ("ok" if shot else "no face"))
    return 0 if shot else 1


def run_round(tag, args, name):
    ctl = os.path.join(ROOT, "run", "logs", tag + ".ctl")
    log = os.path.join(ROOT, "run", "logs", tag + ".serial.log")
    script = "%d:quit" % (args.seconds - 5)
    proc = subprocess.Popen([os.path.join(ROOT, "run", "run-emu-ctl.sh"),
                             tag, args.bundle, args.image, script],
                            cwd=ROOT)

    shot = None
    deadline = time.time() + args.seconds
    last_press = 0.0
    seen_bytes = 0
    while time.time() < deadline:
        if os.path.exists(log):
            with open(log, errors="replace", newline="") as fh:
                raw = fh.read()
            if len(raw) != seen_bytes:
                seen_bytes = len(raw)
                for line in re.split(r"[\r\n]+", raw):
                    if "[FR]" in line or "[GL]" in line:
                        print(line[:200], flush=True)
            m = re.search(r"\[FR\] ready (\S+)", raw)
            if m and not shot:
                # Wait for a frame with something on it: a black frame means
                # the clock has not been drawn yet (the guest renders the
                # face through CoreAnimation, which needs a moment).
                path = os.path.join(args.out, "face-%s.png" % name)
                for _ in range(25):
                    subprocess.run(["python3", "-I", os.path.join(ROOT, "run", "qmp.py"),
                                    args.tag, "screendump",
                                    '{"filename":"%s","format":"png"}' % path],
                                   cwd=ROOT, capture_output=True)
                    size = os.path.getsize(path) if os.path.exists(path) else 0
                    digest = md5(path) if size else ""
                    # The launcher grid is a valid picture but not a face:
                    # its checksum is known, so it is skipped.
                    if size > 3000 and digest != GRID_MD5:
                        shot = path
                        print("== shot %s (%s bytes)" % (shot, size), flush=True)
                        break
                    time.sleep(2.0)
                if not shot:
                    print("== only black frames", flush=True)
                break
            # The crown press is event driven: a fixed timeline loses the
            # race against the Carousel connecting to the HID service, so the
            # press is repeated until the guest confirms it arrived.
            now = time.time()
            if now - last_press > 2:
                last_press = now
                try:
                    with open(ctl, "a") as fh:
                        fh.write("BTN 0x40 1" + chr(10) + "BTN 0x40 0" + chr(10))
                except OSError:
                    pass
        time.sleep(0.4)

    try:
        proc.wait(timeout=60)
    except Exception:
        proc.kill()
    subprocess.run(["pkill", "-f", "[q]emu-system-arm"], capture_output=True)
    return shot


if __name__ == "__main__":
    sys.exit(main())
