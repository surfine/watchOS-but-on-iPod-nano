#!/bin/bash
# avcbits-test.sh -- check the H.264 bitstream-reader model against ffmpeg.
# Builds tools/avcbits_test with machine/hw/arm/nano7_avcbits.c, runs its self-test, then
# encodes short clips with libx264 (Baseline/Main/High, cropping, CABAC/CAVLC, HRD, custom
# scaling matrices, POC types 0/2) and requires every SPS/PPS syntax element to sit at the
# same bit position with the same value as ffmpeg's trace_headers reports.
# Needs ffmpeg with libx264. Usage: tools/avcbits-test.sh [workdir]
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
w="${1:-$(mktemp -d)}"; mkdir -p "$w"
cc -O1 -Wall -o "$w/avcbits_test" "$here/avcbits_test.c" "$here/../machine/hw/arm/nano7_avcbits.c"
"$w/avcbits_test" --selftest | grep -E '^(ok|FAIL|RESULT)'
fail=0
run() {   # name size profile x264-params
    local n=$1 sz=$2 prof=$3 xp=${4:-}
    ffmpeg -hide_banner -loglevel error -f lavfi -i "testsrc=size=$sz:rate=25" -t 0.4 -pix_fmt yuv420p \
        -c:v libx264 -profile:v "$prof" ${xp:+-x264-params "$xp"} -y "$w/$n.264"
    ffmpeg -hide_banner -loglevel verbose -i "$w/$n.264" -c copy -bsf:v trace_headers -frames:v 1 -f null - 2>&1 |
        awk '/trace_headers/ { sub(/^\[trace_headers @ [^]]*\] /, "");
             if ($0 ~ /^Sequence Parameter Set/) { if (!s) { s = 1; m = "SPS"; print "SPS" } else m = ""; next }
             if ($0 ~ /^Picture Parameter Set/) { if (!p) { p = 1; m = "PPS"; print "PPS" } else m = ""; next }
             if ($0 ~ /^[A-Za-z]/) { m = ""; next }
             if (m != "" && $0 ~ /^[0-9]/) print $1, $NF }' > "$w/$n.ref"
    "$w/avcbits_test" "$w/$n.264" | awk 'NF == 1 { print; next } { print $1, $2 }' > "$w/$n.got"
    local nref; nref=$(grep -c -v -E '^(SPS|PPS)$' "$w/$n.ref")
    if diff -q "$w/$n.ref" "$w/$n.got" >/dev/null; then echo "ok   $n: $nref elements"; else echo "FAIL $n"; diff "$w/$n.ref" "$w/$n.got" | head -6; fail=1; fi
}
run base240   240x240 baseline
run main240   240x240 main
run high240   240x240 high
run high432   432x240 high
run cropped   230x198 high
run cavlc     240x240 main   "cabac=0"
run hrd       240x240 high   "nal-hrd=vbr:vbv-maxrate=800:vbv-bufsize=800:bitrate=600"
run cqm       240x240 high   "cqm=jvt"
l4=$(awk 'BEGIN { for (i = 0; i < 16; i++) printf "%s%d", i ? "," : "", 6 + (i * 3) % 40 }')
l8=$(awk 'BEGIN { for (i = 0; i < 64; i++) printf "%s%d", i ? "," : "", 6 + (i * 5) % 60 }')
run cqmlist   240x240 high   "cqm4iy=$l4:cqm4py=$l4:cqm8iy=$l8:cqm8py=$l8"
run poc2      240x240 baseline "bframes=0"
run refs16    240x240 high   "ref=16:bframes=3"
exit $fail
