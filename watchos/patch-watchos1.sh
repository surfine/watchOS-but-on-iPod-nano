#!/bin/bash
# Make "watchOS 1.0.img" for the iPod nano 7G from Apple's watchOS 1.0 factory image
# OkemoJade12S12130e.M7iPodFactoryOS.dmg. This project does not ship that image: bring your
# own copy. The script checks it, copies it into a new uncompressed HFS+ volume and applies
# the project's changes:
#
#   - single-volume fstab and the /private/var folders the system expects
#   - SwitchBoard is allowed to start on this hardware
#   - launchd starts only the 12 jobs the nano can run (the job list lives in the dyld
#     shared cache, so that is where it is changed)
#   - SwitchBoard opens on its first page (the stored page does not exist on the nano)
#
# Usage:
#   ./patch-watchos1.sh <OkemoJade12S12130e.M7iPodFactoryOS.dmg> [--out <dir>]
#
# Needs macOS and Python 3. About 5 GB free space.
set -euo pipefail

SOURCE_SHA256="883710ede197906979a702dc81274e57a4a0696a286a622a6f8e0575f7f740e7"
SIZE_MB=3000
VOLUME="OkemoJade12S12130e.N31"
KEEP_JOBS=(
    com.apple.SwitchBoard.plist com.apple.hidd.nonui.plist com.apple.notifyd.plist
    com.apple.cfprefsd.xpc.daemon.plist com.apple.configd.plist com.apple.powerd.plist
    com.apple.mobile.keybagd.plist com.apple.syslogd.plist com.apple.securityd.plist
    com.apple.mediaserverd.plist com.apple.mobilegestalt.xpc.plist
    com.apple.factorysupportd.plist
)

here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/.." && pwd)"

src="" out="$PWD/watchos-1.0"
while [ $# -gt 0 ]; do
    case "$1" in
        --out) out="$2"; shift 2 ;;
        -h|--help) sed -n 2,17p "$0"; exit 0 ;;
        -*) echo "unknown argument: $1" >&2; exit 2 ;;
        *) src="$1"; shift ;;
    esac
done

die() { echo "error: $*" >&2; exit 1; }
[ "$(uname)" = Darwin ] || die "this script needs macOS (hdiutil, newfs_hfs, ditto)"
[ -n "$src" ] || die "pass the path to OkemoJade12S12130e.M7iPodFactoryOS.dmg"
[ -f "$src" ] || die "not found: $src"

mkdir -p "$out"
out="$(cd "$out" && pwd)"
work="$out/.work"
img="$out/watchOS 1.0.img"
mkdir -p "$work/src" "$work/dst"

echo "[1/5] checking $(basename "$src")"
[ "$(shasum -a 256 "$src" | cut -d' ' -f1)" = "$SOURCE_SHA256" ] || die "this is not the expected 12S12130e factory image"

srcdev="" dstdev=""
detach() { [ -n "$1" ] && { diskutil unmount "$1" >/dev/null 2>&1 || true; hdiutil detach "$1" >/dev/null 2>&1 || true; }; }
cleanup() { detach "$dstdev"; detach "$srcdev"; rm -rf "$work"; }
trap cleanup EXIT
attach() { hdiutil attach -imagekey diskimage-class=CRawDiskImage -nomount "$1" 2>/dev/null | grep -o '/dev/disk[0-9]*' | head -1; }

# The factory image is HFS-compressed and one folder has no execute bit, so work on a copy.
echo "[2/5] copying the system into a new uncompressed HFS+ image"
cp "$src" "$work/source.hfs"
srcdev=$(attach "$work/source.hfs")
diskutil mount -mountPoint "$work/src" "$srcdev" >/dev/null
restricted=Developer/Library/LaunchDaemons
restricted_mode=$(stat -f '%Lp' "$work/src/$restricted")
chmod u+x "$work/src/$restricted"

rm -f "$img"
truncate -s "${SIZE_MB}m" "$img"
dstdev=$(attach "$img")
newfs_hfs -s -v "$VOLUME" "$dstdev" >/dev/null
diskutil mount -mountPoint "$work/dst" "$dstdev" >/dev/null
for entry in "$work/src/"*; do
    target="$work/dst/${entry##*/}"
    if [ -L "$entry" ]; then
        ln -s "$(readlink "$entry")" "$target"
    else
        ditto --nohfsCompression --nopreserveHFSCompression "$entry" "$target"
    fi
done
chmod "$restricted_mode" "$work/dst/$restricted"
cmp -s "$work/src/sbin/launchd" "$work/dst/sbin/launchd" || die "copy failed"
detach "$srcdev"; srcdev=""

echo "[3/5] applying the nano changes"
d="$work/dst"
plutil -remove LimitLoadFromHardware "$d/System/Library/LaunchDaemons/com.apple.SwitchBoard.plist"
printf '%s\n' '/dev/disk0 / hfs rw,noatime 0 0' > "$d/private/etc/fstab"
mkdir -p "$d/private/var/"{logs,log,run,db,tmp}
chmod 777 "$d/private/var/tmp"
python3 -I "$here/tools/prune_xpcd_jobs.py" "$d" "${KEEP_JOBS[@]}" | sed 's/^/      /'
python3 -I -c 'import plistlib,sys; open(sys.argv[1],"wb").write(plistlib.dumps({"CurrentPage": 0}, fmt=plistlib.FMT_BINARY))' \
    "$d/AppleInternal/Applications/SwitchBoard.app/SwitchBoard-Settings.plist"
sync
detach "$dstdev"; dstdev=""

echo "[4/5] fixing file owners and checking the volume"
python3 -I "$repo/n31/tools/hfs_fix_owners.py" "$img" | tail -1
dstdev=$(attach "$img")
fsck_hfs -fy "$dstdev" >/dev/null
diskutil mount -mountPoint "$work/dst" "$dstdev" >/dev/null
diskutil enableJournal "$work/dst" >/dev/null
detach "$dstdev"; dstdev=""

echo "[5/5] done"
shasum -a 256 "$img"
echo
echo "Put xnu_watchos.bin from the release in $out, then copy both to the nano with:"
echo "  DIST=\"$out\" ./deploy-watchos1.sh"
