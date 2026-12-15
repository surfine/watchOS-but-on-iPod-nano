#!/bin/bash
# Build "watchOS 2.2.2.img" for the iPod nano 7G from Apple's own watchOS 2.2.2 (13V604)
# update for the first-generation Apple Watch. Nothing from Apple ships with this project:
# the script downloads the update from Apple, checks it, unpacks it and applies the
# project's changes:
#
#   - single-volume fstab (the nano presents one HFS+ volume as disk0)
#   - only English and Chinese localizations are kept (the nano has a small disk)
#   - only the launchd jobs the nano can run stay in LaunchDaemons; the rest move to
#     System/Library/N31InactiveJobs/LaunchDaemons (nothing is deleted)
#   - apps that need an iPhone, Wi-Fi or a camera move to System/Library/N31InactiveApps
#   - mediaserverd and powerd lose KeepAlive; the data migrator is parked (IMDPersistenceAgent stays)
#   - two Carousel patches: skip the IDSService device query, always pick small.warpcache
#   - the watchOS UI library /usr/lib/libn31ui.dylib and its settings (rebuild/03-install-shim.sh)
#
# Usage:
#   ./rebuild-watchos222.sh --shim libn31ui.dylib [--ota <file>] [--out <dir>]
#   (libn31bb.dylib must sit in the same folder as libn31ui.dylib)
#
# Needs macOS and Python 3. About 8 GB free space.
set -euo pipefail

OTA_URL="https://appldnld.apple.com/watchOS2.2.2/031-66616-20160708-6BAE30EE-3E19-11E6-87DE-724260941A1E/com_apple_MobileAsset_SoftwareUpdate/b038bc2d2d5c23addcdb203ad127d3e0c7a79008.zip"
OTA_MD5="9f5dba230a2a1860aaca6d08526a22c4"
OTA_SIZE=734650539
SIZE_MB=3072

here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/.." && pwd)"

ota_file="" shim="" out="$PWD/watchos-2.2.2"
while [ $# -gt 0 ]; do
    case "$1" in
        --ota)  ota_file="$2"; shift 2 ;;
        --shim) shim="$2"; shift 2 ;;
        --out)  out="$2"; shift 2 ;;
        -h|--help) sed -n 2,19p "$0"; exit 0 ;;
        *) echo "unknown argument: $1" >&2; exit 2 ;;
    esac
done

die() { echo "error: $*" >&2; exit 1; }
[ "$(uname)" = Darwin ] || die "this script needs macOS (hdiutil, newfs_hfs, diskutil)"
[ -n "$shim" ] || die "pass --shim <libn31ui.dylib> (it is in the release assets)"
[ -f "$shim" ] || die "no such file: $shim"
# The release kernel boots with n31_bbinj=1 and needs libn31bb.dylib in the image; without it
# backboardd cannot start and the screen stays black.
[ -f "$(dirname "$shim")/libn31bb.dylib" ] || [ "${N31_BBINJ:-1}" = 0 ] ||
    die "libn31bb.dylib must be in the same folder as $(basename "$shim") (both are release assets)"
[ -f "$shim" ] || die "shim not found: $shim"
shim="$(cd "$(dirname "$shim")" && pwd)/$(basename "$shim")"

mkdir -p "$out"
out="$(cd "$out" && pwd)"
work="$out/.work"
mkdir -p "$work"

# 1. Get the update from Apple and check it.
if [ -z "$ota_file" ]; then
    ota_file="$work/Watch1,1_2.2.2_13V604_ota.zip"
    if [ ! -f "$ota_file" ]; then
        echo "[1/6] downloading watchOS 2.2.2 from Apple (735 MB)"
        curl -fL --retry 3 -C - -o "$ota_file.partial" "$OTA_URL"
        mv "$ota_file.partial" "$ota_file"
    fi
fi
echo "[1/6] checking the update"
[ "$(stat -f%z "$ota_file")" = "$OTA_SIZE" ] || die "update size does not match Apple's watchOS 2.2.2 (13V604) for Watch1,1"
[ "$(md5 -q "$ota_file")" = "$OTA_MD5" ] || die "update checksum does not match Apple's watchOS 2.2.2 (13V604) for Watch1,1"

# 2. Make an empty case-sensitive HFS+ volume.
img="$out/watchOS 2.2.2.img"
echo "[2/6] making an empty ${SIZE_MB} MB volume"
rm -f "$img"
mkfile -n "${SIZE_MB}m" "$img"
dev="" mnt="$work/mnt"
cleanup() {
    [ -n "$dev" ] && { diskutil unmount "$mnt" >/dev/null 2>&1 || true; hdiutil detach "$dev" >/dev/null 2>&1 || true; }
    return 0
}
trap cleanup EXIT
dev=$(hdiutil attach -imagekey diskimage-class=CRawDiskImage -nomount "$img" | grep -o '/dev/disk[0-9]*' | head -1)
newfs_hfs -s -v "WatchOS2.2.2.13V604.N31" "$dev" >/dev/null
mkdir -p "$mnt"
diskutil mount -mountPoint "$mnt" "$dev" >/dev/null

# 3. Unpack the system straight into the volume (case-sensitive, like the watch).
echo "[3/6] unpacking watchOS 2.2.2 (a few minutes)"
python3 -I "$here/extract-ota-payload.py" "$ota_file" "$mnt" | tail -1
build=$(plutil -extract ProductBuildVersion raw "$mnt/System/Library/CoreServices/SystemVersion.plist")
[ "$build" = 13V604 ] || die "unexpected build $build"

# 4. Apply the project's changes.
echo "[4/6] applying the nano changes"
printf '/dev/disk0 / hfs rw,noatime 0 0\n' > "$mnt/private/etc/fstab"
python3 -I - "$mnt" <<'PY'
import os, plistlib, shutil, sys
from pathlib import Path
root = Path(sys.argv[1])

# Localizations: keep English, Chinese and Base.
keep_l = {"Base", "en", "English", "en_AU", "en_GB", "zh_CN", "zh_HK", "zh_TW"}
dropped = 0
for d in sorted(root.glob("**/*.lproj")):
    if d.is_dir() and not d.is_symlink() and d.name[:-6] not in keep_l:
        shutil.rmtree(d); dropped += 1
print(f"      removed {dropped} localization folders")

# Apps: keep the ones a nano without an iPhone can use.
apps = root / "Applications"
parked_apps = root / "System/Library/N31InactiveApps"
parked_apps.mkdir(parents=True, exist_ok=True)
keep_a = {"NanoAlarm", "NanoCalendar", "NanoMusic", "NanoSettings", "NanoStopwatch", "NanoTimer",
          "ActivityMonitorApp", "NanoWorldClock", "NanoPhotos"}
for a in sorted(apps.glob("*.app")):
    if a.stem not in keep_a:
        a.rename(parked_apps / a.name)
print(f"      kept {len(list(apps.glob('*.app')))} apps")

# The first boot runs the watchOS data migration (the data migrator stays enabled).
# It needs IMDPersistenceAgent (kept below), accountsd and, for its last step, healthd
# (both active in N31_ACTIVE_JOBS). Carousel waits for the migration, so the first
# boot reaches the clock face a few minutes later; later boots are unaffected.
# After the first boot has completed, run watchos/park-after-migration.sh to park the
# migration daemons again: with them running NanoMusic misses the Carousel
# transaction watchdog (de7258d, music10/music11).

# launchd jobs
ld = root / "System/Library/LaunchDaemons"
parked = root / "System/Library/N31InactiveJobs/LaunchDaemons"
parked.mkdir(parents=True, exist_ok=True)
keep = {
    "com.apple.Carousel", "com.apple.assertiond", "com.apple.backboardd",
    "com.apple.cfprefsd.xpc.daemon", "com.apple.lsd", "com.apple.mediaserverd",
    "com.apple.mobile.keybagd", "com.apple.nanopassd", "com.apple.notifyd", "com.apple.powerd",
    "com.apple.mobile.installd", "com.apple.containermanagerd",
}
moved = 0
for p in sorted(ld.glob("*.plist")):
    job = plistlib.loads(p.read_bytes())
    label = job.get("Label", p.stem)
    if label not in keep:
        (parked / p.name).write_bytes(plistlib.dumps(job))
        p.unlink(); moved += 1
        continue
    if label in ("com.apple.mediaserverd", "com.apple.powerd"):
        job.pop("KeepAlive", None)
    job.pop("Disabled", None)
    if label == "com.apple.backboardd":
        job.setdefault("EnvironmentVariables", {})["DYLD_INSERT_LIBRARIES"] = "/usr/lib/libn31ui.dylib"
    p.write_bytes(plistlib.dumps(job))
left = {plistlib.loads(p.read_bytes()).get("Label", p.stem) for p in ld.glob("*.plist")}
assert not (keep - left), f"jobs missing from the update: {keep - left}"
print(f"      kept {len(left)} jobs, parked {moved}")

# Carousel 13V604: (1) skip the synchronous IDSService.devices query that blocks startUI,
# (2) always choose small.warpcache, the only layout cache the image has.
car = root / "System/Library/CoreServices/Carousel.app/Carousel"
b = bytearray(car.read_bytes())
patches = [(0x165E6E, bytes.fromhex("92f026e8"), bytes.fromhex("002000bf")),
           (0xE2884, bytes.fromhex("0028"), bytes.fromhex("0020"))]
for off, old, new in patches:
    cur = bytes(b[off:off + len(old)])
    assert cur in (old, new), f"Carousel bytes at {off:#x} are {cur.hex()}, expected {old.hex()}"
    b[off:off + len(new)] = new
car.write_bytes(bytes(b))
print("      patched Carousel")
PY
sync
diskutil unmount "$mnt" >/dev/null
hdiutil detach "$dev" >/dev/null
dev=""

# 5. The watchOS UI library and its settings, then owners (root:wheel, mobile:mobile under
#    /private/var/mobile; 03-install-shim.sh runs hfs_fix_owners.py at the end).
echo "[5/6] installing libn31ui.dylib"
export N31_STANDALONE=1 N31_AUTOSCREENOFF=70 N31_ZEUS=1 N31_WARPFIT=1 N31_JETSAMPROPS="${N31_JETSAMPROPS:-1}" N31_PASTINITSYNC="${N31_PASTINITSYNC:-1}"
export N31_INACTIVE_JOBS="com.apple.nanopassd"
export N31_INACTIVE_GLANCES="HKHeartbeatGlance NanoMapsGlance NanoWeatherGlance"
export N31_ACTIVE_JOBS="com.apple.syslogd com.apple.calaccessd com.apple.medialibraryd com.apple.managedconfiguration.profiled com.apple.appsupport.cplogd com.apple.mobilegestalt.xpc com.apple.BTServer.le com.apple.accountsd com.apple.healthd com.apple.healthlited com.apple.identityservicesd"
export N31_TCC_GRANTS="kTCCServiceCalendar:com.apple.NanoCalendar kTCCServiceCalendar:com.apple.Carousel kTCCServicePhotos:com.apple.Carousel kTCCServicePhotos:com.apple.NanoPhotos"
bash "$here/rebuild/03-install-shim.sh" "$img" "$shim" "" "mode=${N31_FLAGS:-nglr img2x snappool drainvc sk2x zeuslist}" | grep -E '^== (job|app|standalone|warpfit|tcc|jetsam|done)' || true
for d in $(hdiutil info | awk -v img="$img" '/^image-path/{p=substr($0, index($0,":")+2)} /^\/dev\/disk[0-9]+[ \t]/{ if (p == img) print $1 }' | sort -u); do
    hdiutil detach "$d" >/dev/null 2>&1 || true
done

# 6. Done.
echo "[6/6] done"
rm -rf "$work"
shasum -a 256 "$img"
echo
echo "Put xnu_watchos.bin from the release in $out, then copy both to the nano with:"
echo "  DIST=\"$out\" IMG=\"$img\" \"$here/deploy-watchos21.sh\""
