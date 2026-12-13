#!/bin/bash
# Boot a kernel and an image in NanoEmu with a window you can use: click to touch,
# h = Home (crown press), = and - = Volume Up / Down (crown turn), space = Play/Pause (back),
# p = Power. Cmd-E saves a screenshot. The image is copied first, so the original stays clean.
#
# Usage: ./run-emu-window.sh <xnu_watchos.bin> <image>
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
bundle=${1:?kernel bundle}; image=${2:?image}
qemu=${NANOEMU_QEMU:-"$here/../../third_party/NanoEmu/emulator/build/qemu-system-arm"}
[ -x "$qemu" ] || { echo "NanoEmu not built: run third_party/NanoEmu/emulator/build.sh" >&2; exit 1; }
work="${TMPDIR:-/tmp}/nanoemu-$$"; mkdir -p "$work"
cp -c "$image" "$work/disk.img" 2>/dev/null || cp "$image" "$work/disk.img"
trap 'rm -f "$work/disk.img" "$work/serial.log"; rmdir "$work" 2>/dev/null || true' EXIT
NANO7_BLK_IMAGE="$work/disk.img" NANO7_BLK_RW=1 NANO7_ZOOM=${NANO7_ZOOM:-2} \
"$qemu" -audiodev coreaudio,id=snd0 \
    -M "nano7,audiodev=snd0,entry=0x09e00000,cpsr=0xd3" \
    -device "loader,file=$bundle,addr=0x09e00000,force-raw=on" \
    -display cocoa -monitor none -serial "file:$work/serial.log"
