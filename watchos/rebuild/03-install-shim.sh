#!/usr/bin/env bash
# Install a shim dylib into a raw HFS+ watchOS image, then fix file owners.
#
#   bash rebuild/03-install-shim.sh <image.hfs> <dylib> [face-style] [probe]
#
# With a face style, /var/mobile/n31_face_style is written into the image:
# the "create" build of the shim reads it and builds that one face.
#
# An optional probe can be armed with a flag file inside the guest:
#
#   stylename   /var/mobile/n31_stylename   the safe name -> style lookup
#   classmap    /var/mobile/n31_classmap    builds a face: fatal on this
#                                           guest (Jet shader assert)
#   typesig    /var/mobile/n31_typesig    reads the real Objective-C type
#                                           encoding of the private face API:
#                                           read only, never calls the method
#
#   bash rebuild/03-install-shim.sh <image.hfs> <dylib> [face-style] [probe]
#
# The image is mounted read-write, /usr/lib/libn31ui.dylib is replaced, the image
# is unmounted, and hfs_fix_owners.py restores mobile:mobile under
# /private/var/mobile (the guest refuses to start with wrong owners).
#
# The image file is modified in place. Keep a pristine copy elsewhere.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../.." && pwd)"
img="${1:?image.hfs}"
dylib="${2:?libn31ui.dylib}"
[ -f "$img" ] || { echo "no image: $img" >&2; exit 1; }
[ -f "$dylib" ] || { echo "no dylib: $dylib" >&2; exit 1; }

MNT="/tmp/n31mnt_$$"
mkdir -p "$MNT"
dev="$(diskutil image attach -nomount "$img" | grep -oE '/dev/disk[0-9]+' | tail -1 | sed 's|/dev/||')"
cleanup() { diskutil unmount "$MNT" >/dev/null 2>&1 || true; diskutil unmountDisk "/dev/$dev" >/dev/null 2>&1 || true; rmdir "$MNT" >/dev/null 2>&1 || true; }
trap cleanup EXIT

diskutil mount -mountPoint "$MNT" "/dev/$dev" >/dev/null
echo "== mounted $img at $MNT"
# The target is a read-only system file: remove it before copying.
rm -f "$MNT/usr/lib/libn31ui.dylib"
cp "$dylib" "$MNT/usr/lib/libn31ui.dylib"
chmod 755 "$MNT/usr/lib/libn31ui.dylib"
if [ -n "${3:-}" ]; then
    mkdir -p "$MNT/var/mobile"
    printf '%s' "$3" > "$MNT/var/mobile/n31_face_style"
    chown 501:501 "$MNT/var/mobile/n31_face_style" 2>/dev/null || true
    chmod 644 "$MNT/var/mobile/n31_face_style"
    echo "== face style $3 -> /var/mobile/n31_face_style"
fi
probe="${4:-}"
if [ -n "$probe" ]; then
    case "$probe" in
        stylename) flag="$MNT/var/mobile/n31_stylename" ;;
        typesig)  flag="$MNT/var/mobile/n31_typesig" ;;
        classmap)  flag="$MNT/var/mobile/n31_classmap" ;;
        mode=*)
            # 2026-12-10: the read-only probe modes.  One question per
            # boot; the shim reads /var/mobile/n31_probe and takes over
            # before anything that could build a face or change the library.
            mode="${probe#mode=}"
            mkdir -p "$MNT/var/mobile"
            printf '%s' "$mode" > "$MNT/var/mobile/n31_probe"
            chown 501:501 "$MNT/var/mobile/n31_probe" 2>/dev/null || true
            chmod 644 "$MNT/var/mobile/n31_probe"
            echo "== probe mode $mode -> /var/mobile/n31_probe"
            probe=""
            ;;
        *) echo "unknown probe: $probe (stylename|typesig|classmap|mode=<name>|mode=makeface=<style>)" >&2; exit 1 ;;
    esac
    if [ -n "$probe" ]; then
        mkdir -p "$MNT/var/mobile"
        printf '%s' "1" > "$flag"
        chown 501:501 "$flag" 2>/dev/null || true
        chmod 644 "$flag"
        echo "== probe $probe armed -> $flag"
    fi
fi

echo "== installed $(basename "$dylib") -> /usr/lib/libn31ui.dylib"
ls -la "$MNT/usr/lib/libn31ui.dylib"

cleanup
trap - EXIT
echo "== fixing owners"
python3 -I "$repo/n31/tools/hfs_fix_owners.py" "$img" | tail -2
echo "== done"
