#!/bin/bash
# Make "Sightglass.img" for the iPod nano 7G from Apple's internal build 12S34501f, which runs
# Sightglass, Apple's factory diagnostics app. This project does not ship that build: bring
# your own copy of 12s34501f.tar. The script checks it, unpacks it into a new 4 GB HFS+ volume
# and applies the project's changes:
#
#   - single-volume fstab; the restore log is moved so the first boot is a normal one
#   - the dyld shared cache gets its pre-applied slide removed, so it maps at boot
#   - launchd gets the extension cache stub it requires (sdk.dylib, from the release)
#   - Sightglass starts at boot with the project's audio stand-in (libn31ui.dylib)
#   - sgkick, a small helper that asks launchd to start Sightglass
#
# Usage:
#   ./patch-sightglass.sh <12s34501f.tar> --assets <dir> [--out <dir>]
#
# <dir> holds libn31ui.dylib, sgkick and sdk.dylib from the Sightglass release.
# Needs macOS and Python 3. About 9 GB free space.
set -euo pipefail

SOURCE_SHA256="37d8553c02bbb7ceb186d7702adc949582bff7c3c6aec0c253b67d16ec70ea4a"
CACHE_MD5_AFTER="a5eb7b7121bd50b00a87580519e9ce1b"
SIZE_MB=4096
VOLUME="WatchOS8.2.12S34501f.N31"

here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/.." && pwd)"

src="" assets="" out="$PWD/sightglass"
while [ $# -gt 0 ]; do
    case "$1" in
        --assets) assets="$2"; shift 2 ;;
        --out) out="$2"; shift 2 ;;
        -h|--help) sed -n 2,18p "$0"; exit 0 ;;
        -*) echo "unknown argument: $1" >&2; exit 2 ;;
        *) src="$1"; shift ;;
    esac
done

die() { echo "error: $*" >&2; exit 1; }
[ "$(uname)" = Darwin ] || die "this script needs macOS (hdiutil, newfs_hfs)"
[ -n "$src" ] && [ -f "$src" ] || die "pass the path to 12s34501f.tar"
[ -n "$assets" ] || die "pass --assets <dir> with libn31ui.dylib, sgkick and sdk.dylib"
for f in libn31ui.dylib sgkick sdk.dylib; do [ -f "$assets/$f" ] || die "missing $assets/$f"; done

mkdir -p "$out"
out="$(cd "$out" && pwd)"
work="$out/.work"
img="$out/Sightglass.img"
mkdir -p "$work/dst"

echo "[1/5] checking $(basename "$src")"
[ "$(shasum -a 256 "$src" | cut -d' ' -f1)" = "$SOURCE_SHA256" ] || die "this is not the expected 12s34501f.tar"

dev=""
detach() { [ -n "$1" ] && { diskutil unmount "$1" >/dev/null 2>&1 || true; hdiutil detach "$1" >/dev/null 2>&1 || true; }; }
cleanup() { detach "$dev"; rm -rf "$work"; }
trap cleanup EXIT

echo "[2/5] unpacking the system into a new 4 GB HFS+ image"
rm -f "$img"
truncate -s "${SIZE_MB}m" "$img"
dev=$(hdiutil attach -imagekey diskimage-class=CRawDiskImage -nomount "$img" 2>/dev/null | grep -o '/dev/disk[0-9]*' | head -1)
newfs_hfs -s -v "$VOLUME" "$dev" >/dev/null
diskutil mount -mountPoint "$work/dst" "$dev" >/dev/null
d="$work/dst"
# Device nodes under /dev cannot be created by a normal user; the kernel mounts devfs there.
(cd "$d" && tar -xf "$src" 2>/dev/null) || true
[ -f "$d/AppleInternal/Diags/Sightglass/Sightglass.app/Sightglass" ] || die "unpacking failed"

echo "[3/5] applying the nano changes"
printf '%s\n' '/dev/disk0 / hfs rw,noatime 0 0' > "$d/private/etc/fstab"
# The tar was taken from a watch that had just been restored. While this log is in
# /private/var/MobileSoftwareUpdate the system treats the boot as the first one after a
# restore and does not start Sightglass. Move it where the system itself moves it.
if [ -f "$d/private/var/MobileSoftwareUpdate/restore.log" ]; then
    mkdir -p "$d/private/var/mobile/MobileSoftwareUpdate"
    cat "$d/private/var/MobileSoftwareUpdate/restore.log" >> "$d/private/var/mobile/MobileSoftwareUpdate/restore.log"
    rm "$d/private/var/MobileSoftwareUpdate/restore.log"
fi
cache="$d/System/Library/Caches/com.apple.dyld/dyld_shared_cache_armv7k"
python3 -I "$here/tools/unslide_dsc_12s34501f.py" "$cache" | sed 's/^/      /'
[ "$(md5 -q "$cache")" = "$CACHE_MD5_AFTER" ] || die "the shared cache did not come out as expected"
mkdir -p "$d/System/Library/Caches/com.apple.xpc"
install -m 644 "$assets/sdk.dylib" "$d/System/Library/Caches/com.apple.xpc/sdk.dylib"
install -m 755 "$assets/libn31ui.dylib" "$d/usr/lib/libn31ui.dylib"
install -m 755 "$assets/sgkick" "$d/usr/libexec/sgkick"
python3 -I - "$d" <<'PY'
import plistlib, sys
from pathlib import Path
root = Path(sys.argv[1])
ld = root / "System/Library/LaunchDaemons"
log = "/private/var/logs/Sightglass.txt"
job = plistlib.loads((root / "AppleInternal/Diags/Sightglass/Sightglass.app/com.apple.osdiags.Sightglass.plist").read_bytes())
job["EnvironmentVariables"] = {"DYLD_INSERT_LIBRARIES": "/usr/lib/libn31ui.dylib"}
job["RunAtLoad"] = True
job["StandardErrorPath"] = job["StandardOutPath"] = log
(ld / "com.apple.osdiags.Sightglass.plist").write_bytes(plistlib.dumps(job, fmt=plistlib.FMT_BINARY))
kick = {"Label": "com.apple.n31.sgkick", "ProgramArguments": ["/usr/libexec/sgkick"],
        "RunAtLoad": True, "KeepAlive": True,
        "StandardErrorPath": "/private/var/logs/sgkick.txt", "StandardOutPath": "/private/var/logs/sgkick.txt"}
(ld / "com.apple.n31.sgkick.plist").write_bytes(plistlib.dumps(kick, fmt=plistlib.FMT_BINARY))
print("      added the Sightglass and sgkick jobs")
PY
sync
detach "$dev"; dev=""

# The shared cache must be owned by root, or the kernel refuses to map it.
echo "[4/5] fixing file owners"
python3 -I "$repo/n31/tools/hfs_fix_owners.py" "$img" | tail -1

echo "[5/5] done"
shasum -a 256 "$img"
echo
echo "Boot it with xnu_sightglass.bin from the release."
