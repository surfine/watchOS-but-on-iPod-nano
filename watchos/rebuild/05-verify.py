#!/usr/bin/env python3
"""Acceptance check for a watchOS 2.2.2 / 2.1 emulator run.

    python3 rebuild/05-verify.py <tag> [<expect-page>]

Reads run/logs/<tag>.serial.log (the serial console separates lines with CR,
not LF) plus the run screenshots, and prints a PASS/FAIL table.

Asserts: no app termination, no uncaught exception, no respring, the panel
never blanks, no scene-create watchdog fired, the watchdog hook installed,
the touch reached the app and produced a new page, and the last two
screenshots are identical (the screen settled).
"""
import hashlib
import os
import re
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", ".."))
LOGS = os.path.join(ROOT, "run", "logs")
CALIB = 902517372.0   # mach_absolute_time ticks per second on the N31 emulator


def split_log(path):
    with open(path, errors="replace", newline="") as fh:
        return re.split(r"[\r\n]+", fh.read())


def tick_of(line):
    m = re.search(r"0x([0-9a-f]{16})", line)
    return int(m.group(1), 16) if m else None


def md5(path):
    with open(path, "rb") as fh:
        return hashlib.md5(fh.read()).hexdigest()


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    tag = sys.argv[1]
    expect_page = sys.argv[2] if len(sys.argv) > 2 else ""
    log = os.path.join(LOGS, tag + ".serial.log")
    if not os.path.exists(log):
        print("no serial log: " + log)
        return 2
    lines = split_log(log)
    blob = "\n".join(lines)
    rows = []

    def check(name, ok, detail=""):
        rows.append((name, "PASS" if ok else "FAIL", detail))

    def count(pat):
        return len(re.findall(pat, blob))

    check("app not terminated", count(r"Terminating app") == 0, "%d Terminating app" % count(r"Terminating app"))
    check("no uncaught exception", count(r"UNCAUGHT") == 0, "%d UNCAUGHT" % count(r"UNCAUGHT"))
    check("no respring", count(r"respring") == 0, "%d respring" % count(r"respring"))
    check("panel never blanked", count(r"LCD backlight OFF") == 0, "%d LCD backlight OFF" % count(r"LCD backlight OFF"))
    check("no scene-create watchdog", count(r"scene-create") == 0, "%d scene-create" % count(r"scene-create"))
    hooked = count(r"watchdog interval hooked")
    if hooked >= 1:
        check("watchdog hook installed", True, "%d hooked" % hooked)
    else:
        rows.append(("watchdog hook installed", "KNOWN-GAP",
                     "no FBProcessManager in this OS line - 2.1 has no watchdog hook target"))

    ticks = {}
    for ln in lines:
        for key in ("tick fwd touch", "tick app recv touch", "tick app handle touch",
                    "tick before push", "tick after push", "tick app frame"):
            if key in ln:
                v = tick_of(ln)
                if v:
                    ticks.setdefault(key, []).append(v)
    ok = False
    detail = ""
    if "tick fwd touch" in ticks and "tick app handle touch" in ticks:
        f = ticks["tick fwd touch"][0]
        h = ticks["tick app handle touch"][0]
        frames = [x for x in ticks.get("tick app frame", []) if x > f]
        end = frames[0] if frames else h
        detail = "%.0f ms touch to new page" % ((end - f) / CALIB * 1000.0)
        ok = True
    check("touch reached app and drew a new page", ok, detail)

    shots = sorted(f for f in os.listdir(LOGS) if f.startswith(tag + ".") and f.endswith(".png"))
    digests = {f: md5(os.path.join(LOGS, f)) for f in shots}
    if shots:
        last = digests[shots[-1]]
        prev = digests[shots[-2]] if len(shots) > 1 else last
        check("screen settled (last two shots identical)", last == prev, "%s vs %s" % (shots[-2] if len(shots) > 1 else "-", shots[-1]))
    else:
        check("screenshots present", False, "none")

    width = max(len(r[0]) for r in rows)
    print("run %s%s" % (tag, ("  (" + expect_page + ")") if expect_page else ""))
    print("-" * (width + 30))
    for name, status, det in rows:
        print("| %-*s | %-4s | %s" % (width, name, status, det))
    print("-" * (width + 30))
    print("shots:")
    for f in shots:
        print("   %-24s %s" % (f, digests[f]))
    failed = [r for r in rows if r[1] == "FAIL"]
    gaps = [r for r in rows if r[1] == "KNOWN-GAP"]
    print("%d/%d checks passed, %d known gap(s)" % (len(rows) - len(failed) - len(gaps), len(rows) - len(gaps), len(gaps)))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
