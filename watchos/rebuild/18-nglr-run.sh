#!/usr/bin/env bash
# One NanoGLES-routed experiment: fresh APFS clone of the pristine 2.2.2 image,
# install run/re/libn31ui_nglr.dylib with the given probe flag, boot through
# 17-nglr-boot.py, then delete both image copies (the pristine image is only read).
#
#   bash rebuild/18-nglr-run.sh <tag> "<flag>" [seconds]
#   e.g. bash rebuild/18-nglr-run.sh nglr5 "makeface=3 nglr img2x" 600
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"; root="$(cd "$here/../../.." && pwd)"
tag="${1:?tag}"; flag="${2:?flag}"; secs="${3:-600}"
src="$root/run/images/w222-src.hfs"; img="$root/run/images/${tag}img.hfs"
detach_img() {  # 03-install-shim.sh unmounts but leaves the image attached; detach only this image
    hdiutil info | awk -v img="${tag}img.hfs" '/^image-path/{p=$0} /^\/dev\/disk[0-9]+[ \t]/{ if (index(p, img)) print $1 }' |
        sort -u | while read -r d; do hdiutil detach "$d" >/dev/null 2>&1 || true; done
}
# Every exit path (error, Ctrl-C, normal end) detaches and deletes this run's two clones.
trap 'detach_img; rm -f "$img" "$root/run/images/$tag.hfs"' EXIT
cp -c "$src" "$img"
bash "$here/03-install-shim.sh" "$img" "$root/run/re/libn31ui_nglr.dylib" "" "mode=$flag" | grep -E 'probe mode|== done'
detach_img
python3 "$here/17-nglr-boot.py" --tag "$tag" --image "$img" --seconds "$secs" ${NGLR_BUNDLE:+--bundle "$NGLR_BUNDLE"} ${NGLR_HOLD:+--hold "$NGLR_HOLD"} || true
