#!/usr/bin/env python3
"""NGLR_DRIVER adapter: 18-nglr-run.sh installs the shim and probe flags, then calls
`python3 rebuild/$NGLR_DRIVER --tag T --image I --seconds S [--bundle B] [--hold H]`.
This forwards to NanoBridge nb00-baseline/tools/drive.py with the plan in $NB00_PLAN, or the scenario in
$NB00_SCENARIO.  $NB00_ROOT overrides the NanoEmu root (when the adapter is called from its own folder)."""
import argparse, os, subprocess, sys
ap = argparse.ArgumentParser()
for k in ("--tag", "--image", "--seconds", "--bundle", "--hold"):
    ap.add_argument(k, default="")
a = ap.parse_args()
root = os.environ.get("NB00_ROOT") or os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", ".."))
bundle = a.bundle or os.path.join(root, "run", "xnu_w221_all.bin")
mode = (["--scenario", os.environ["NB00_SCENARIO"], "--os", "222", "--seconds", a.seconds or "1800"]
        if os.environ.get("NB00_SCENARIO") else ["--plan", os.environ["NB00_PLAN"]])
sys.exit(subprocess.call([sys.executable, "-B", os.environ["NB00_DRIVE"], "--root", root, "--tag", a.tag,
                          "--bundle", bundle, "--image", a.image] + mode))
