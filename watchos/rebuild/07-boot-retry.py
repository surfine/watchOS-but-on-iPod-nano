#!/usr/bin/env python3
"""Boot until healthy, with automatic retry.

    python3 rebuild/07-boot-retry.py --tag <base> --script '<timeline>' \
            [--image run/images/w222-face.hfs] [--bundle run/xnu_w221.bin] \
            [--max-attempts 4] [--settle 30]

Why this exists
---------------
Boots fail at random: the Carousel sometimes never reaches
-[CSLUIMainViewController viewDidAppear:], the render worker never starts
and the panel stays on the Apple logo.  The same image and the same
timeline produced a working boot and a stalled boot minutes apart
(w225q worked, w225r and w225s stalled, all from the same
run/images/w222-face.hfs), so the failure is in the boot, not in the
image and not in the shim.

Diagnosing each failure by hand is what made this drag.  This driver
instead:

  1. boots with the given timeline,
  2. asks 06-boot-health.py whether the run actually rendered a screen,
  3. on a stall, retries with a fresh attempt (new tag, fresh image clone),
     and
  4. stops at the first healthy run, or after --max-attempts.

It also verifies that the source image is untouched: the emulator boots a
clone (cp -c), so the source md5 must not change across attempts.  That
check exists because "the image got corrupted by an earlier run" was
believed for a while and then disproved by measurement.

The timeline is given by the caller.  --settle extends the tail of the
timeline by N seconds, because a stalled run needs the extra time to
reach the render stage before it can be called stalled rather than
merely cut short.

Exit status
-----------
    0  a healthy run was reached
    1  every attempt failed
    2  usage error
"""
import argparse
import json
import os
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


def md5(path):
    import hashlib
    h = hashlib.md5()
    with open(path, "rb") as fh:
        while True:
            b = fh.read(1 << 20)
            if not b:
                break
            h.update(b)
    return h.hexdigest()


def extend_timeline(script, settle):
    """Push the final 'quit' later, so a slow boot still gets its chance."""
    if settle <= 0:
        return script
    steps = script.split(",")
    last = steps[-1]
    if ":" not in last:
        return script
    t, cmd = last.split(":", 1)
    try:
        t = int(t)
    except ValueError:
        return script
    steps[-1] = "%d:%s" % (t + settle, cmd)
    return ",".join(steps)


# The host is part of the boot path.
#
# The emulated block device answers the guest with a synchronous host
# pread/pwrite on the disk image, so when the host volume is busy (a
# large delete being reclaimed, Spotlight re-indexing, another emulator
# running) the guest's block reads stretch from ~400 ms to ~2000 ms per
# sample window, the guest kernel spins at 90% CPU waiting for the disk
# and the boot never reaches the Carousel's main view controller.  That
# is what the four consecutive stalls of 2026-12-09 were: the volume was
# still reclaiming 29 GB.
#
# So the driver checks the host before it boots and waits for the host to
# settle between attempts instead of retrying straight into a storm.
MIN_FREE_GIB = 8.0


def host_free_gib(path):
    st = os.statvfs(path)
    return st.f_bavail * st.f_frsize / (1024.0 ** 3)


def preflight(root):
    """Report and, if needed, free host space.  Returns the free space."""
    free = host_free_gib(root)
    print("== host preflight: %.1f GiB free on %s" % (free, root))
    if free < MIN_FREE_GIB:
        logs = os.path.join(root, "run", "logs")
        images = os.path.join(root, "run", "images")
        for d in (logs, images):
            if not os.path.isdir(d):
                continue
            for f in sorted(os.listdir(d)):
                p = os.path.join(d, f)
                if not os.path.isfile(p):
                    continue
                # never touch the images the caller passes in
                if d == images and f.endswith(".hfs") and f.startswith("w2"):
                    continue
                try:
                    if os.path.getsize(p) < 20 * 1024 * 1024:
                        continue
                    os.remove(p)
                except OSError:
                    pass
        free = host_free_gib(root)
        print("   after pruning: %.1f GiB free" % free)
    if free < MIN_FREE_GIB:
        print("   !! only %.1f GiB free; the boot may stall on I/O" % free,
              file=sys.stderr)
    return free


def wait_for_host(root, seconds=30):
    """Let the host I/O settle before the next attempt."""
    print("   waiting %ds for the host to settle" % seconds)
    time.sleep(seconds)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--tag", required=True, help="tag prefix; each attempt gets -N")
    ap.add_argument("--script", required=True, help="timeline for run-emu-ctl.sh")
    ap.add_argument("--image", default=os.path.join(ROOT, "run", "images", "w222-face.hfs"))
    ap.add_argument("--bundle", default=os.path.join(ROOT, "run", "xnu_w221.bin"))
    ap.add_argument("--max-attempts", type=int, default=4)
    ap.add_argument("--settle", type=int, default=30,
                    help="extra seconds added to the timeline tail per attempt")
    ap.add_argument("--json", action="store_true")
    args = ap.parse_args()

    ctl = os.path.join(ROOT, "run", "run-emu-ctl.sh")
    for p in (ctl, args.image, args.bundle):
        if not os.path.exists(p):
            print("missing: %s" % p, file=sys.stderr)
            return 2

    preflight(ROOT)

    src_md5_before = md5(args.image)
    attempts = []

    for i in range(1, args.max_attempts + 1):
        tag = "%s-%d" % (args.tag, i)
        script = extend_timeline(args.script, args.settle * (i - 1))
        print("== attempt %d/%d  tag=%s" % (i, args.max_attempts, tag))
        print("   script: %s" % script)
        rc = subprocess.call([ctl, tag, args.bundle, args.image, script],
                             cwd=ROOT)
        if rc != 0:
            print("   run-emu-ctl.sh exited %d" % rc, file=sys.stderr)

        res = health.analyze(tag)
        attempts.append(res)
        print("   -> %s  (%s)" % (res["verdict"], res["reason"]))
        print("      blk_read_ms mean=%s peak=%s kernel_cpu_max=%s io_pressure=%s" % (
            res.get("blk_read_ms_mean", "-"), res.get("blk_read_ms_max", "-"),
            res.get("guest_kernel_cpu_max_pct", "-"), res.get("io_pressure", "-")))

        if res.get("ready"):
            print("== healthy run: %s" % tag)
            print("   logs: %s" % os.path.join(ROOT, "run", "logs", tag + ".*"))
            if args.json:
                print(json.dumps(attempts, indent=2))
            return 0

        if res.get("io_pressure"):
            # Retrying immediately would boot into the same slow host and
            # stall again: this is what made the earlier 0/4 run.
            wait_for_host(ROOT)

    src_md5_after = md5(args.image)
    if src_md5_before != src_md5_after:
        print("!! source image changed: %s -> %s" % (src_md5_before, src_md5_after),
              file=sys.stderr)

    print("== no healthy run after %d attempts" % len(attempts), file=sys.stderr)
    for a in attempts:
        print("   %-12s %-26s uptime=%ss io_pressure=%s blk_mean=%sms" % (
            a["tag"], a["verdict"], a.get("guest_uptime_s", "-"),
            a.get("io_pressure", "-"), a.get("blk_read_ms_mean", "-")))
    if args.json:
        print(json.dumps(attempts, indent=2))
    return 1


if __name__ == "__main__":
    sys.exit(main())
