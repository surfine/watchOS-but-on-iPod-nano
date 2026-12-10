#!/usr/bin/env bash
# Record exactly which source state produced a build artifact, so it can be rebuilt later.
#
#   bash rebuild/provenance.sh <artifact> <how it was built, e.g. "CAP_HOOKS=0x8F28007f 02-build-shim.sh 2.2.2">
#
# Why: the pinned libn31ui_w22u.dylib (1b57633c…) was built from a working tree that was
# never committed, and that source is gone (INTENT-LEDGER D). From now on every build of a
# shim snapshots the whole source tree of the git repo (tracked changes AND untracked,
# non-ignored files) into a git commit object, without touching the branch, HEAD, the
# index or the working tree:
#   - a temporary index is filled with `git add -A`, written as a tree, and wrapped in a
#     commit whose parent is HEAD;
#   - the commit is kept alive by a ref refs/provenance/<artifact-name>/<timestamp>.
# If the tree equals HEAD's, the ref simply points at HEAD.
#
# A sidecar <artifact>.provenance.txt records the ref, the commit, HEAD, whether the tree was
# dirty, the build command, md5 and the UUID-insensitive md5 (tools/machash.py; ld64 writes a
# random LC_UUID on every link, so plain md5 can never match between two builds).
#
# Rebuild an artifact:  git -C src worktree add /tmp/rb <commit from the sidecar>
#                       then run the recorded command there and compare with
#                       python3 src/watchos/tools/machash.py --same <old> <new>
#
# refs/provenance/* are local. Never push them: an untracked file in src/ ends up inside.
# Untracked files over 5 MB are left out and listed in the sidecar (they are data, not source).
set -euo pipefail
art="${1:?artifact}"; how="${2:?build command}"
here="$(cd "$(dirname "$0")" && pwd)"
repo="$(git -C "$here" rev-parse --show-toplevel)"
[ -f "$art" ] || { echo "provenance: $art does not exist" >&2; exit 1; }

head=$(git -C "$repo" rev-parse HEAD)
branch=$(git -C "$repo" symbolic-ref --short -q HEAD || echo "(detached)")
tmpidx=$(mktemp "${TMPDIR:-/tmp}/prov-index.XXXXXX")
trap 'rm -f "$tmpidx"' EXIT

# Untracked, non-ignored files too large to be source.
big=$(cd "$repo" && git ls-files --others --exclude-standard -z |
      xargs -0 -I{} sh -c 'f="{}"; [ -f "$f" ] && [ "$(stat -f%z "$f")" -gt 5242880 ] && echo "$f"' || true)

export GIT_INDEX_FILE="$tmpidx"
git -C "$repo" read-tree HEAD
git -C "$repo" add -A .
if [ -n "$big" ]; then
    while IFS= read -r f; do [ -n "$f" ] && git -C "$repo" rm -q --cached -- "$f"; done <<< "$big"
fi
tree=$(git -C "$repo" write-tree)
unset GIT_INDEX_FILE

if [ "$tree" = "$(git -C "$repo" rev-parse "HEAD^{tree}")" ]; then
    dirty=no; commit="$head"
else
    dirty=yes
    commit=$(printf 'provenance: %s\n\nsource tree used to build %s\nbuild: %s\n' \
                "$(basename "$art")" "$art" "$how" | git -C "$repo" commit-tree "$tree" -p "$head")
fi
ts=$(date +%Y%m%dT%H%M%S)
ref="refs/provenance/$(basename "$art")/$ts"
git -C "$repo" update-ref "$ref" "$commit"

read -r nouuid plain uuid _ < <(python3 "$here/../tools/machash.py" "$art")
side="$art.provenance.txt"
{
    echo "artifact:     $art"
    echo "built:        $(date '+%Y-%m-%d %H:%M:%S %z')"
    echo "size:         $(stat -f%z "$art")"
    echo "md5:          $plain"
    echo "md5-no-uuid:  $nouuid   (compare with tools/machash.py --same)"
    echo "lc_uuid:      $uuid"
    echo "build:        $how"
    echo "source-ref:   $ref"
    echo "source:       $commit"
    echo "head:         $head ($branch)"
    echo "dirty:        $dirty$( [ "$dirty" = yes ] && echo '  (the source commit holds the uncommitted tree; HEAD alone does NOT rebuild this)')"
    if [ -n "$big" ]; then echo "left out (untracked, > 5 MB):"; printf '  %s\n' $big; fi
} > "$side"
echo "   provenance: $ref -> ${commit:0:12} (dirty=$dirty), no-uuid md5 $nouuid"
