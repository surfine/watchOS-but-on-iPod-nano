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
# The kernel's default boot-args carry n31_bbinj=1, which inserts /usr/lib/libn31bb.dylib into
# backboardd and mediaserverd.  Without that file both fail to start and the screen stays black,
# so refuse to write such an image.  N31_BBINJ=0: the kernel was built without n31_bbinj=1.
if [ ! -f "$(dirname "$dylib")/libn31bb.dylib" ] && [ "${N31_BBINJ:-1}" != 0 ]; then
    echo "error: libn31bb.dylib is missing next to $dylib" >&2
    echo "       put libn31bb.dylib in the same folder as libn31ui.dylib (both are release assets)," >&2
    echo "       or set N31_BBINJ=0 if your kernel was built without n31_bbinj=1" >&2
    exit 1
fi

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
bbl="$(dirname "$dylib")/libn31bb.dylib"
if [ -f "$bbl" ]; then
    cp "$bbl" "$MNT/usr/lib/libn31bb.dylib"; chmod 755 "$MNT/usr/lib/libn31bb.dylib"
    echo "== bblib: libn31bb.dylib -> /usr/lib (backboardd, kernel n31_bbinj=1)"
fi
# 2026-12-11 F-018: glance bundles nano 7 cannot use (no network, no heart-rate
# sensor, their apps already inactive) are moved aside the same way as the
# inactive apps, so Carousel does not page them in at boot.  Only this clone.
# 2026-12-11 user decision: Activity, World Clock and Photos are kept (trimming
# work order: Fitness/Activity, Clock incl. world clock, Photos).  They were
# parked in N31InactiveApps; move them back into /Applications on this clone.
for a in ${N31_RESTORE_APPS:-}; do
    if [ -d "$MNT/System/Library/N31InactiveApps/$a.app" ] && [ ! -e "$MNT/Applications/$a.app" ]; then
        mv "$MNT/System/Library/N31InactiveApps/$a.app" "$MNT/Applications/"
        echo "== app $a -> /Applications"
    fi
done
for g in ${N31_INACTIVE_GLANCES:-}; do
    if [ -d "$MNT/System/Library/Carousel/Glances/$g.bundle" ]; then
        mkdir -p "$MNT/System/Library/N31InactiveGlances"
        mv "$MNT/System/Library/Carousel/Glances/$g.bundle" "$MNT/System/Library/N31InactiveGlances/"
        echo "== glance $g -> System/Library/N31InactiveGlances"
    fi
done
# Launchd jobs to park on this clone (same place locationd already sits).
for j in ${N31_INACTIVE_JOBS:-}; do
    if [ -f "$MNT/System/Library/LaunchDaemons/$j.plist" ]; then
        mkdir -p "$MNT/System/Library/N31InactiveJobs/LaunchDaemons"
        mv "$MNT/System/Library/LaunchDaemons/$j.plist" "$MNT/System/Library/N31InactiveJobs/LaunchDaemons/"
        echo "== job $j -> System/Library/N31InactiveJobs"
    fi
done
# N31_ACTIVE_JOBS: parked launchd jobs to bring back on this clone.  The slimmed base image keeps
# 12 LaunchDaemons and parks the rest in N31InactiveJobs; com.apple.calaccessd is among them, so
# EventKit got XPC error 4099 and bootstrap_look_up 1102 and NanoCalendar could show nothing
# (ci3/ci4).  calaccessd is launched on demand and exits when idle.
for j in ${N31_ACTIVE_JOBS:-}; do
    if [ -f "$MNT/System/Library/N31InactiveJobs/LaunchDaemons/$j.plist" ]; then
        mv "$MNT/System/Library/N31InactiveJobs/LaunchDaemons/$j.plist" "$MNT/System/Library/LaunchDaemons/"
        echo "== job $j -> System/Library/LaunchDaemons (active)"
    fi
done
# N31_JETSAMPROPS=1: bring back Apple's central jetsam settings (F-037, D-047).
# launchd 13V604 looks up /System/Library/LaunchDaemons/com.apple.jetsamproperties.N27a.plist
# in __xpcd_cache (case-sensitive, lowercase 'a') and compares it with hw.targettype ("N27a").
if [ "${N31_JETSAMPROPS:-}" = 1 ]; then
    js_src="$MNT/System/Library/N31InactiveJobs/LaunchDaemons/com.apple.jetsamproperties.N27a.plist"
    js_dst="$MNT/System/Library/LaunchDaemons/com.apple.jetsamproperties.N27a.plist"
    if [ -f "$js_src" ]; then
        rm -f "$MNT/System/Library/LaunchDaemons/com.apple.jetsamproperties.N27A.plist"
        mv "$js_src" "$js_dst"
        plutil -remove Disabled "$js_dst" >/dev/null 2>&1 || true
        chmod 644 "$js_dst"
        echo "== jetsamproperties -> System/Library/LaunchDaemons/com.apple.jetsamproperties.N27a.plist"
    fi
fi
# N31_PASTINITSYNC=1: mark nanoprefsyncd's first sync as done (WO12, D-039 再更正).  Carousel's
# _isRestoreDone waits for NPSHasCompletedInitialSync; without it NanoTimer and NanoAlarm stay in
# the not-ready branch until the server is ready (~263 s).  The daemon reads mobile's preferences,
# so the key goes into /private/var/mobile/Library/Preferences/com.apple.nanoprefsyncd.plist.
if [ "${N31_PASTINITSYNC:-0}" = 1 ]; then
    pf="$MNT/private/var/mobile/Library/Preferences/com.apple.nanoprefsyncd.plist"
    mkdir -p "$(dirname "$pf")"
    if [ -f "$pf" ]; then
        plutil -replace past-initial-sync -bool YES "$pf" 2>/dev/null ||
            plutil -insert past-initial-sync -bool YES "$pf" 2>/dev/null || true
    else
        plutil -create binary1 "$pf" 2>/dev/null &&
            plutil -insert past-initial-sync -bool YES "$pf" 2>/dev/null || true
    fi
    chown 501:501 "$pf" 2>/dev/null || true
    chmod 600 "$pf" 2>/dev/null || true
    echo "== past-initial-sync=true -> mobile nanoprefsyncd prefs"
fi
# N31_WARPFIT=1: refit Carousel's honeycomb warp table (small.warpcache, 38 mm watch pixels) to
# this 240 x 432 scale-1 screen from the image's own copy (F-027, D-016).  Derived data, local
# image only.
if [ "${N31_WARPFIT:-}" = 1 ]; then
    wc="$MNT/System/Library/CoreServices/Carousel.app/small.warpcache"
    if [ -f "$wc" ] && [ ! -f "$wc.n31-apple" ]; then
        mv "$wc" "$wc.n31-apple"
        python3 -I "$(dirname "$0")/../tools/warpcache_fit.py" "$wc.n31-apple" "$wc" | sed 's/^/== warpfit: /'
        chmod 644 "$wc"
    fi
fi
# tccd's companion-sync hooks (tccnosync, D-015) live in /usr/lib/libn31bb.dylib, which the
# kernel inserts into tccd (patches/0023).  A DYLD_INSERT_LIBRARIES entry in the launchd plist
# was tried first and never loaded (ci9: no line from tccd).
# N31_TCC_GRANTS="<service>:<bundle id> ...": permissions already granted, as if the user had
# tapped Allow (D-014).  A standalone nano has nowhere to show tccd's prompt (a watch shows it on
# the iPhone), so without a record tccd and its clients retry forever (ci7: Carousel, launchd and
# tccd at a third of the CPU each, boot never done).  Written into tccd's own TCC.db (schema
# version 8, as tccd 13V604 creates it); only the listed Apple apps get only the listed services.
if [ -n "${N31_TCC_GRANTS:-}" ]; then
    td="$MNT/private/var/mobile/Library/TCC"
    mkdir -p "$td"
    db="$td/TCC.db"
    sqlite3 "$db" "CREATE TABLE IF NOT EXISTS admin (key TEXT PRIMARY KEY NOT NULL, value INTEGER NOT NULL);INSERT OR IGNORE INTO admin VALUES ('version', 8);CREATE TABLE IF NOT EXISTS policies (id INTEGER NOT NULL PRIMARY KEY, bundle_id TEXT NOT NULL, uuid TEXT NOT NULL, display TEXT NOT NULL, UNIQUE (bundle_id, uuid));CREATE TABLE IF NOT EXISTS active_policy (client TEXT NOT NULL, client_type INTEGER NOT NULL, policy_id INTEGER NOT NULL, PRIMARY KEY (client, client_type), FOREIGN KEY (policy_id) REFERENCES policies(id) ON DELETE CASCADE ON UPDATE CASCADE);CREATE INDEX IF NOT EXISTS active_policy_id ON active_policy(policy_id);CREATE TABLE IF NOT EXISTS access (service TEXT NOT NULL, client TEXT NOT NULL, client_type INTEGER NOT NULL, allowed INTEGER NOT NULL, prompt_count INTEGER NOT NULL, csreq BLOB, policy_id INTEGER, PRIMARY KEY (service, client, client_type), FOREIGN KEY (policy_id) REFERENCES policies(id) ON DELETE CASCADE ON UPDATE CASCADE);CREATE TABLE IF NOT EXISTS access_times (service TEXT NOT NULL, client TEXT NOT NULL, client_type INTEGER NOT NULL, last_used_time INTEGER NOT NULL, policy_id INTEGER, PRIMARY KEY (service, client, client_type), FOREIGN KEY (policy_id) REFERENCES policies(id) ON DELETE CASCADE ON UPDATE CASCADE);CREATE TABLE IF NOT EXISTS access_overrides (service TEXT NOT NULL PRIMARY KEY);"
    for g in $N31_TCC_GRANTS; do
        allow=1; verb=granted
        case "$g" in "!"*) g="${g#!}"; allow=0; verb=denied ;; esac   # "!svc:client" = Don't Allow
        svc="${g%%:*}"; cli="${g#*:}"
        sqlite3 "$db" "INSERT OR REPLACE INTO access VALUES ('$svc', '$cli', 0, $allow, 1, NULL, NULL);"
        echo "== tcc: $svc $verb to $cli"
    done
    chown -R 501:501 "$td" 2>/dev/null || true
    chmod 700 "$td"; chmod 600 "$db"
fi
# 2026-12-11 F-018: nano 7 runs without a companion iPhone.  Carousel asks
# PBNanoSetupNeedsToRun() (NanoSetupSupport), which reads com.apple.nanobuddy;
# with no SetupDone it keeps launching the setup app and, on each failed launch,
# -[Carousel runDemoOrSetupAssistantIfNeeded] calls -[CSLUILogoManager showLogo]
# (nglr52 stack).  Apple's own switch for "no buddy" is ForceNoBuddy (also read by
# healthlited); SetupDone records that setup is finished.  Only this clone.
if [ -n "${N31_STANDALONE:-}" ]; then
    pd="$MNT/private/var/mobile/Library/Preferences"
    mkdir -p "$pd"
    pf="$pd/com.apple.nanobuddy.plist"
    [ -f "$pf" ] || plutil -create binary1 "$pf"
    plutil -replace ForceNoBuddy -bool YES "$pf"
    plutil -replace SetupDone -bool YES "$pf"
    chown 501:501 "$pf" 2>/dev/null || true
    chmod 600 "$pf"
    echo "== standalone: com.apple.nanobuddy ForceNoBuddy=YES SetupDone=YES"
    # Pairing normally writes AppleLanguages and AppleLocale. Seed them on a standalone
    # install when absent. NanoMusic's sort-key language comes from medialibraryd (F-028).
    gp="$pd/.GlobalPreferences.plist"
    [ -f "$gp" ] || plutil -create binary1 "$gp"
    if ! plutil -extract AppleLanguages raw "$gp" >/dev/null 2>&1; then
        plutil -insert AppleLanguages -json "[\"${N31_LANG:-en}\"]" "$gp"
        plutil -replace AppleLocale -string "${N31_LOCALE:-en_US}" "$gp"
        echo "== standalone: .GlobalPreferences AppleLanguages=[${N31_LANG:-en}] AppleLocale=${N31_LOCALE:-en_US}"
    fi
    chown 501:501 "$gp" 2>/dev/null || true
    chmod 600 "$gp"
    # N31_MUSIC_SOURCE=Local: the Music source the user picks with a firm press on Music's menu
    # (NanoMusicCore NMCDefaults: domain com.apple.mobileipod, key PlaybackSource, Remote = iPhone,
    # the default, Local = the watch's own synced library).  With Remote and no iPhone,
    # My Music stays disabled (mu5).
    if [ -n "${N31_MUSIC_SOURCE:-Local}" ]; then
        mp="$pd/com.apple.mobileipod.plist"
        [ -f "$mp" ] || plutil -create binary1 "$mp"
        plutil -replace PlaybackSource -string "${N31_MUSIC_SOURCE:-Local}" "$mp"
        chown 501:501 "$mp" 2>/dev/null || true
        chmod 600 "$mp"
        echo "== standalone: com.apple.mobileipod PlaybackSource=${N31_MUSIC_SOURCE:-Local}"
    fi
fi
# N31_AUTOSCREENOFF=<seconds>: how long the screen stays on after the last touch.  This is
# watchOS's own setting (Settings > General > Wake Screen > On Tap: "Wake for 15 / 70 Seconds"),
# stored by NanoSettings as AutoScreenOffSeconds in the com.apple.system.prefs domain and read
# by -[IOSSHLBacklight _loadPreferences] in Carousel (0 means the 15 s default).
# The nano 7 is held and looked at like a pocket watch, not glanced at on a raised wrist.
if [ -n "${N31_AUTOSCREENOFF:-}" ]; then
    pd="$MNT/private/var/mobile/Library/Preferences"
    mkdir -p "$pd"
    pf="$pd/com.apple.system.prefs.plist"
    [ -f "$pf" ] || plutil -create binary1 "$pf"
    plutil -replace AutoScreenOffSeconds -integer "$N31_AUTOSCREENOFF" "$pf"
    chown 501:501 "$pf" 2>/dev/null || true
    chmod 600 "$pf"
    echo "== standalone: com.apple.system.prefs AutoScreenOffSeconds=$N31_AUTOSCREENOFF"
fi
# N31_ZEUS=1: offer the Hermes face ("Zeus", NTK face style 14) like an Hermes edition watch.
# NanoTimeKit asks one function for the device collection: the integer "Collection" in the
# com.apple.NanoTimeKit.face domain if non-zero; else 5 (Hermes) when MobileGestalt
# ubcUOmdIWpYH7dNopZCfEg is 1 or the boolean "Zeus" in that domain is set.
# -[NTKFaceLibrary reloadAddableFaceStyles] puts style 14 at the head of the add list only when
# that answer is 5.  The face code, shader and art all ship in every 2.2.2 image; this only sets
# Apple's own switch, nothing is patched.
if [ "${N31_ZEUS:-0}" = "1" ]; then
    pd="$MNT/private/var/mobile/Library/Preferences"
    mkdir -p "$pd"
    pf="$pd/com.apple.NanoTimeKit.face.plist"
    [ -f "$pf" ] || plutil -create binary1 "$pf"
    plutil -replace Zeus -bool YES "$pf"
    chown 501:501 "$pf" 2>/dev/null || true
    chmod 600 "$pf"
    echo "== standalone: com.apple.NanoTimeKit.face Zeus=YES (Hermes face offered)"
fi
# N31_ICS="<file.ics> [<file.ics>...]": calendar files for NanoCalendar to import.  They go to
# /var/mobile/Media/n31_import; at launch NanoCalendar (through libn31ui_nglr) imports each with
# EventKit's importICSData:intoCalendar:options: into a local calendar "iPod" and renames it
# *.ics.imported.  src/watchos/tools/cal_export.swift writes such a file from the Mac Calendar app.
# N31_OVERLAY: a directory tree copied over the clone (e.g. Mac-side transcoded face videos, D-022).
if [ -n "${N31_OVERLAY:-}" ] && [ -d "$N31_OVERLAY" ]; then
    (cd "$N31_OVERLAY" && find . -type f) | while read -r f; do
        mkdir -p "$MNT/$(dirname "$f")"; cp "$N31_OVERLAY/$f" "$MNT/$f"; if [ -x "$N31_OVERLAY/$f" ]; then chmod 755 "$MNT/$f"; else chmod 644 "$MNT/$f"; fi
    done
    echo "== overlay: $(cd "$N31_OVERLAY" && find . -type f | wc -l | tr -d ' ') files from $N31_OVERLAY"
fi
if [ -n "${N31_ICS:-}" ]; then
    idir="$MNT/private/var/mobile/Media/n31_import"
    mkdir -p "$idir"
    for f in $N31_ICS; do cp "$f" "$idir/" && echo "== calendar import queued: $(basename "$f")"; done
    chown -R 501:501 "$idir" 2>/dev/null || true
    chmod 755 "$idir"; chmod 644 "$idir"/*.ics 2>/dev/null || true
fi
# N31_SNAPCACHE=<dir>: a face thumbnail cache built by 20-snapgen.sh (merged tree rooted at
# private/...).  NTK finds a valid context for each face and skips rendering it at boot.
if [ -n "${N31_SNAPCACHE:-}" ]; then
    ditto "$N31_SNAPCACHE/private" "$MNT/private"
    echo "== snapcache: $(ls "$N31_SNAPCACHE"/private/var/mobile/Library/Caches/com.apple.Carousel.sharedimagecache/ClockFaceSnapshots | wc -l | tr -d ' ') face thumbnails installed"
fi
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
