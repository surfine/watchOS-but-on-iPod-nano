#!/bin/bash
# Package the working watchOS 2.1 (13S661) state on the nano into the two artifacts that
# a NanoApps/iPod deployment needs. NOTE: the NanoApps loader app (iOS.nanoapp) hardcodes
# the kernel path /iOS/xnu_ios.bin, so deploy-watchos21.sh installs the bundle under both
# xnu_watchos.bin and xnu_ios.bin - this script only produces the files.
#
#   dist/watchos-2.1/xnu_watchos.bin    kernel bundle (XNU for N31, bootargs for watchOS 2.1)
#   dist/watchos-2.1/watchOS 2.1.img    HFS+ root image: Carousel + 27 LaunchServices apps,
#                                       the mediaserverd job left enabled (it drives the
#                                       3.5mm/CoreAudio path; the bundle's n31_shim_sctl=1
#                                       keeps it from hitting the documented SIGILL loop),
#                                       and the armv7k compositor shim (/usr/lib/libn31ui.dylib)
#                                       that the kernel injects into every .app bundle via
#                                       DYLD_INSERT_LIBRARIES.
#
# Usage:
#   ./package-watchos21.sh [--kernel <mach_kernel>] [--out <dir>]
#
# Environment overrides:
#   BASE      base HFS+ image              (default: w2/wos2.1-ca-npd.hfs)
#   DYLIB     armv7k compositor shim        (default: run/re/libn31ui_w2.dylib)
#   CSSTORE   LaunchServices store          (default: w2/LaunchServices-134.csstore)
#   BOOTARGS  kernel boot arguments         (default: watchOS 2.1 profile, no n31_ctl/n31_debug)
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"           # .../nano7-watchos/src/watchos
root="$(cd "$here/../.." && pwd)"                # .../nano7-watchos
repo="$(cd "$here/.." && pwd)"                  # .../nano7-watchos/src

BASE="${BASE:-$root/w2/wos2.1-ca-npd.hfs}"
DYLIB="${DYLIB:-$root/run/re/libn31ui_w2.dylib}"
CSSTORE="${CSSTORE:-$root/w2/LaunchServices-134.csstore}"
OUT="${OUT:-$root/dist/watchos-2.1}"
BOOTARGS="${BOOTARGS:-rd=disk0 serial=3 debug=0x144 ios4=0 ios_ver=9 fips_mode=0 n31_native=1 n31_wq_p80=0 n31_board=N27AAP/Watch1,1 n31_armv7k=1 n31_cpusubtype=12 n31_shim_sctl=1}"

kernel=""
while [ $# -gt 0 ]; do
    case "$1" in
        --kernel) kernel="$2"; shift 2 ;;
        --out)    OUT="$2";    shift 2 ;;
        *) echo "unknown argument: $1" >&2; exit 2 ;;
    esac
done

for f in "$BASE" "$DYLIB" "$CSSTORE"; do
    [ -f "$f" ] || { echo "missing input: $f" >&2; exit 1; }
done

mkdir -p "$OUT"
img="$OUT/watchOS 2.1.img"

echo "[1/5] cloning base image -> $img"
cp -c "$BASE" "$img"

echo "[2/5] installing compositor shim + LaunchServices store"
mnt="$(mktemp -d)"
dev="$(hdiutil attach -imagekey diskimage-class=CRawDiskImage -nomount "$img" | grep -o '/dev/disk[0-9]*' | head -1)"
cleanup() { diskutil unmount "$dev" >/dev/null 2>&1 || true; hdiutil detach "$dev" >/dev/null 2>&1 || true; rm -rf "$mnt"; }
trap cleanup EXIT
diskutil mount -mountPoint "$mnt" "$dev" >/dev/null

install -m 755 "$DYLIB" "$mnt/usr/lib/libn31ui.dylib"
install -m 600 "$CSSTORE" "$mnt/private/var/mobile/Library/Caches/com.apple.LaunchServices-134.csstore"
# the shim has to be reachable as a plain file for dyld's DYLD_INSERT_LIBRARIES
chmod 755 "$mnt/usr/lib" "$mnt/usr/lib/libn31ui.dylib"
sync
diskutil unmount "$dev" >/dev/null
hdiutil detach "$dev" >/dev/null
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
( cd "$OUT" && shasum -a 256 "watchOS 2.1.img" xnu_watchos.bin > SHA256SUMS 2>/dev/null || \
  shasum -a 256 "watchOS 2.1.img" > SHA256SUMS )
cat "$OUT/SHA256SUMS"
ls -la "$OUT"
