#!/usr/bin/env python3
"""Boot the watch until the clock is on screen, without a fixed timeline.

    python3 rebuild/10-boot-ready.py --tag br1 [--image ...] [--seconds 300]

Why this exists
---------------
Two things make a boot stall, and both of them are timing races that a
fixed timeline loses:

1. The crown press that opens the clock was scheduled at a fixed wall
   clock second.  The press is enqueued in the kernel HID queue
   ("IOS7LEO BTN enqueued page=0xc usage=0x40"), but if the Carousel has
   not connected to the HID service yet the event is dropped: the log
   then shows no "[CAP] HID KEY DOWN" and the watch stays on the Apple
   logo forever (measured in w225r and w225s).  A boot that is slow
   because the host is slow loses the race.

2. The host itself can be slow.  The emulated block device answers the
   guest with a synchronous host pread/pwrite, so while the host volume
   is busy the guest's block reads stretch from ~400 ms to ~2000 ms per
   sample window, the guest kernel spins at 90% CPU and the boot never
   reaches the Carousel (measured in healthchk 1-4).

So this driver presses the crown repeatedly until the guest confirms it
arrived, and it reports the host I/O pressure it saw.  It is the
reliability primitive that 07-boot-retry.py drives.

Exit status
-----------
    0  the clock came up
    1  the boot stalled
    2  usage error
"""
import argparse
import importlib.util
import json
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
sys.path.insert(0, HERE)

_spec = importlib.util.spec_from_file_location(
    "boot_health", os.path.join(HERE, "06-boot-health.py"))
health = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(health)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--tag", required=True)
    ap.add_argument("--image", default=os.path.join(ROOT, "run", "images", "w222-face.hfs"))
    ap.add_argument("--bundle", default=os.path.join(ROOT, "run", "xnu_w221.bin"))
    ap.add_argument("--seconds", type=int, default=300)
    ap.add_argument("--press-every", type=int, default=5)
    ap.add_argument("--json", action="store_true")
    args = ap.parse_args()

    ctl = os.path.join(ROOT, "run", "logs", args.tag + ".ctl")
    log = os.path.join(ROOT, "run", "logs", args.tag + ".serial.log")
    for p in (args.image, args.bundle):
        if not os.path.exists(p):
            print("missing: %s" % p, file=sys.stderr)
            return 2

    free = os.statvfs(ROOT)
    free_gib = free.f_bavail * free.f_frsize / (1024.0 ** 3)
    print("== host free space: %.1f GiB" % free_gib)

    proc = subprocess.Popen([os.path.join(ROOT, "run", "run-emu-ctl.sh"),
                             args.tag, args.bundle, args.image,
                             "%d:quit" % args.seconds],
                            cwd=ROOT)

    deadline = time.time() + args.seconds
    last_press = 0.0
    presses = 0
    clock_open = False
    while time.time() < deadline:
        if not os.path.exists(log):
            time.sleep(0.5)
            continue
        with open(log, errors="replace", newline="") as fh:
            raw = fh.read()
        if "enter_clock" in raw or "mvc viewDidAppear" in raw:
            clock_open = True
            break
        now = time.time()
        if now - last_press >= args.press_every:
            last_press = now
            try:
                with open(ctl, "a") as fh:
                    fh.write("BTN 0x40 1" + chr(10) + "BTN 0x40 0" + chr(10))
                presses += 1
            except OSError:
                pass
        time.sleep(0.5)

    # Give the watch time to render the clock.
    settle = min(60, max(0, deadline - time.time()))
    if settle:
        time.sleep(settle)

    try:
        proc.wait(timeout=60)
    except Exception:
        proc.kill()

    res = health.analyze(args.tag)
    res["crown_presses"] = presses
    res["clock_opened"] = clock_open
    print("== verdict: %s (%s)" % (res.get("verdict"), res.get("reason")))
    print("   crown presses: %d, clock opened: %s" % (presses, clock_open))
    print("   blk_read_ms mean=%s peak=%s kernel_cpu_max=%s io_pressure=%s" % (
        res.get("blk_read_ms_mean"), res.get("blk_read_ms_max"),
        res.get("guest_kernel_cpu_max_pct"), res.get("io_pressure")))
    if args.json:
        print(json.dumps(res, indent=2))
    return 0 if res.get("rendered") else 1


if __name__ == "__main__":
    sys.exit(main())
