#!/bin/bash
# Boot an image in NanoEmu for N seconds, grab a screenshot, then quit.
# Usage: ./run-emu.sh <tag> <bundle> <image> <seconds> [extra qemu args...]
# Logs: logs/<tag>.serial.log, logs/<tag>.qemu.log, logs/<tag>.png
set -uo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
tag=${1:?tag}; bundle=${2:?bundle}; image=${3:?image}; secs=${4:-45}
shift 4 || shift $#
qemu=${NANOEMU_QEMU:-/tmp/n31w/src/third_party/NanoEmu/emulator/build/qemu-system-arm}
mkdir -p "$here/logs" "$here/images"
img="$here/images/$tag.hfs"
[ "${KEEP_IMG:-0}" = "1" ] || rm -f "$img"
cp -c "$image" "$img"
sock="$here/logs/$tag.qmp"
rm -f "$sock"
env NANO7_BLK_IMAGE="$img" NANO7_BLK_RW=1 \
    "$qemu" \
    -M nano7,entry=0x09e00000,cpsr=0xd3 \
    -device "loader,file=$bundle,addr=0x09e00000,force-raw=on" \
    -display none -monitor none \
    -qmp "unix:$sock,server=on,wait=off" "$@" \
    >"$here/logs/$tag.serial.log" 2>"$here/logs/$tag.qemu.log" &
qpid=$!
for _ in $(seq 1 50); do [ -S "$sock" ] && break; sleep 0.2; done
sleep "$secs"
python3 -I "$here/qmp.py" "$tag" screendump "{\"filename\":\"$here/logs/$tag.png\",\"format\":\"png\"}" >/dev/null 2>&1
python3 -I "$here/qmp.py" "$tag" quit >/dev/null 2>&1
sleep 1
kill "$qpid" 2>/dev/null
wait "$qpid" 2>/dev/null
[ "${KEEP_IMG:-0}" = "1" ] || rm -f "$img"
echo "run '$tag' done: $(wc -l < "$here/logs/$tag.serial.log") serial lines"
