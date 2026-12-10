#!/usr/bin/env python3
"""Summarise a watchOS-on-nano boot log.

Reads a raw device log (n31_remote.py log) and prints the numbers that decide
whether a boot was healthy and how fast it was:

  * the CPU clock the kernel actually programmed (not what we asked for)
  * the milestone timeline: CAP loaded -> viewDidAppear -> first present
  * CPU load per profiling window (idle / user / kernel)
  * zram compressor state and the compress/decompress churn
  * NAND page-cache hit rate
  * how many frames were actually presented

Every line is attributed to the heartbeat that precedes it, so a milestone
that happens between two heartbeats is reported with the time of the
heartbeat that opened the window.

Usage: analyze-boot.py <log> [<log> ...]
"""
import re
import sys

HB_RE = re.compile(r"\[N31-HB t=(\d+)s\]")
PROF_RE = re.compile(r"\[N31-PROF\] cpu=(\d+)MHz idle:(\d+)% usr:(\d+)% krn:(\d+)%")
PRESENT_RE = re.compile(r"PRESENT-SAMPLE path=(\w+).*nonblack=(\d+)")
NONBLACK_RE = re.compile(r"NONBLACK-PICK swap=(\d+) surf=(\d+) nonblack=(\d+)")
PCACHE_RE = re.compile(r"pcache reads=(\d+) hits=(\d+) \((\d+)% hit\)")
CLOCK_RE = re.compile(r"CPU clock (raised 342 -> (\d+) MHz|at stock 342 MHz|boost rolled back)")
ZRAM_RE = re.compile(r"z=(\d+)/(\d+)\([^)]*?po=(\d+),pi=(\d+)\)")
CAROUSEL_RE = re.compile(r"Carousel:(\d+)%")
FLT_RE = re.compile(r"flt=(\d+)")


def parse(path):
    d = {
        "path": path,
        "t": 0,
        "first_present_t": None,
        "presents": 0,
        "max_nonblack": 0,
        "prof": [],
        "clock": [],
        "milestones": [],
        "pcache": None,
        "zram": [],
        "heap_min": 0,
        "heap_first": None,
        "zram_po": 0,
        "zram_pi": 0,
        "zram_stored": 0,
        "carousel": [],
        "flt_sum": 0,
        "flt_n": 0,
        "t_first": 0,
        "t_last": 0,
    }
    with open(path, "r", errors="replace") as f:
        for line in f:
            m = HB_RE.search(line)
            if m:
                d["t"] = int(m.group(1))
                if d["t_last"] == 0:
                    d["t_first"] = d["t"]
                d["t_last"] = d["t"]
            m = PROF_RE.search(line)
            if m:
                d["prof"].append((int(m.group(1)), int(m.group(2)),
                                  int(m.group(3)), int(m.group(4))))
            m = PRESENT_RE.search(line)
            if m:
                d["presents"] += 1
                if d["first_present_t"] is None:
                    d["first_present_t"] = d["t"]
                d["max_nonblack"] = max(d["max_nonblack"], int(m.group(2)))
            m = NONBLACK_RE.search(line)
            if m:
                d["max_nonblack"] = max(d["max_nonblack"], int(m.group(3)))
            m = PCACHE_RE.search(line)
            if m:
                d["pcache"] = (int(m.group(1)), int(m.group(2)), int(m.group(3)))
            m = CLOCK_RE.search(line)
            if m:
                d["clock"].append(m.group(0).strip())
            m = ZRAM_RE.search(line)
            if m:
                d["zram_stored"] = int(m.group(1))
                d["zram_po"] = int(m.group(3))
                d["zram_pi"] = int(m.group(4))
            m = CAROUSEL_RE.search(line)
            if m:
                d["carousel"].append(int(m.group(1)))
            m = FLT_RE.search(line)
            if m:
                d["flt_sum"] += int(m.group(1))
                d["flt_n"] += 1
            if "N31ZP:" in line:
                d["zram"].append(line.strip())
            for tag in ("[CAP] loaded", "[CAP] mvc viewDidAppear",
                        "started render worker thread"):
                if tag in line:
                    d["milestones"].append((d["t"], line.strip()))
            m = re.search(r"free=(\d+)", line)
            if m and "[N31-HB" in line:
                free = int(m.group(1))
                if d["heap_first"] is None:
                    d["heap_first"] = free
                    d["heap_min"] = free
                else:
                    d["heap_min"] = min(d["heap_min"], free)
    return d


def report(d):
    out = []
    a = out.append
    a("=== %s ===" % d["path"])
    if d["clock"]:
        for c in d["clock"]:
            a("  clock: %s" % c)
    else:
        a("  clock: (no clock line in this log)")
    if d["prof"]:
        a("  N31-PROF reports: %d MHz" % d["prof"][0][0])
    a("")
    a("  milestones:")
    for t, s in d["milestones"]:
        a("    t=%-4ds %s" % (t, s))
    if d["first_present_t"] is not None:
        a("    first PRESENT-SAMPLE in heartbeat bucket %d-%ds"
          % (d["first_present_t"], d["first_present_t"] + 10))
    a("")
    if d["prof"]:
        n = len(d["prof"])
        ai = sum(p[1] for p in d["prof"]) // n
        au = sum(p[2] for p in d["prof"]) // n
        ak = sum(p[3] for p in d["prof"]) // n
        a("  CPU load over %d windows: idle %d%%  user %d%%  kernel %d%%"
          % (n, ai, au, ak))
        a("    free pages: first %d, lowest %d" % (d["heap_first"], d["heap_min"]))
    a("")
    a("  zram:")
    for z in d["zram"]:
        a("    %s" % z)
    if d["carousel"]:
        a("    Carousel share of user CPU: avg %d%% over %d samples"
          % (sum(d["carousel"]) // len(d["carousel"]), len(d["carousel"])))
    if d["flt_n"]:
        a("    page faults per window: avg %d over %d windows"
          % (d["flt_sum"] // d["flt_n"], d["flt_n"]))
    if d["zram_po"]:
        a("    zram churn: pageouts=%d pageins=%d (pages stored=%d)"
          % (d["zram_po"], d["zram_pi"], d["zram_stored"]))
    a("")
    if d["pcache"]:
        r, h, pct = d["pcache"]
        a("  NAND pcache: reads=%d hits=%d (%d%% hit)" % (r, h, pct))
    a("  frames presented: %d   max nonblack pixels: %d"
      % (d["presents"], d["max_nonblack"]))
    a("")
    return out


def compare(ds):
    out = []
    a = out.append
    a("=== comparison ===")
    hdr = "  %-26s" % "metric"
    for d in ds:
        hdr += "%-24s" % d["path"].split("/")[-1]
    a(hdr)
    win = "  %-26s" % "log window (s)"
    for d in ds:
        win += "%-24s" % ("%d-%d" % (d["t_first"], d["t_last"]))
    a(win)
    a("  rows marked (W) are only comparable over the SAME window")
    a("  first present is a heartbeat bucket (10 s resolution), not an exact second")
    rows = []
    rows.append(("clock (MHz)", [
        (str(d["prof"][0][0]) if d["prof"] else "-") for d in ds]))
    rows.append(("first present bucket (s)", [
        ("%d-%d" % (d["first_present_t"], d["first_present_t"] + 10)
         if d["first_present_t"] is not None else "-") for d in ds]))
    rows.append(("avg idle %", [
        (str(sum(p[1] for p in d["prof"]) // len(d["prof"])) if d["prof"] else "-")
        for d in ds]))
    rows.append(("avg user %", [
        (str(sum(p[2] for p in d["prof"]) // len(d["prof"])) if d["prof"] else "-")
        for d in ds]))
    rows.append(("avg kernel %", [
        (str(sum(p[3] for p in d["prof"]) // len(d["prof"])) if d["prof"] else "-")
        for d in ds]))
    # Rows marked (W) depend on how long the log was captured.  They are only
    # comparable between logs captured over the SAME window; the tool prints the
    # window each log covers so a mismatch is visible instead of silently wrong.
    rows.append(("NAND pcache hit % (W)", [
        (str(d["pcache"][2]) if d["pcache"] else "-") for d in ds]))
    rows.append(("frames presented (W)", [str(d["presents"]) for d in ds]))
    rows.append(("Carousel avg % (W)", [
        (str(sum(v for v in d["carousel"]) // len(d["carousel"]))
         if d["carousel"] else "-") for d in ds]))
    rows.append(("zram pageouts (W)", [str(d["zram_po"]) if d["zram_po"] else "-"
                              for d in ds]))
    rows.append(("zram pageins (W)", [str(d["zram_pi"]) if d["zram_pi"] else "-"
                             for d in ds]))
    for name, vals in rows:
        line = "  %-26s" % name
        for v in vals:
            line += "%-24s" % v
        a(line)
    a("")
    return out


def main():
    if len(sys.argv) < 2:
        sys.exit("usage: analyze-boot.py <log> [<log> ...]")
    ds = [parse(p) for p in sys.argv[1:]]
    for d in ds:
        for line in report(d):
            print(line)
    if len(ds) > 1:
        for line in compare(ds):
            print(line)


if __name__ == "__main__":
    main()
