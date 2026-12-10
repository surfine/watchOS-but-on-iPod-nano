#!/bin/bash
# Package the watchOS 4.3.2 (15U70, N27a Series 1) state into the two artifacts a
# NanoApps/iPod deployment needs - the same pair the watchOS 2.1 line produces:
#
#   dist/watchos-4.3.2/xnu_watchos.bin    kernel bundle (XNU for N31 + bootargs)
#   dist/watchos-4.3.2/watchOS 4.3.2.img  HFS+ root image built from the OFFICIAL
#                                        watchOS 4.3.2 restore image (see
#                                        w4/build-w4-image.sh)
#
# Differences from package-watchos21.sh:
#   * the root image comes from the 15U70 IPSW (APFS) instead of a decrypted dump,
#     so there is no LaunchServices csstore to ship - the cache directory is created
#     and LaunchServices is expected to rebuild its store on first boot.
#   * bootargs use ios_ver=10: the 4.3.2 dyld_shared_cache_armv7k asks for base
#     0x1a000000 (verified by reading the cache header out of the image), which is
#     exactly the shared region the kernel sets up for ios_ver>=10.
#   * the raw image is attached with "diskutil image attach" because hdiutil is
#     broken on this macOS build ("hdiutil: imageinfo failed - image not recognized").
#
# Usage:
#   ./package-watchos43.sh [--kernel <mach_kernel>] [--out <dir>]
#
# Environment overrides:
#   BASE      base HFS+ image              (default: w4/wos4.3.2.hfs)
#   DYLIB     armv7k compositor shim        (default: run/re/libn31ui_w2.dylib)
#   CSSTORE   LaunchServices store          (default: none - rebuilt at runtime)
#   BOOTARGS  kernel boot arguments        (default: watchOS 4.3.2 profile)
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"           # .../nano7-watchos/src/watchos
root="$(cd "$here/../.." && pwd)"                # .../nano7-watchos
repo="$(cd "$here/.." && pwd)"                  # .../nano7-watchos/src

BASE="${BASE:-$root/w4/wos4.3.2.hfs}"
DYLIB="${DYLIB:-$root/run/re/libn31ui_w2.dylib}"
CSSTORE="${CSSTORE:-}"
OUT="${OUT:-$root/dist/watchos-4.3.2}"
BOOTARGS="${BOOTARGS:-rd=disk0 serial=3 debug=0x144 ios4=0 ios_ver=10 fips_mode=0 n31_native=1 n31_wq_p80=0 n31_board=N27AAP/Watch1,1 n31_armv7k=1 n31_ctl=1 n31_cpusubtype=12}"

kernel=""
while [ $# -gt 0 ]; do
    case "$1" in
        --kernel) kernel="$2"; shift 2 ;;
        --out)    OUT="$2";    shift 2 ;;
        *) echo "unknown argument: $1" >&2; exit 2 ;;
    esac
done

for f in "$BASE" "$DYLIB"; do
    [ -f "$f" ] || { echo "missing input: $f" >&2; exit 1; }
done

# Attach a raw (non-diskimage) file.  hdiutil is BROKEN on this macOS build
# ("hdiutil: imageinfo failed - image not recognized"), so diskutil is the only
# supported path; N31_USE_HDIUTIL=1 opts back into hdiutil on a machine where it works.
attach_raw() {
    local img="$1"
    if [ "${N31_USE_HDIUTIL:-0}" = "1" ]; then
        hdiutil attach -imagekey diskimage-class=CRawDiskImage -nomount "$img" | grep -o '/dev/disk[0-9]*' | head -1
    else
        diskutil image attach --noMount "$img" | grep -o '/dev/disk[0-9]*' | head -1
    fi
}
detach_raw() {
    local dev="$1"
    if [ "${N31_USE_HDIUTIL:-0}" = "1" ]; then
        hdiutil detach "$dev" >/dev/null 2>&1 || true
    fi
    diskutil unmountDisk "$dev" >/dev/null 2>&1 || true
}

mkdir -p "$OUT"
img="$OUT/watchOS 4.3.2.img"

echo "[1/5] cloning base image -> $img"
cp -c "$BASE" "$img"

echo "[2/5] installing compositor shim"
mnt="$(mktemp -d)"
dev="$(attach_raw "$img")"
[ -n "$dev" ] || { echo "failed to attach $img"; exit 1; }
cleanup() { diskutil unmount "$mnt" >/dev/null 2>&1 || true; detach_raw "$dev"; rm -rf "$mnt"; }
trap cleanup EXIT
diskutil mount -mountPoint "$mnt" "$dev" >/dev/null

install -m 755 "$DYLIB" "$mnt/usr/lib/libn31ui.dylib"
mkdir -p "$mnt/private/var/mobile/Library/Caches"
if [ -n "$CSSTORE" ] && [ -f "$CSSTORE" ]; then
    install -m 600 "$CSSTORE" "$mnt/private/var/mobile/Library/Caches/com.apple.LaunchServices-134.csstore"
    echo "      LaunchServices store installed"
else
    echo "      no LaunchServices csstore - LaunchServices must rebuild it on first boot"
fi
# the shim has to be reachable as a plain file for dyld's DYLD_INSERT_LIBRARIES
chmod 755 "$mnt/usr/lib" "$mnt/usr/lib/libn31ui.dylib"
sync
diskutil unmount "$mnt" >/dev/null
detach_raw "$dev"
trap - EXIT
rm -rf "$mnt"

echo "[3/5] fixing HFS+ owners (mobile:mobile under /private/var/mobile)"
python3 -I "$repo/n31/tools/hfs_fix_owners.py" "$img" | tail -2

if [ -n "$kernel" ]; then
    echo "[4/5] packing kernel bundle -> $OUT/xnu_watchos.bin"
    python3 -I "$repo/n31/xboot/pack_bundle.py" --kernel "$kernel" --bootargs "$BOOTARGS" \
        --out "$OUT/xnu_watchos.bin" | tail -3
else
    echo "[4/5] skipped kernel packaging (pass --kernel <mach_kernel>)"
fi

echo "[5/5] checksums"
( cd "$OUT" && shasum -a 256 "watchOS 4.3.2.img" xnu_watchos.bin > SHA256SUMS 2>/dev/null || \
  shasum -a 256 "watchOS 4.3.2.img" > SHA256SUMS )
cat "$OUT/SHA256SUMS"
ls -la "$OUT"
