#!/bin/bash
# Boot an image in NanoEmu and take screenshots at several moments, then quit.
# Usage: ./run-emu-shots.sh <tag> <bundle> <image> <t1,t2,t3,...> [extra qemu args...]
# Logs: logs/<tag>.serial.log|.qemu.log|.<t>.png   (image kept when KEEP_IMG=1)
set -uo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
tag=${1:?tag}; bundle=${2:?bundle}; image=${3:?image}; times=${4:?t1,t2,...}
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
start=$(date +%s)
prev=0
IFS=',' read -ra ts <<< "$times"
for t in "${ts[@]}"; do
    sleep $(( t - prev )); prev=$t
    python3 -I "$here/qmp.py" "$tag" screendump "{\"filename\":\"$here/logs/$tag.$t.png\",\"format\":\"png\"}" >/dev/null 2>&1
done
python3 -I "$here/qmp.py" "$tag" quit >/dev/null 2>&1
sleep 1
kill "$qpid" 2>/dev/null
wait "$qpid" 2>/dev/null
[ "${KEEP_IMG:-0}" = "1" ] || rm -f "$img"
echo "run '$tag' done: $(wc -l < "$here/logs/$tag.serial.log") serial lines, shots: ${ts[*]}"
