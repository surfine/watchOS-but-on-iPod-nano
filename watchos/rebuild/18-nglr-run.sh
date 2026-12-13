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
# Product defaults; override with an empty string to boot the bare image.
export N31_RESTORE_APPS="${N31_RESTORE_APPS-ActivityMonitorApp NanoWorldClock NanoPhotos}"
export N31_STANDALONE="${N31_STANDALONE-1}"
export N31_AUTOSCREENOFF="${N31_AUTOSCREENOFF-70}"   # native "Wake for 70 Seconds"
# Face thumbnail cache built by 20-snapgen.sh (MEMORY-PLAN P4a); empty string = none.
[ -d "$root/run/snapcache/w222" ] && export N31_SNAPCACHE="${N31_SNAPCACHE-$root/run/snapcache/w222}"
export N31_INACTIVE_JOBS="${N31_INACTIVE_JOBS-com.apple.nanopassd}"
export N31_INACTIVE_GLANCES="${N31_INACTIVE_GLANCES-HKHeartbeatGlance NanoMapsGlance NanoWeatherGlance}"
# Snapshot-batch memory (MEMORY-PLAN P4d, F-017 exp. 8): drain UIKit's _observerBlocks after
# each face so its contexts die per face, not after the batch. Empty string = off.
export N31_NGLR_DEFAULTS="${N31_NGLR_DEFAULTS-snappool drainvc sk2x zeuslist}"
# Hermes face offered like an Hermes edition watch, listed but not the default face (D-012).
export N31_ZEUS="${N31_ZEUS-1}"
# the Calendar app needs its database daemon and the TCC daemon that answers its
# overridable Calendar grant, and assetsd that the Photos code in Carousel needs once tccd
# answers (all parked in the slimmed base image; F-026)
export N31_WARPFIT="${N31_WARPFIT-1}"   # honeycomb warp table fitted to 240x432 (F-027, D-016)
export N31_ACTIVE_JOBS="${N31_ACTIVE_JOBS-com.apple.syslogd com.apple.calaccessd com.apple.medialibraryd}"   # syslogd: D-021 (without it every asl client re-looks-up com.apple.system.logger through launchd on each message: ph9 >100k msgs, launchd ~30% CPU); calaccessd: F-026; medialibraryd: F-028; tccd+assetsd: D-014
# D-014: Calendar and Photos already allowed for Apple's own apps (no prompt on a standalone nano)
export N31_TCC_GRANTS="${N31_TCC_GRANTS-kTCCServiceCalendar:com.apple.NanoCalendar kTCCServiceCalendar:com.apple.Carousel kTCCServicePhotos:com.apple.Carousel kTCCServicePhotos:com.apple.NanoPhotos}"
case " $flag " in *nglr*) for d in $N31_NGLR_DEFAULTS; do case " $flag " in *" $d "*) ;; *) flag="$flag $d";; esac; done;; esac
echo "== flags: $flag"
bash "$here/03-install-shim.sh" "$img" "${NGLR_DYLIB:-$root/run/re/libn31ui_nglr.dylib}" "" "mode=$flag" | grep -E 'probe mode|glance|== app|== standalone|== snapcache|== bblib|== job|== jetsam|== tcc|== warpfit|== calendar|== overlay|== done'
detach_img
python3 "$here/${NGLR_DRIVER:-17-nglr-boot.py}" --tag "$tag" --image "$img" --seconds "$secs" ${NGLR_BUNDLE:+--bundle "$NGLR_BUNDLE"} ${NGLR_HOLD:+--hold "$NGLR_HOLD"} || true
set +e +o pipefail   # best-effort export below; a missing file must not abort cleanup
# NGLR_SNAPOUT=<dir>: copy the face thumbnail cache NTK wrote in this boot (MEMORY-PLAN P4a).
echo "== snapout check: ${NGLR_SNAPOUT:-unset} $(ls -la "$root/run/images/$tag.hfs" 2>&1 | cut -c1-80)"
# NGLR_EXPORT="<dir>:<path> [<path>...]": after the run, copy these paths (relative to the volume
# root, e.g. private/var/mobile/Library/Calendar) out of this run's image into <dir>.
if [ -n "${NGLR_EXPORT:-}" ] && [ -f "$root/run/images/$tag.hfs" ]; then
    xdir="${NGLR_EXPORT%%:*}"; xpaths="${NGLR_EXPORT#*:}"
    mnt="$(mktemp -d)"; mkdir -p "$xdir"
    sdev="$(diskutil image attach --noMount "$root/run/images/$tag.hfs" --shadow "$mnt.shadow" 2>/dev/null | grep -oE '/dev/disk[0-9]+' | tail -1)"
    if [ -n "$sdev" ] && diskutil mount -mountPoint "$mnt" "$sdev" >/dev/null 2>&1; then   # writes (journal replay) go to the shadow file
        for xp in $xpaths; do
            if [ -e "$mnt/$xp" ]; then mkdir -p "$xdir/$(dirname "$xp")"; cp -R "$mnt/$xp" "$xdir/$xp" && echo "== export $xp"
            else echo "== export $xp: not in image"; fi
        done
        diskutil unmount "$mnt" >/dev/null 2>&1 || true
    else echo "== export: attach/mount failed"; fi
    [ -n "$sdev" ] && { diskutil unmountDisk "$sdev" >/dev/null 2>&1; hdiutil detach "$sdev" >/dev/null 2>&1 || true; }
    rmdir "$mnt" 2>/dev/null || true; rm -f "$mnt.shadow"
fi
if [ -n "${NGLR_SNAPOUT:-}" ] && [ -f "$root/run/images/$tag.hfs" ]; then
    mnt="$(mktemp -d)"; mkdir -p "$NGLR_SNAPOUT"
    # The guest leaves the volume dirty (journal not replayed); a shadow file takes the replay.
    sdev="$(diskutil image attach --noMount "$root/run/images/$tag.hfs" --shadow "$mnt.shadow" 2>/dev/null | grep -oE '/dev/disk[0-9]+' | tail -1)"
    echo "== snapout attach: ${sdev:-failed}"
    if [ -n "$sdev" ] && diskutil mount -mountPoint "$mnt" "$sdev"; then
        echo "== snapout mounted $sdev; newest under var/mobile:"; find "$mnt/private/var/mobile" -type f -newer "$src" 2>/dev/null | sed "s|$mnt/||" | head -40
        find "$mnt/private/var" \( -name ClockFaceSnapshots -o -name SnapshotContexts.archive \) 2>/dev/null |
            while read -r p; do rel="${p#$mnt/}"; mkdir -p "$NGLR_SNAPOUT/$(dirname "$rel")"; cp -R "$p" "$NGLR_SNAPOUT/$rel"; echo "== snapout $rel"; done
        diskutil unmount "$mnt" >/dev/null 2>&1 || true
    fi
    [ -n "$sdev" ] && { diskutil unmountDisk "$sdev" >/dev/null 2>&1; hdiutil detach "$sdev" >/dev/null 2>&1 || true; }
    rmdir "$mnt" 2>/dev/null || true; rm -f "$mnt.shadow"
fi
