#!/usr/bin/env python3
"""Boot health check for a watchOS emulator run.

    python3 rebuild/06-boot-health.py <tag> [<tag> ...]

Answers one question per run: did the watch actually reach a rendered
screen, or did it stall before the first frame?

Why this exists
---------------
Boots were failing at random and each failure had to be diagnosed by hand
from a serial log.  The failure turned out to be a single missing step:
the Carousel never reaches -[CSLUIMainViewController viewDidAppear:], so
the shim's render worker never starts and the panel stays on the Apple
logo.  The serial log proves it:

    healthy run   "mvc viewDidAppear self=..." -> "started render worker
                  thread" -> "rws enter" -> "NONBLACK-PICK"  (screen shows)
    stalled run   (none of those)                            (Apple logo)

The Apple logo is NOT a black screen, so "the screenshot is small" is not
a usable signal: the logo shot and the logo-only runs are byte-identical
(2165 bytes, md5 724bce73a9...), and even a HEALTHY run shows the logo
at 130 s and only shows the clock later.  The usable signal is the
kernel-side NONBLACK-PICK marker, which is emitted only when a non-black
surface reaches the panel.

Exit status
-----------
    0  every run is HEALTHY
    1  at least one run is not healthy
    2  usage error / missing log

The verdict is printed per run and as a JSON object per run, so the
retry driver (07-boot-retry.py) and the regression suite (08-regress.py)
can both consume it.
"""
import hashlib
import json
import os
import re
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", ".."))
LOGS = os.path.join(ROOT, "run", "logs")

# The Apple logo shot.  A run that only ever shows this has not rendered
# the watch UI; it is the exact image a healthy run shows before the
# clock appears, so it marks "not ready yet", never "healthy".
LOGO_MD5 = "724bce73a9"

# A healthy run reaches -[CSLUIMainViewController viewDidAppear:] at 60-90 s
# of guest uptime (measured across w224j, w224k, w225a, w225c, w225d, w225h,
# w225q).  A run that was killed earlier than this cannot be judged: it was
# cut off before it had the chance to fail.  Runs below this uptime are
# reported but excluded from the stall statistics by 08-regress.py.
OBSERVATION_MIN_UPTIME = 150


def split_log(path):
    """The serial console separates lines with CR, not LF."""
    with open(path, errors="replace", newline="") as fh:
        raw = fh.read()
    return [l for l in re.split(r"[\r\n]+", raw) if l.strip()]


def md5(path):
    h = hashlib.md5()
    with open(path, "rb") as fh:
        while True:
            b = fh.read(1 << 20)
            if not b:
                break
            h.update(b)
    return h.hexdigest()


def guest_uptime(lines):
    """Last N31-HB t=Ns heartbeat, i.e. guest seconds since boot."""
    up = 0
    for l in lines:
        m = re.search(r"N31-HB t=(\d+)s", l)
        if m:
            up = max(up, int(m.group(1)))
    return up


def first_index(lines, needle):
    for i, l in enumerate(lines):
        if needle in l:
            return i
    return None


def analyze(tag):
    log = os.path.join(LOGS, tag + ".serial.log")
    if not os.path.exists(log):
        return {"tag": tag, "verdict": "NO-LOG", "detail": "no serial log: " + log}

    lines = split_log(log)
    blob = "\n".join(lines)

    counts = {
        # IOS7LAB remap64 is the kernel's mach_vm_remap entry. A healthy boot
        # makes exactly 16 of them (the Carousel mapping its IOSurface
        # memory); a stalled boot makes none, because the Carousel never
        # reaches the point of creating a surface. It is therefore the
        # earliest reliable sign of a stall, long before the run ends.
        "remap64": blob.count("IOS7LAB remap64"),
        "nonblack_pick": blob.count("NONBLACK-PICK"),
        "rws_enter": blob.count("rws enter"),
        "mvc_view_did_appear": blob.count("mvc viewDidAppear"),
        "worker_started": blob.count("started render worker thread"),
        "worker_beat": blob.count("worker beat"),
        "lcd_present": blob.count("LCD-PRESENT"),
        "uncaught": blob.count("UNCAUGHT"),
        "terminating_app": blob.count("Terminating app"),
        "backlight_off": blob.count("LCD backlight OFF"),
        "respring": blob.count("respring"),
        "scene_create": blob.count("scene-create"),
        # The crown press that opens the clock is enqueued in the kernel HID
        # queue ("IOS7LEO BTN enqueued page=0xc usage=0x40").  If it was
        # enqueued and the Carousel never received it ("[CAP] HID KEY DOWN"
        # is the shim's confirmation), the press was dropped: the Carousel
        # had not connected to the HID service yet.  That is a different
        # cause from host I/O pressure and it has its own fix (the press is
        # repeated, and the face renderer brings the clock up itself).
        "btn_enqueued": blob.count("BTN enqueued page=0xc usage=0x40"),
        "hid_key_down": blob.count("HID KEY DOWN"),
    }
    uptime = guest_uptime(lines)

    shots = sorted(f for f in os.listdir(LOGS)
                   if f.startswith(tag + ".") and f.endswith(".png"))
    shot_info = []
    for f in shots:
        p = os.path.join(LOGS, f)
        shot_info.append({"file": f, "bytes": os.path.getsize(p),
                          "md5": md5(p), "logo": md5(p).startswith(LOGO_MD5)})

    # The single decisive marker: the kernel only logs NONBLACK-PICK when a
    # non-black surface reaches the panel.
    rendered = counts["nonblack_pick"] > 0

    if rendered:
        verdict = "HEALTHY"
        reason = "%d non-black surfaces presented" % counts["nonblack_pick"]
    elif counts["mvc_view_did_appear"] == 0:
        verdict = "STALLED-BEFORE-MAIN-VC"
        reason = ("Carousel never reached -[CSLUIMainViewController viewDidAppear:], "
                  "so the render worker never started (logo only)")
    elif counts["worker_started"] == 0:
        verdict = "STALLED-AFTER-MAIN-VC"
        reason = "main VC appeared but the render worker never started"
    else:
        verdict = "STALLED-IN-RENDER"
        reason = "render worker started but never produced a frame"

    # A drop of the crown press is its own failure mode: the event reached
    # the kernel but never the Carousel.
    if (not rendered and counts["btn_enqueued"] and not counts["hid_key_down"]):
        verdict = "STALLED-PRESS-DROPPED"
        reason = ("the crown press was enqueued %d times but never reached "
                  "the Carousel (HID service not connected yet)"
                  % counts["btn_enqueued"])

    # A run cut short by its own script (the "quit" fired before the boot
    # finished) is a different failure from a genuine stall, and it must not
    # be counted as one.
    truncated = False
    if not rendered and uptime and uptime < 60:
        truncated = True
        verdict = "TRUNCATED-BY-SCRIPT"
        reason = "guest only reached %ds uptime; the run was cut short" % uptime

    # The observation window: a run that ended before a healthy run would
    # have shown its main view controller cannot be called a stall, because
    # it was never given the chance to get there.
    observation_complete = uptime >= OBSERVATION_MIN_UPTIME

    # Where the shim got loaded, as a line index in the serial log. In a
    # healthy boot the Carousel loads the shim early (around line 224-236);
    # in a stalled boot it loads late (295-365). This is a symptom of the
    # same thing, not a criterion: w225q loaded at line 300 and still came
    # up fine, so this is reported for context only.
    shim_loaded_at = None
    for i, l in enumerate(lines):
        if "loaded v73" in l:
            shim_loaded_at = i
            break

    # How much the guest was actually doing, measured as serial log lines
    # per guest second. A healthy boot runs the compositor loop and prints
    # 30-68 lines per guest second (the surface lookups and LCD presents).
    # A stalled boot prints 2.6-3.4, because that loop never starts. This
    # separates "still booting" from "stuck": a run that is merely slow
    # still has a high rate once it gets going.
    hb_idx = []
    for i, l in enumerate(lines):
        m = re.search(r"N31-HB t=(\d+)s", l)
        if m:
            hb_idx.append((i, int(m.group(1))))
    activity = None
    if len(hb_idx) >= 2:
        i0, t0 = hb_idx[0]
        i1, t1 = hb_idx[-1]
        if t1 > t0:
            activity = (i1 - i0) / float(t1 - t0)

    # Host I/O pressure, seen from inside the guest.
    #
    # The kernel-side block statistics print the wall time spent in block
    # reads for every sample window ("blk_r=326(1344K,3173ms)").  A healthy
    # boot keeps that latency in the low hundreds of milliseconds; a
    # stalled boot sits above 1000 ms for the whole run and the guest
    # kernel burns 80-90% of its CPU waiting for the disk, because the
    # emulated block device answers with a synchronous host pread/pwrite.
    #
    # This is what separates "the guest is broken" from "the host was too
    # slow": the four consecutive stalls measured on 2026-12-09 (healthchk
    # 1-4) all ran while the host volume was still reclaiming 29 GB and
    # re-indexing, and every one of them shows this signature.
    blk_r_ms = []
    kernel_pct = []
    for l in lines:
        m = re.search(r"blk_r=\d+\(\d+K,(\d+)ms\)", l)
        if m:
            blk_r_ms.append(int(m.group(1)))
        m2 = re.search(r"idle:\d+% usr:\d+% krn:(\d+)%", l)
        if m2:
            kernel_pct.append(int(m2.group(1)))
    blk_r_max = max(blk_r_ms) if blk_r_ms else None
    blk_r_mean = int(sum(blk_r_ms) / len(blk_r_ms)) if blk_r_ms else None
    kernel_cpu_max = max(kernel_pct) if kernel_pct else None
    # The mean separates the two populations cleanly: a healthy boot reads
    # at ~400 ms per sample window, a stalled one at ~1800 ms.  The peak
    # alone does not (the first sample window of a healthy boot is slow
    # too, because the caches are cold).
    io_pressure = bool(blk_r_ms) and blk_r_mean >= 800
    if io_pressure and verdict.startswith("STALLED"):
        reason += (" (host I/O pressure: block read latency mean %d ms, "
                   "peak %d ms, guest kernel up to %d%% CPU)"
                   % (blk_r_mean, blk_r_max, kernel_cpu_max or 0))

    errors = []
    if counts["uncaught"]:
        errors.append("%d UNCAUGHT" % counts["uncaught"])
    if counts["terminating_app"]:
        errors.append("%d Terminating app" % counts["terminating_app"])
    if counts["backlight_off"]:
        errors.append("%d LCD backlight OFF" % counts["backlight_off"])
    if counts["respring"]:
        errors.append("%d respring" % counts["respring"])
    if counts["scene_create"]:
        errors.append("%d scene-create" % counts["scene_create"])

    return {
        "tag": tag,
        "verdict": verdict,
        # "rendered" says the watch reached a real screen. "clean" says
        # nothing errored on the way. A run can render and still carry
        # exceptions (the known valueForKey: probe killed Carousel fifteen
        # times in w225f/w225n yet the screen still came up), so the two
        # are reported separately instead of being collapsed.
        "rendered": rendered,
        "clean": not errors,
        "reason": reason,
        "truncated_by_script": truncated,
        "observation_complete": observation_complete,
        "guest_uptime_s": uptime,
        "serial_lines": len(lines),
        "shim_loaded_at_line": shim_loaded_at,
        # A healthy boot makes 16 remap64 calls; a stalled one makes none.
        # The count therefore predicts the stall before the run is over.
        "stall_predicted": (not rendered) and counts["remap64"] == 0,
        "activity_lines_per_guest_s": round(activity, 1) if activity else None,
        # Host-side pressure indicators: a run that is going to stall
        # shows them long before the run is over.
        "blk_read_ms_max": blk_r_max,
        "blk_read_ms_mean": blk_r_mean,
        "guest_kernel_cpu_max_pct": kernel_cpu_max,
        "io_pressure": io_pressure,
        "counts": counts,
        "errors": errors,
        "shots": shot_info,
        "ready": rendered and not errors,
    }


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    results = []
    for tag in argv[1:]:
        res = analyze(tag)
        results.append(res)
        c = res["counts"]
        print("%-8s %-24s %s" % (res["tag"], res["verdict"], res["reason"]))
        print("         blk_read_ms max=%s mean=%s kernel_cpu_max=%s io_pressure=%s" % (
            res.get("blk_read_ms_max", "-"), res.get("blk_read_ms_mean", "-"),
            res.get("guest_kernel_cpu_max_pct", "-"), res.get("io_pressure", "-")))
        print("         uptime=%ss lines=%d NONBLACK=%d remap64=%d rws=%d mvcVC=%d worker=%d shim@line=%s activity=%s/s" % (
            res.get("guest_uptime_s", "-"), res.get("serial_lines", 0),
            c.get("nonblack_pick", 0), c.get("remap64", 0),
            c.get("rws_enter", 0),
            c.get("mvc_view_did_appear", 0), c.get("worker_started", 0),
            res.get("shim_loaded_at_line", "-"),
            res.get("activity_lines_per_guest_s", "-")))
        for s in res.get("shots", []):
            print("         shot %-22s %7dB %s%s" % (
                s["file"], s["bytes"], s["md5"][:10],
                "  <- apple logo" if s["logo"] else ""))
        if res.get("errors"):
            print("         ERRORS: " + "; ".join(res["errors"]))
        if res.get("rendered") and res.get("errors"):
            print("         NOTE: rendered the screen despite the errors above")
    if "--json" in argv:
        print(json.dumps(results, indent=2))
    bad = [r for r in results if not r.get("ready")]
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
