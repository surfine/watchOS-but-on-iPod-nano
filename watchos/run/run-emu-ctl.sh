#!/bin/bash
# Boot an image in NanoEmu, then inject serial-console commands at timed points and
# take screenshots.  The guest reads "TCH x y down" / "BTN usage down" lines from
# NANO7_CTL_FILE (UART3 RX), so this is the same path the upstream harness uses.
#
# Usage: ./run-emu-ctl.sh <tag> <bundle> <image> <script>
#   <script> is a comma separated list of  <seconds>:<cmd>  where <cmd> is
#   shot | TCH x y down | BTN usage down | quit
# Example: ./run-emu-ctl.sh t1 b.bin img.hfs '60:shot,75:TCH 62 105 1,76:TCH 62 105 0,95:shot'
set -uo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
tag=${1:?tag}; bundle=${2:?bundle}; image=${3:?image}; script=${4:?script}
qemu=${NANOEMU_QEMU:-"$here/../../third_party/NanoEmu/emulator/build/qemu-system-arm"}
[ -x "$qemu" ] || { echo "NanoEmu not built: run third_party/NanoEmu/emulator/build.sh" >&2; exit 1; }
mkdir -p "$here/logs" "$here/images"
img="$here/images/$tag.hfs"
[ "${KEEP_IMG:-0}" = "1" ] || rm -f "$img"
cp -c "$image" "$img"
sock="$here/logs/$tag.qmp"
ctl="$here/logs/$tag.ctl"
rm -f "$sock" "$ctl"; : >"$ctl"
machine_opts="nano7,audiodev=snd0,entry=0x09e00000,cpsr=0xd3"
[ -n "${NANO7_AUDIO_OUT:-}" ] && machine_opts="$machine_opts,audio-out=$NANO7_AUDIO_OUT"
env NANO7_BLK_IMAGE="$img" NANO7_BLK_RW=1 NANO7_CTL_FILE="$ctl" \
    "$qemu" \
    -audiodev coreaudio,id=snd0 \
    -M "$machine_opts" \
    -device "loader,file=$bundle,addr=0x09e00000,force-raw=on" \
    -display none -monitor none \
    -qmp "unix:$sock,server=on,wait=off" \
    >"$here/logs/$tag.serial.log" 2>"$here/logs/$tag.qemu.log" &
qpid=$!
for _ in $(seq 1 50); do [ -S "$sock" ] && break; sleep 0.2; done
prev=0
IFS=',' read -ra steps <<< "$script"
for step in "${steps[@]}"; do
    t=${step%%:*}; cmd=${step#*:}
    sleep $(( t - prev )); prev=$t
    case "$cmd" in
        shot) python3 -I "$here/qmp.py" "$tag" screendump \
                  "{\"filename\":\"$here/logs/$tag.$t.png\",\"format\":\"png\"}" >/dev/null 2>&1 ;;
        quit) python3 -I "$here/qmp.py" "$tag" quit >/dev/null 2>&1 ;;
        *)    printf '%s\n' "$cmd" >>"$ctl" ;;
    esac
done
python3 -I "$here/qmp.py" "$tag" quit >/dev/null 2>&1
sleep 1
kill "$qpid" 2>/dev/null
wait "$qpid" 2>/dev/null
[ "${KEEP_IMG:-0}" = "1" ] || rm -f "$img"
echo "run '$tag' done: $(wc -l < "$here/logs/$tag.serial.log") serial lines"
ls -1 "$here/logs/$tag".*.png 2>/dev/null | sed 's/^/  /'
