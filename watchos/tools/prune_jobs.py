#!/usr/bin/env python3
"""Disable most launchd jobs in a mounted watchOS 1.0 factory image.

62 MB of RAM cannot hold the 25 RunAtLoad daemons plus the on-demand ones;
keep only what the SwitchBoard/hidd.nonui render path needs and mark every
other /System/Library/LaunchDaemons plist Disabled so launchd skips it.

Usage: prune_jobs.py <image-root> [--keep LABEL ...] [--dry-run]
"""
import plistlib
import sys
from pathlib import Path

args = sys.argv[1:]
root = Path(args[0])
dry = "--dry-run" in args
extra_keep = []
if "--keep" in args:
    extra_keep = args[args.index("--keep") + 1:]
    args = args[: args.index("--keep")]

KEEP = {
    "com.apple.hidd.nonui",        # HID + com.apple.CARenderServer (render server)
    "com.apple.SwitchBoard",
    "com.apple.notifyd",
    "com.apple.cfprefsd",
    "com.apple.configd",
    "com.apple.powerd",
    "com.apple.mobile.keybagd",
    "com.apple.syslogd",
    "com.apple.launchd",
} | set(extra_keep)

changed, kept, skipped = [], [], []
for plist in sorted((root / "System/Library/LaunchDaemons").glob("*.plist")):
    try:
        job = plistlib.loads(plist.read_bytes())
    except Exception as exc:  # noqa: BLE001 - report and leave the file alone
        skipped.append((plist.name, str(exc)))
        continue
    label = job.get("Label")
    if label in KEEP:
        if job.get("Disabled"):
            job["Disabled"] = False
            if not dry:
                plist.write_bytes(plistlib.dumps(job, fmt=plistlib.FMT_BINARY))
            kept.append(label)
        continue
    if job.get("Disabled") is True:
        continue
    job["Disabled"] = True
    changed.append(label)
    if not dry:
        plist.write_bytes(plistlib.dumps(job, fmt=plistlib.FMT_XML))

print(f"disabled {len(changed)} jobs, kept {len(KEEP)} labels, unparsable {len(skipped)}")
if skipped:
    for name, err in skipped:
        print(f"  skipped {name}: {err}")
