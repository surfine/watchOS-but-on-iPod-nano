#!/usr/bin/env bash
# Boot a watchOS 2.2.2 image with a scripted touch/button timeline and capture
# screenshots. ONE BOOT ANSWERS ONE QUESTION - keep the script to one goal.
#
#   bash rebuild/04-boot.sh <tag> <script>
#     <tag>     run/logs/<tag>.* and run/images/<tag>.hfs
#     <script>  comma separated <seconds>:<cmd>
#               shot | TCH <x> <y> 1|0 | BTN <usage> 1|0 | quit
#               crown usage 0x40, side button 0xcd, scroll 0xea (up) / 0xe9 (down)
#
# Examples:
#   # General page of NanoSettings (the accepted 2.2.2 acceptance run)
#   bash rebuild/04-boot.sh w224k \
#     '95:TCH 100 252 1,97:TCH 100 252 0,120:shot,140:TCH 60 392 1,142:TCH 60 392 0,160:shot,175:shot,190:quit'
#
#   # 2.1 line
#   bash rebuild/04-boot.sh w224j \
#     '100:TCH 100 252 1,102:TCH 100 252 0,125:shot,150:TCH 60 392 1,152:TCH 60 392 0,175:shot,190:shot,200:quit'
#
# The bundle and the base image default to the accepted 2.2.2 pair; override
# with N31_BUNDLE / N31_IMAGE.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/../../.." && pwd)"
tag="${1:?tag}"
script="${2:?script}"
bundle="${N31_BUNDLE:-$root/run/xnu_w221.bin}"
image="${N31_IMAGE:-$root/run/images/w222-src.hfs}"

[ -f "$bundle" ] || { echo "no bundle: $bundle" >&2; exit 1; }
[ -f "$image" ]  || { echo "no image: $image" >&2; exit 1; }

cd "$root"
./run/run-emu-ctl.sh "$tag" "$bundle" "$image" "$script"
echo "logs: $root/run/logs/$tag.*"
