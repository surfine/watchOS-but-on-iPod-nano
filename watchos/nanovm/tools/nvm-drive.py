#!/usr/bin/env python3
"""NanoVM boot driver: one emulator run on a fixed timeline (no reactive pressing), so the
probe's kernel time stamps map straight onto scenario windows.

Called by nano7-watchos/src/watchos/rebuild/18-nglr-run.sh through NGLR_DRIVER (same CLI as
17-nglr-boot.py), or by hand:
    python3 nvm-drive.py --tag T --image IMG --bundle B --seconds S
NVM_TIMELINE  run-emu-ctl.sh timeline without the final quit, e.g.
              "240:shot,300:BTN 0x40 1,300:BTN 0x40 0,305:shot,310:TCH 100 252 1,310:TCH 100 252 0,330:shot"
It only starts run/run-emu-ctl.sh (which owns and kills its own qemu) and never signals any
other process.
"""
import argparse, os, subprocess, sys
ROOT = os.environ.get("N7_ROOT") or sys.exit("set N7_ROOT to the folder that holds this checkout as src/, next to run/ and build/")
ap = argparse.ArgumentParser()
ap.add_argument("--tag", required=True); ap.add_argument("--image", required=True)
ap.add_argument("--bundle", default=os.path.join(ROOT, "run", "xnu_w221_all.bin"))
ap.add_argument("--seconds", type=int, default=600); ap.add_argument("--hold", default="")
ap.add_argument("--out", default="")
a = ap.parse_args()
if os.path.basename(a.image).rsplit(".", 1)[0] == a.tag:
    sys.exit("tag must differ from the image name")
tl = os.environ.get("NVM_TIMELINE", "").strip(",")
script = (tl + "," if tl else "") + "%d:quit" % (a.seconds - 5)
env = dict(os.environ, KEEP_IMG="1")
env.setdefault("NANO7_POWER", "battery")
if "NANO7_GRAVITY_FILE" not in env:
    env.setdefault("NANO7_GRAVITY", "0,-1,0")
print("== nvm-drive", a.tag, os.path.basename(a.bundle), script, flush=True)
sys.exit(subprocess.call([os.path.join(ROOT, "run", "run-emu-ctl.sh"), a.tag, a.bundle, a.image, script],
                         cwd=ROOT, env=env))
