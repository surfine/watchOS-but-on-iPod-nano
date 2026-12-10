#!/bin/bash
# End-to-end closed-loop check for watchOS on a real iPod nano 7G.
#
#   phase 1   device-side state (kernel bundle + image + autoboot marker)
#   phase 2   eject -> wait for the N31 kernel to enumerate (05ac:1293 / 05ac:1337)
#   phase 2b  wait until the UI is really up (the panel needs 3-4 minutes)
#   phase 3   boot evidence: cmdline, userspace, scanout (NONBLACK-PICK / PRESENT-SAMPLE)
#   phase 4   interaction: tap / swipe / hardware buttons injected over USB
#   phase 5   post-interaction evidence: HID events from the shim, scanout still running
#   phase 6   WDT reboot over USB (0xFE) -> the kernel must enumerate again
#   phase 7   re-boot evidence after the reboot, including the same UI wait
#
# TIMING: the panel stays black for about 3-4 minutes after boot. Taking evidence
# 25 s after enumeration produces empty scanout counters and false negatives, so
# phase 2b polls the live log until scanout really appears before anything is
# recorded or injected. Override with UI_WAIT_SECS (default 300).
#
# The physical reboot for phase 2 has to be done by hand (this unit rejects the
# NanoApps C6/98 channel with sense 05/21/00, and Auto-Boot only runs at boot).
# Without a mounted volume the script skips the eject and runs against whatever
# the device is already running.
#
# Usage: ./verify-watchos-loop.sh <1.0|2.1> [<volume-mount>]
set -uo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
repo="$(cd "$here/../.." && pwd)"
want="${1:?usage: ./verify-watchos-loop.sh <1.0|2.1> [volume]}"
vol="${2:-}"
out="${OUTDIR:-$repo/run/logs/loop-$want}"
PY="$repo/src/.venv/bin/python"
REMOTE="$repo/src/n31/tools/n31_remote.py"
SCAN="$repo/src/n31/tools/usbscan.py"
if [ ! -f "$SCAN" ]; then SCAN="/tmp/n31w-d/usbscan.py"; fi
mkdir -p "$out"

case "$want" in
    1.0) img="iOS 8.img";     alt="watchOS 1.0.img" ;;
    2.1) img="iOS 9.img";     alt="watchOS 2.1.img" ;;
    *) echo "unknown version: $want"; exit 2 ;;
esac

usb_seen() {
    "$PY" "$SCAN" 2>/dev/null | tr -d '\n'
}
wait_kernel() {   # $1 = timeout seconds
    local i
    for i in $(seq 1 "$1"); do
        case "$(usb_seen)" in *0x1337*|*0x1293*) echo "$i"; return 0 ;; esac
        sleep 1
    done
    return 1
}

# Poll the live log until the compositor actually presents something.
# Echoes the number of seconds spent waiting; returns 0 when scanout was seen.
wait_for_ui() {   # $1 = log file, $2 = max seconds
    local logf="$1" maxs="$2" i=0 n=0
    while [ "$i" -lt "$maxs" ]; do
        "$PY" "$REMOTE" log > "$logf" 2>&1
        n="$(grep -a -c 'PRESENT-SAMPLE' "$logf" 2>/dev/null | head -1)"
        if [ -z "$n" ]; then n=0; fi
        if [ "$n" -gt 0 ]; then echo "$i"; return 0; fi
        i=$((i + 15))
        sleep 15
    done
    echo "$i"
    return 1
}

# Latest kernel heartbeat, so the evidence says how long the kernel had been up.
hb_stamp() {
    grep -a -o 'N31-HB t=[0-9]*s' "$1" 2>/dev/null | tail -1
}

echo "=== phase 1: device state ==="
if [ -z "$vol" ]; then
    for v in /Volumes/*; do [ -d "$v/iOS" ] && { vol="$v"; break; }; done
fi
if [ -n "$vol" ] && [ -d "$vol/iOS" ]; then
    echo "volume: $vol"
    ls -l "$vol/iOS/" | sed 's/^/  /'
    echo "  .autoboot        = $(cat "$vol/iOS/.autoboot" 2>/dev/null | tr -d '\n')"
    echo "  .nanoboot_autostart = $(cat "$vol/Apps/.nanoboot_autostart" 2>/dev/null | tr -d '\n')"
    echo "  kernel sha256    = $(shasum -a 256 "$vol/iOS/xnu_ios.bin" 2>/dev/null | cut -d' ' -f1)"
    echo "  expected sha256  = $(shasum -a 256 "$repo/dist/watchos-$want/xnu_watchos.bin" 2>/dev/null | cut -d' ' -f1)"
else
    echo "  (no mounted iPod volume - skipping file check)"
fi

echo "=== phase 2: arm + eject, then WAIT FOR THE PHYSICAL REBOOT ==="
if [ -n "$vol" ] && [ -d "$vol/iOS" ]; then
    "$here/switch-watchos.sh" "$want" "$vol" || exit 1
    diskutil eject "$vol" >/dev/null 2>&1 || diskutil unmount "$vol" >/dev/null 2>&1
    echo "ejected $vol - now press and hold Home + Power on the nano for ~10 s"
fi

t=$(wait_kernel "${WAIT_SECS:-240}")
if [ $? -ne 0 ]; then
    echo "!! the N31 kernel never enumerated - abort"
    exit 1
fi
echo "kernel enumerated after ${t}s (usb=$(usb_seen))"
sleep "${SETTLE:-10}"

echo "=== phase 2b: wait for the UI (the panel needs 3-4 min) ==="
ui_wait="${UI_WAIT_SECS:-300}"
tui=$(wait_for_ui "$out/log-wait-ui.txt" "$ui_wait")
if [ $? -ne 0 ]; then
    echo "!! no scanout within ${ui_wait}s - recording anyway, scanout counters will be empty"
else
    echo "scanout appeared after ~${tui}s of waiting"
fi
echo "  kernel uptime then: $(hb_stamp "$out/log-wait-ui.txt")"

echo "=== phase 3: boot evidence ==="
"$PY" "$REMOTE" fb "$out/fb-boot.png" 2>&1 | tail -1
"$PY" "$REMOTE" log > "$out/log-boot.txt" 2>&1
grep -a -m1 'Kernel boot args' "$out/log-boot.txt" | sed 's/^/  /'
grep -a 'N31-PROCS' "$out/log-boot.txt" | tail -1 | sed 's/^/  /'
echo "  kernel uptime       : $(hb_stamp "$out/log-boot.txt")"
echo "  NONBLACK-PICK lines: $(grep -a -c 'NONBLACK-PICK' "$out/log-boot.txt")"
echo "  PRESENT-SAMPLE lines: $(grep -a -c 'PRESENT-SAMPLE' "$out/log-boot.txt")"
echo "  CAP (shim) lines    : $(grep -a -c '\[CAP\]' "$out/log-boot.txt")"

echo "=== phase 3b: pre-injection baseline ==="
"$PY" "$REMOTE" log > "$out/log-pre-input.txt" 2>&1
pre_hid="$(grep -a -c 'hid mask=' "$out/log-pre-input.txt")"
pre_tap="$(grep -a -c 'TAPPED ICON' "$out/log-pre-input.txt")"
pre_act="$(grep -a -c 'tap activate ok=0x00000001' "$out/log-pre-input.txt")"
pre_cap="$(grep -a -c '\[CAP\]' "$out/log-pre-input.txt")"
echo "  baseline: hid mask=$pre_hid TAPPED ICON=$pre_tap tap activate=$pre_act [CAP]=$pre_cap"

echo "=== phase 4: interaction (tap / swipe / buttons) ==="
"$PY" "$REMOTE" tap 120 216 2>&1 | tail -1   # centre of the App Grid
sleep 2
"$PY" "$REMOTE" swipe 120 300 120 140 2>&1 | tail -1
sleep 2
"$PY" "$REMOTE" btn volup 2>&1 | tail -1
sleep 2
"$PY" "$REMOTE" btn home 2>&1 | tail -1
sleep 4

echo "=== phase 5: post-interaction evidence (deltas against the baseline) ==="
"$PY" "$REMOTE" log > "$out/log-after-input.txt" 2>&1
post_hid="$(grep -a -c 'hid mask=' "$out/log-after-input.txt")"
post_tap="$(grep -a -c 'TAPPED ICON' "$out/log-after-input.txt")"
post_act="$(grep -a -c 'tap activate ok=0x00000001' "$out/log-after-input.txt")"
post_cap="$(grep -a -c '\[CAP\]' "$out/log-after-input.txt")"
d_hid=$((post_hid - pre_hid)); [ "$d_hid" -lt 0 ] && d_hid=0
d_tap=$((post_tap - pre_tap)); [ "$d_tap" -lt 0 ] && d_tap=0
d_act=$((post_act - pre_act)); [ "$d_act" -lt 0 ] && d_act=0
d_cap=$((post_cap - pre_cap)); [ "$d_cap" -lt 0 ] && d_cap=0
echo "  hid mask= lines    : +$d_hid  (baseline $pre_hid -> $post_hid)"
echo "  TAPPED ICON lines  : +$d_tap  (baseline $pre_tap -> $post_tap)"
echo "  tap activate ok    : +$d_act  (baseline $pre_act -> $post_act)"
echo "  CAP (shim) lines   : +$d_cap  (baseline $pre_cap -> $post_cap)"
grep -a 'TAPPED ICON\|tap activate\|hid mask=' "$out/log-after-input.txt" | tail -6 | sed 's/^/    /'
echo "  NONBLACK-PICK lines: $(grep -a -c 'NONBLACK-PICK' "$out/log-after-input.txt")"
echo "  PRESENT-SAMPLE    : $(grep -a -c 'PRESENT-SAMPLE' "$out/log-after-input.txt")"

echo "=== phase 6: WDT reboot over USB (0xFE) ==="
before=$(grep -a -c 'NONBLACK-PICK' "$out/log-after-input.txt")
"$PY" "$REMOTE" reboot 2>&1 | tail -1
sleep 8
t2=$(wait_kernel 120)
if [ $? -ne 0 ]; then
    echo "!! the kernel did not come back after the WDT reboot"
else
    echo "kernel re-enumerated after ${t2}s"
    echo "=== phase 7: evidence after the reboot ==="
    tuib=$(wait_for_ui "$out/log-after-reboot.txt" "$ui_wait")
    if [ $? -ne 0 ]; then
        echo "  !! no scanout within ${ui_wait}s after the reboot"
    else
        echo "  scanout back after ~${tuib}s of waiting"
    fi
    "$PY" "$REMOTE" log > "$out/log-after-reboot.txt" 2>&1
    grep -a -m1 'Kernel boot args' "$out/log-after-reboot.txt" | sed 's/^/  /'
    echo "  kernel uptime       : $(hb_stamp "$out/log-after-reboot.txt")"
    echo "  NONBLACK-PICK lines: $(grep -a -c 'NONBLACK-PICK' "$out/log-after-reboot.txt")"
    echo "  PRESENT-SAMPLE lines: $(grep -a -c 'PRESENT-SAMPLE' "$out/log-after-reboot.txt")"
    echo "  CAP (shim) lines    : $(grep -a -c '\[CAP\]' "$out/log-after-reboot.txt")"
    grep -a 'N31-PROCS' "$out/log-after-reboot.txt" | tail -1 | sed 's/^/  /'
fi

echo "=== artifacts in $out ==="
ls -l "$out"
