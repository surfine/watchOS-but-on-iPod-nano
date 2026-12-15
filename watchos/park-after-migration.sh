#!/usr/bin/env bash
# park-after-migration.sh <image.hfs>
#
# On an image whose first boot ran the watchOS 2.2.2 data migration (the data
# migrator is enabled and the first boot completed), the launchd jobs the
# migration needed are no longer required: healthd, healthlited and
# identityservicesd. Together they take about 8 MB of the 62 MB of RAM the
# nano reports, and with them running NanoMusic's preload misses the Carousel
# transaction watchdog (medialibraryd is slow to answer, the launch is killed
# after about 65 s).
#
# Run this once on that already-migrated image and boot again. Verified in
# NanoEmu: with the three jobs parked, Music opens its root menu
# (Now Playing / My Music / Playlists) inside the watchdog: tap to menu 9.6 s
# and 27.7 s in two boots, watchdogFiredForTransaction 0.
#
# It edits the image in place. Keep a copy.
set -euo pipefail
img="${1:?image.hfs}"
[ -f "$img" ] || { echo "no image: $img" >&2; exit 1; }
mnt="/private/tmp/n31_park_$$"
mkdir -p "$mnt"
cleanup() { umount "$mnt" >/dev/null 2>&1 || true; rmdir "$mnt" >/dev/null 2>&1 || true; }
trap cleanup EXIT
hdiutil attach -imagekey diskimage-class=CRawDiskImage -mountpoint "$mnt" -noverify "$img" >/dev/null
root="$mnt"
parked="$root/System/Library/N31InactiveJobs/LaunchDaemons"
mkdir -p "$parked"
for j in com.apple.healthd com.apple.healthlited com.apple.identityservicesd; do
    f="$root/System/Library/LaunchDaemons/$j.plist"
    if [ -f "$f" ]; then mv "$f" "$parked/" && echo "parked $j"; fi
done
sync
umount "$mnt"
rmdir "$mnt"
echo "done"
