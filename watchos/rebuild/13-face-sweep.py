#!/usr/bin/env python3
"""Photograph every watch face watchOS 2.x supports, one boot per face.

    python3 rebuild/13-face-sweep.py [--styles 0,1,2] [--seconds 400]

Each style gets its own boot: the face is built inside the guest, put on
screen and photographed.  One face per boot because a face that takes the
Carousel down with it must not take the other faces of the round with it.

The result is written to run/faces/sweep.json and the images land in
run/faces/face-<name>.png.

Exit status
-----------
    0  every style was photographed
    1  at least one style is missing
"""
import argparse
import json
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))

ALL = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 12, 13, 14]
NAMES = {
    0: "utility", 1: "simple", 2: "chronograph", 3: "color", 4: "modular",
    5: "photo", 6: "motion", 7: "timelapse", 8: "solar", 9: "astronomy",
    10: "mickey", 12: "xlarge", 13: "album", 14: "hermes",
}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--styles", default=",".join(str(s) for s in ALL))
    ap.add_argument("--image", default=os.path.join(ROOT, "run", "images", "sweep.hfs"))
    ap.add_argument("--shim", default=os.path.join(ROOT, "run", "re", "libn31ui_w22face.dylib"))
    ap.add_argument("--out", default=os.path.join(ROOT, "run", "faces"))
    ap.add_argument("--seconds", type=int, default=260)
    ap.add_argument("--attempts", type=int, default=2)
    args = ap.parse_args()

    styles = [int(x) for x in args.styles.split(",") if x.strip()]
    os.makedirs(args.out, exist_ok=True)
    result_path = os.path.join(args.out, "sweep.json")
    results = []
    if os.path.exists(result_path):
        try:
            results = json.load(open(result_path))
        except Exception:
            results = []
    done = {r["style"]: r for r in results}

    for style in styles:
        name = NAMES.get(style, "style%d" % style)
        if style in done and done[style].get("screenshot"):
            print("== style %d (%s) already done" % (style, name), flush=True)
            continue
        tag = "fsw%d" % style
        print("== style %d (%s)" % (style, name), flush=True)

        # the shim and the target style live inside the guest image
        inst = subprocess.run(["bash", os.path.join(HERE, "03-install-shim.sh"),
                               args.image, args.shim, str(style)],
                              capture_output=True, text=True)
        if inst.returncode != 0:
            print("   install failed: %s" % inst.stderr[-300:], flush=True)

        shot = os.path.join(args.out, "face-%s.png" % name)
        if os.path.exists(shot):
            os.remove(shot)
        run = subprocess.run([sys.executable, os.path.join(HERE, "12-face-render.py"),
                              "--tag", tag, "--style", str(style), "--name", name,
                              "--image", args.image, "--out", args.out,
                              "--seconds", str(args.seconds), "--attempts", str(args.attempts)],
                             capture_output=True, text=True)
        print(run.stdout[-2000:], flush=True)

        log = os.path.join(ROOT, "run", "logs", tag + ".serial.log")
        raw = ""
        if os.path.exists(log):
            raw = open(log, errors="replace", newline="").read()
        ok = os.path.exists(shot)
        entry = {
            "style": style,
            "name": name,
            "screenshot": ok,
            "bytes": os.path.getsize(shot) if ok else 0,
            "jet_abort": "xglCompileShader" in raw,
            "carousel_exited": "PROC-EXIT" in raw and "comm=Carousel" in raw,
            "log": tag,
        }
        results = [r for r in results if r.get("style") != style]
        results.append(entry)
        results.sort(key=lambda r: r["style"])
        with open(result_path, "w") as fh:
            json.dump(results, fh, indent=2)
        print("   -> %s" % ("ok" if ok else "missing"), flush=True)

    missing = [NAMES.get(s, str(s)) for s in styles
               if not any(r["style"] == s and r.get("screenshot") for r in results)]
    print("== missing: %s" % (missing or "none"))
    return 0 if not missing else 1


if __name__ == "__main__":
    sys.exit(main())
