#!/bin/bash
# Rebuild "watchOS 2.1.img" for the iPod nano 7G from Apple's own watchOS 2.1 (13S661)
# restore image. Nothing from Apple is shipped with this project: the script downloads the
# IPSW from Apple, decrypts the root filesystem with blacktop/ipsw, and applies the
# project's changes:
#
#   - single-volume fstab (the nano presents one HFS+ volume as disk0)
#   - only the launchd jobs the nano can run stay in LaunchDaemons; the rest move to
#     System/Library/N31InactiveJobs/LaunchDaemons (nothing is deleted)
#   - installd and containermanagerd stay on, so the first boot builds the app list
#   - mediaserverd and powerd lose KeepAlive, jetsam properties are disabled
#   - the system is marked as already migrated to 13S661
#   - two Carousel patches: skip the IDSService device query, always pick small.warpcache
#   - the compositor shim /usr/lib/libn31ui.dylib (from the release, or --shim)
#
# Usage:
#   ./rebuild-watchos21.sh --shim libn31ui.dylib [--ipsw <file>] [--out <dir>]
#
# Needs macOS, Python 3 and ipsw (brew install blacktop/tap/ipsw). About 6 GB free space.
set -euo pipefail

IPSW_URL="https://secure-appldnld.apple.com/watch/os2.1/031-29536-20151208-ca603a1a-8eec-11e5-9b1f-e0c48b8beceb/watch1,1_2.1_13s661_restore.ipsw"
IPSW_SHA1="e02ab4ace8051ee12996e5547c397be30666d594"
ROOTFS_KEY="495539be08c4a097045c5bb7298a053645089d2ea53fdc1847aef7618fbba22550aecb0e"
SIZE_MB=2560

here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/.." && pwd)"

ipsw_file="" shim="" out="$PWD/watchos-2.1"
while [ $# -gt 0 ]; do
    case "$1" in
        --ipsw) ipsw_file="$2"; shift 2 ;;
        --shim) shim="$2"; shift 2 ;;
        --out)  out="$2"; shift 2 ;;
        -h|--help) sed -n 2,19p "$0"; exit 0 ;;
        *) echo "unknown argument: $1" >&2; exit 2 ;;
    esac
done

die() { echo "error: $*" >&2; exit 1; }
[ "$(uname)" = Darwin ] || die "this script needs macOS (hdiutil, newfs_hfs, ditto)"
command -v ipsw >/dev/null || die "ipsw not found; install it with: brew install blacktop/tap/ipsw"
[ -n "$shim" ] || die "pass --shim <libn31ui.dylib> (it is in the release assets)"
[ -f "$shim" ] || die "shim not found: $shim"

mkdir -p "$out"
out="$(cd "$out" && pwd)"
work="$out/.work"
mkdir -p "$work"

# 1. Get the IPSW from Apple and check it.
if [ -z "$ipsw_file" ]; then
    ipsw_file="$work/watch1,1_2.1_13s661_restore.ipsw"
    if [ ! -f "$ipsw_file" ]; then
        echo "[1/6] downloading watchOS 2.1 from Apple (925 MB)"
        curl -fL --retry 3 -C - -o "$ipsw_file.partial" "$IPSW_URL"
        mv "$ipsw_file.partial" "$ipsw_file"
    fi
fi
echo "[1/6] checking $(basename "$ipsw_file")"
[ "$(shasum -a 1 "$ipsw_file" | cut -d' ' -f1)" = "$IPSW_SHA1" ] || die "IPSW checksum does not match Apple's watchOS 2.1 (13S661) for Watch1,1"

# 2. Decrypt and mount the root filesystem.
stock="$work/stock"
img="$out/watchOS 2.1.img"
mnt="$work/mnt"
dev=""
cleanup() {
    [ -n "$dev" ] && { diskutil unmount "$dev" >/dev/null 2>&1 || true; hdiutil detach "$dev" >/dev/null 2>&1 || true; }
    hdiutil detach "$stock" >/dev/null 2>&1 || true
}
trap cleanup EXIT
mkdir -p "$stock" "$mnt"
hdiutil detach "$stock" >/dev/null 2>&1 || true
echo "[2/6] decrypting the root filesystem"
(cd "$work" && ipsw mount fs "$ipsw_file" --key "$ROOTFS_KEY" --mount-point "$stock" --detach >/dev/null)
[ -f "$stock/System/Library/CoreServices/SystemVersion.plist" ] || die "root filesystem did not mount"
build=$(plutil -extract ProductBuildVersion raw -o - "$stock/System/Library/CoreServices/SystemVersion.plist")
[ "$build" = 13S661 ] || die "unexpected build $build"

# 3. Make an empty HFS+ volume and copy the system into it.
echo "[3/6] copying the system into a new 2.5 GB HFS+ image"
rm -f "$img"
mkfile -n "${SIZE_MB}m" "$img"
dev=$(hdiutil attach -imagekey diskimage-class=CRawDiskImage -nomount "$img" | grep -o '/dev/disk[0-9]*' | head -1)
newfs_hfs -s -v "WatchOS2.1.13S661.N31" "$dev" >/dev/null
diskutil mount -mountPoint "$mnt" "$dev" >/dev/null
# .Trashes and .file in the stock volume are not readable; nothing else is skipped
ditto --nohfsCompression --nopreserveHFSCompression "$stock" "$mnt" 2>/dev/null || true
[ -x "$mnt/sbin/launchd" ] || die "copy failed"
hdiutil detach "$stock" >/dev/null

# 4. Apply the project's changes.
echo "[4/6] applying the nano changes"
printf '/dev/disk0 / hfs rw,noatime 0 0\n' > "$mnt/private/etc/fstab"
install -m 755 "$shim" "$mnt/usr/lib/libn31ui.dylib"
chmod 755 "$mnt/usr/lib"
python3 -I - "$mnt" <<'PY'
import plistlib, sys
from pathlib import Path
root = Path(sys.argv[1])
ld = root / "System/Library/LaunchDaemons"
parked = root / "System/Library/N31InactiveJobs/LaunchDaemons"
parked.mkdir(parents=True, exist_ok=True)
keep = {
    "com.apple.Carousel", "com.apple.assertiond", "com.apple.backboardd",
    "com.apple.cfprefsd.xpc.daemon", "com.apple.lsd", "com.apple.mediaserverd",
    "com.apple.mobile.keybagd", "com.apple.nanopassd", "com.apple.notifyd",
    "com.apple.powerd", "com.apple.jetsamproperties.N27a",
    # these two build the LaunchServices app list on the first boot
    "com.apple.mobile.installd", "com.apple.containermanagerd",
}
moved = 0
for p in sorted(ld.glob("*.plist")):
    job = plistlib.loads(p.read_bytes())
    label = job.get("Label", p.stem)
    if label not in keep:
        job["Disabled"] = True
        (parked / p.name).write_bytes(plistlib.dumps(job))
        p.unlink(); moved += 1
        continue
    if label in ("com.apple.mediaserverd", "com.apple.powerd"):
        job.pop("KeepAlive", None)
    if label == "com.apple.jetsamproperties.N27a":
        job["Disabled"] = True
    else:
        job.pop("Disabled", None)
    p.write_bytes(plistlib.dumps(job))
left = sorted(p.stem for p in ld.glob("*.plist"))
missing = keep - {plistlib.loads((ld / f"{s}.plist").read_bytes()).get("Label", s) for s in left}
assert not missing, f"jobs missing from the IPSW: {missing}"
print(f"      kept {len(left)} jobs, parked {moved}")

# Carousel: (1) skip the synchronous IDSService.devices query that blocks startUI,
# (2) always choose small.warpcache, the only layout cache the image has.
# Mark the system as already migrated. Without this, the first boot runs datamigrator
# and Carousel waits for it forever.
prefs = root / "private/var/mobile/Library/Preferences"
(prefs / "com.apple.migration.plist").write_bytes(
    plistlib.dumps({"LastSystemVersion": "13S661"}, fmt=plistlib.FMT_BINARY))

car = root / "System/Library/CoreServices/Carousel.app/Carousel"
b = bytearray(car.read_bytes())
patches = [(0x1596FA, bytes.fromhex("8ef0e2eb"), bytes.fromhex("002000bf")),
           (0xD1D34, bytes.fromhex("0028"), bytes.fromhex("0020"))]
for off, old, new in patches:
    cur = bytes(b[off:off + len(old)])
    assert cur in (old, new), f"Carousel bytes at {off:#x} are {cur.hex()}, expected {old.hex()}"
    b[off:off + len(new)] = new
car.write_bytes(bytes(b))
print("      patched Carousel")
PY
sync
diskutil unmount "$dev" >/dev/null
hdiutil detach "$dev" >/dev/null
dev=""

# 5. Owners: root:wheel everywhere, mobile:mobile under /private/var/mobile.
echo "[5/6] fixing file owners"
python3 -I "$repo/n31/tools/hfs_fix_owners.py" "$img" | tail -1

# 6. Done.
echo "[6/6] done"
rm -rf "$work"
shasum -a 256 "$img"
echo
echo "Put xnu_watchos.bin from the release in $out, then copy both to the nano with:"
echo "  DIST=\"$out\" \"$here/deploy-watchos21.sh\""
