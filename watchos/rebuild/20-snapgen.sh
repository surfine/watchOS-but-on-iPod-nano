#!/usr/bin/env bash
# Build NanoTimeKit's face thumbnail cache ahead of time (MEMORY-PLAN P4a).
# Each boot is the normal 62 MiB guest from 18-nglr-run.sh with "snapgen=K+M": only faces
# K..K+M-1 are rendered (by NTK itself), the cache is exported, and the per-boot caches
# are merged with tools/merge_snapctx.py.  Boots run PAR at a time.
#
#   bash rebuild/20-snapgen.sh <outdir> [faces=13] [per-boot=3] [par=5] [seconds=220]
# 13 faces: indices 13-25 are the potential faces, which share the 13 library keys (nglr57).
# Output stays local (run/snapcache/): the bitmaps are Apple-rendered content.
set -uo pipefail
here="$(cd "$(dirname "$0")" && pwd)"; root="$(cd "$here/../../.." && pwd)"
out="${1:?outdir}"; n="${2:-13}"; m="${3:-3}"; par="${4:-5}"; secs="${5:-220}"
mkdir -p "$out/parts"
k=0; i=0
while [ "$k" -lt "$n" ]; do
    cnt=$m; [ $((k + m)) -gt "$n" ] && cnt=$((n - k))
    tag="snapgen$k"
    ( NGLR_BUNDLE="${NGLR_BUNDLE:-$root/run/xnu_w221_all.bin}" NGLR_SNAPOUT="$out/parts/$k" \
        bash "$here/18-nglr-run.sh" "$tag" "makeface=3 nglr img2x snapgen=$k+$cnt" "$secs" > "$out/$tag.out" 2>&1
      echo "== $tag done: $(ls "$out/parts/$k"/private/var/mobile/Library/Caches/com.apple.Carousel.sharedimagecache/ClockFaceSnapshots 2>/dev/null | wc -l | tr -d ' ') bitmaps" ) &
    k=$((k + cnt)); i=$((i + 1))
    if [ $((i % par)) -eq 0 ]; then wait; else sleep 10; fi
done
wait
python3 -I "$here/../tools/merge_snapctx.py" "$out/merged" "$out"/parts/*
