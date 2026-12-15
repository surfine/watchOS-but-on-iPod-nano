#!/usr/bin/env python3
"""Set the Carousel prelauncher switch in a mounted watchOS 2.2.2 image.

Usage (image must already be mounted):
    python3 24-set-carousel-prelauncher.py /Volumes/<volume>        # disable
    python3 24-set-carousel-prelauncher.py /Volumes/<volume> --on   # restore

This edits only:
  /private/var/mobile/Library/Preferences/com.apple.Carousel.plist
and sets DisablePrelauncher / PrelauncherDisabled to True (or False with --on).
"""
import os
import plistlib
import sys

KEY = "private/var/mobile/Library/Preferences/com.apple.Carousel.plist"


def main():
    args = [a for a in sys.argv[1:]]
    on = "--on" in args
    paths = [a for a in args if a != "--on"]
    if len(paths) != 1:
        print(__doc__, file=sys.stderr)
        return 2
    p = os.path.join(paths[0], KEY)
    if not os.path.isfile(p):
        print("missing " + p, file=sys.stderr)
        return 1
    with open(p, "rb") as f:
        d = plistlib.load(f)
    d["DisablePrelauncher"] = not on
    d["PrelauncherDisabled"] = not on
    with open(p, "wb") as f:
        plistlib.dump(d, f, fmt=plistlib.FMT_BINARY, sort_keys=False)
    print("DisablePrelauncher=%s PrelauncherDisabled=%s %s" % (
        d["DisablePrelauncher"], d["PrelauncherDisabled"], p))
    return 0


if __name__ == "__main__":
    sys.exit(main())
