#!/bin/bash
# patch-against-src.diff: nanogles-base (snapshot of src/watchos/nanogles at copy time) -> nanogles-work,
# with paths as they are in nano7-watchos/src. Apply there with: git apply patch-against-src.diff
set -euo pipefail
cd "$(dirname "$0")/.."
out=patch-against-src.diff
: > "$out"
( cd nanogles-base && find . -type f ; cd ../nanogles-work && find . -type f ) | sort -u | while read -r f; do
  f="${f#./}"
  case "$f" in host/build/*|*.o|*.DS_Store) continue;; esac
  a="nanogles-base/$f"; b="nanogles-work/$f"
  [ -f "$a" ] || a=/dev/null
  [ -f "$b" ] || b=/dev/null
  cmp -s "$a" "$b" && continue
  git diff --no-index --no-color --src-prefix=a/watchos/nanogles/ --dst-prefix=b/watchos/nanogles/ "$a" "$b" \
    | sed -e "s#a/watchos/nanogles/nanogles-base/#a/watchos/nanogles/#g; s#b/watchos/nanogles/nanogles-work/#b/watchos/nanogles/#g; s#a/watchos/nanogles//dev/null#/dev/null#; s#b/watchos/nanogles//dev/null#/dev/null#; s#a/watchos/nanogles/nanogles-work/#a/watchos/nanogles/#g" >> "$out" || true
done
# the build script that links the new loader (src/watchos/rebuild/16-build-nglroute.sh)
for f in 16-build-nglroute.sh; do
  cmp -s "rebuild-base/$f" "rebuild-work/$f" || git diff --no-index --no-color --src-prefix=a/watchos/rebuild/ --dst-prefix=b/watchos/rebuild/ "rebuild-base/$f" "rebuild-work/$f" \
    | sed -e "s#a/watchos/rebuild/rebuild-base/#a/watchos/rebuild/#g; s#b/watchos/rebuild/rebuild-work/#b/watchos/rebuild/#g" >> "$out" || true
done
grep '^diff --git' "$out" | sed 's/^diff --git a\///; s/ b\/.*//'
echo "$(wc -l < "$out") lines"
