#!/bin/bash
# avcdec-test.sh -- check the H.264 engine model against ffmpeg's own decode.
# Encodes clips with libx264, feeds them through tools/avcdec_test (the stock driver's
# register sequence), and requires the set of picture MD5s read back from guest memory to
# equal ffmpeg's framemd5 of the same file, with every picture in place when its IRQ fires.
# Needs ffmpeg with libx264. Usage: tools/avcdec-test.sh [workdir]
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
w="${1:-$(mktemp -d)}"; mkdir -p "$w"
pc="$(pkg-config --cflags --libs libavcodec libavutil)"
# shellcheck disable=SC2086
cc -O1 -Wall -o "$w/avcdec_test" "$here/avcdec_test.c" "$here/../machine/hw/arm/nano7_avcdec.c" \
    "$here/../machine/hw/arm/nano7_avcbits.c" $pc
fail=0
run() {   # name WxH profile x264-params
    local n=$1 sz=$2 prof=$3 xp=${4:-}
    ffmpeg -hide_banner -loglevel error -f lavfi -i "testsrc2=size=$sz:rate=25" -t 2 -pix_fmt yuv420p \
        -c:v libx264 -profile:v "$prof" ${xp:+-x264-params "$xp"} -y "$w/$n.264"
    ffmpeg -hide_banner -loglevel error -i "$w/$n.264" -pix_fmt yuv420p -f framemd5 - |
        awk '!/^#/ { print $NF }' | sort > "$w/$n.ref"
    if ! "$w/avcdec_test" "$w/$n.264" "${sz%x*}" "${sz#*x}" > "$w/$n.out" 2> "$w/$n.log"; then
        echo "FAIL $n"; grep FAIL "$w/$n.out" | head -5; fail=1; return
    fi
    sort "$w/$n.out" > "$w/$n.got"
    if diff -q "$w/$n.ref" "$w/$n.got" >/dev/null; then
        echo "ok   $n: $(wc -l < "$w/$n.ref" | tr -d ' ') pictures bit-exact ($(cat "$w/$n.log"))"
    else
        echo "FAIL $n: $(diff "$w/$n.ref" "$w/$n.got" | grep -c '^[<>]') differing lines"; fail=1
    fi
}
run base432   432x240 baseline
run main432   432x240 main
run high432   432x240 high
run cavlc     432x240 main   "cabac=0"
run bframes   432x240 high   "bframes=3:b-pyramid=normal"
run refs16    240x240 high   "ref=16:bframes=3"
run odd       230x198 high
exit $fail
