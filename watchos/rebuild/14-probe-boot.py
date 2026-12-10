#!/usr/bin/env python3
"""Boot one read-only probe-mode image and collect its evidence.

    python3 rebuild/14-probe-boot.py --tag pst1 --image run/images/probeimg.hfs \
            --mode stylename [--seconds 600] [--shots]

Why this exists
--------------
The shim reads /var/mobile/n31_probe inside the guest and takes over in
seed_watch_faces() before anything that could build a face, enable addable
faces or restore the library.  One boot answers one question:

    stylename  does the read-only name -> style / name -> index lookup
               create a face or change the library?  (library state is
               recorded before and after)
    viewtree   what is the real view hierarchy of the clock, with frames?
    seq        one boot that switches between the library's own faces and
               then adopts freshly built face objects, recording identity,
               class, style, configuration, view tree and GL state

This driver only starts the emulator, keeps the crown press coming until the
clock is up, photographs every "[SEQ] ready <step>" marker and leaves the raw
serial log in run/logs/<tag>.serial.log.

Exit status
----------
    0  the probe reported that it finished
    1  it did not
    2  usage error
"""
import argparse
import hashlib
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

MARKERS = ("[MODE]", "[LS]", "[VT]", "[SEQ]", "[MF]", "[LIBF]", "[NAME]", "[STYLEOF]",
           "[GL]", "[FR]", "[FACE]", "[CAP] face style", "[CAP] enter_clock")

DONE = {
    "stylename": "[MODE] stylename done",
    "viewtree": "[MODE] viewtree done",
    "seq": "[SEQ] sequence complete",
    "makeface": "[MF] makeface complete",
}


def md5(path):
    h = hashlib.md5()
    with open(path, "rb") as fh:
        h.update(fh.read())
    return h.hexdigest()


def screendump(tag, path):
    subprocess.run(["python3", "-I", os.path.join(ROOT, "run", "qmp.py"), tag,
                    "screendump", '{"filename":"%s","format":"png"}' % path],
                   cwd=ROOT, capture_output=True)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--tag", required=True)
    ap.add_argument("--image", required=True)
    ap.add_argument("--mode", required=True, choices=sorted(DONE))
    ap.add_argument("--bundle", default=os.path.join(ROOT, "run", "xnu_w221.bin"))
    ap.add_argument("--out", default=os.path.join(ROOT, "run", "faces"))
    ap.add_argument("--seconds", type=int, default=600)
    ap.add_argument("--shots", action="store_true",
                    help="photograph every [SEQ]/[MF] ready step")
    ap.add_argument("--quiet", action="store_true")
    args = ap.parse_args()

    os.makedirs(args.out, exist_ok=True)
    ctl = os.path.join(ROOT, "run", "logs", args.tag + ".ctl")
    log = os.path.join(ROOT, "run", "logs", args.tag + ".serial.log")
    for p in (ctl, log):
        if os.path.exists(p):
            os.remove(p)
    open(ctl, "w").write("")

    script = "%d:quit" % (args.seconds - 5)
    proc = subprocess.Popen([os.path.join(ROOT, "run", "run-emu-ctl.sh"),
                             args.tag, args.bundle, args.image, script],
                            cwd=ROOT)

    ready_re = re.compile(r"\[(?:SEQ|MF)\] ready (\S+)")
    done_marker = DONE[args.mode]
    seen = {}
    seen_bytes = 0
    last_press = 0.0
    deadline = time.time() + args.seconds
    finished = False

    while time.time() < deadline:
        if not os.path.exists(log):
            time.sleep(1.0)
            continue
        with open(log, errors="replace", newline="") as fh:
            raw = fh.read()
        if len(raw) != seen_bytes:
            seen_bytes = len(raw)
            if not args.quiet:
                for line in re.split(r"[\r\n]+", raw):
                    if any(m in line for m in MARKERS):
                        print(line[:220], flush=True)
        if done_marker in raw:
            finished = True
        for m in ready_re.finditer(raw):
            step = m.group(1)
            if step in seen or not args.shots:
                continue
            path = os.path.join(args.out, "%s-%s.png" % (args.tag, step))
            time.sleep(3.0)
            screendump(args.tag, path)
            if os.path.exists(path):
                seen[step] = md5(path)
                print("  photographed %-24s %s" % (step, seen[step][:12]), flush=True)
            else:
                print("  screenshot failed for %s" % step, flush=True)
        if finished:
            # give the compositor a moment, then stop
            time.sleep(4.0)
            break
        now = time.time()
        if now - last_press > 2.0 and "enter_clock" not in raw:
            last_press = now
            try:
                with open(ctl, "a") as fh:
                    fh.write("BTN 0x40 1" + chr(10) + "BTN 0x40 0" + chr(10))
            except OSError:
                pass
        time.sleep(0.5)

    try:
        proc.wait(timeout=60)
    except Exception:
        proc.kill()
    subprocess.run(["pkill", "-f", "[q]emu-system-arm"], capture_output=True)

    res = health.analyze(args.tag)
    print("== mode %s finished: %s" % (args.mode, "yes" if finished else "no"))
    print("== shots: %d" % len(seen))
    for k in sorted(seen):
        print("   %-24s %s" % (k, seen[k]))
    print("== boot health: %s (%s)" % (res["verdict"], res["reason"]))
    return 0 if finished else 1


if __name__ == "__main__":
    sys.exit(main())
