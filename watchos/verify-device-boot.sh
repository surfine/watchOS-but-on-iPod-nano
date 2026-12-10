#!/bin/bash
# Prove that a watchOS image really boots on the REAL iPod nano 7G, from the Mac side.
#
# The N31 kernel exposes a USB vendor-request channel on the running system:
#   0xED  live framebuffer chunk (240x432 BGRA)   -> dump_framebuffer()
#   0xEF  kernel NLOG chunk                       -> dump_kernel_log()
#   0xFE  WDT reboot                              -> VREQ_REBOOT
# so once the nano has booted a watchOS image the Mac can pull the real screen and the real
# kernel log out of it.  That is the proof that the image boots on hardware, not just in
# NanoEmu.
#
# Steps performed here:
#   1. install the image's matching kernel bundle as /iOS/xnu_ios.bin and arm /iOS/.autoboot
#      (the loader only ever reads xnu_ios.bin, so img and kernel must be swapped together)
#   2. eject so the device reboots into that image
#   3. wait for the device to enumerate again as our kernel (05ac:1337 / 05ac:1293)
#   4. capture the live framebuffer to a PNG and the kernel log to a text file
#
# Usage: ./verify-device-boot.sh <1.0|2.1> [<volume-mount>]
set -uo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../.." && pwd)"
want="${1:?usage: ./verify-device-boot.sh <1.0|2.1> [volume]}"
outdir="${OUTDIR:-$repo/run/logs/device-boot-$want}"
mkdir -p "$outdir"

case "$want" in
    1.0) img="watchOS 1.0.img" ;;
    2.1) img="watchOS 2.1.img" ;;
    *) echo "unknown version: $want (use 1.0 or 2.1)"; exit 2 ;;
esac

PY="$repo/src/.venv/bin/python"
[ -x "$PY" ] || PY="$(command -v python3)"
REMOTE="$repo/src/n31/tools/n31_remote.py"

echo "=== [1/4] switch device to watchOS $want ==="
"$here/switch-watchos.sh" "$want" || exit 1

echo "=== [2/4] ejecting so the device reboots into $img ==="
vol=""
for v in /Volumes/*; do
    [ -d "$v/iOS" ] && { vol="$v"; break; }
done
if [ -n "$vol" ]; then
    diskutil eject "$vol" 2>/dev/null || diskutil unmount "$vol" 2>/dev/null || true
    echo "ejected $vol"
fi

echo "=== [3/4] waiting for the device to enumerate again (up to 180 s) ==="
found=0
for i in $(seq 1 180); do
    if "$PY" -c "
import usb.core, sys
sys.exit(0 if (usb.core.find(idVendor=0x05AC, idProduct=0x1337) or usb.core.find(idVendor=0x05AC, idProduct=0x1293)) else 1)
" 2>/dev/null; then
        found=1
        echo "device enumerated after ${i}s"
        break
    fi
    sleep 1
done
if [ "$found" != "1" ]; then
    echo "!! device did not enumerate within 180 s - it did not come up (or is not in our kernel)"
    exit 1
fi
sleep 20   # let the UI settle before grabbing the screen

echo "=== [4/4] capturing live framebuffer + kernel log ==="
"$PY" "$REMOTE" fb "$outdir/screen-$want.png" || echo "(framebuffer capture failed)"
"$PY" "$REMOTE" log > "$outdir/kernel-$want.log" 2>&1 || echo "(kernel log capture failed)"
ls -l "$outdir"
echo "[done] artifacts in $outdir"
echo "[note] the PNG is the REAL device screen; if it is the watch face / App Grid, the image boots on hardware"
